/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "elf_exec.h"
#include "lkl_host_ops.h"
#include "../user/elf_stage.h"
#include "../user/native_fs_probe.h"
#include "../user/programs/busybox_applets.h"
#include <windows.h>
#include <bcrypt.h>
#include <fileapifromapp.h>
#include <algorithm>
#include <cstring>
#pragma comment(lib, "bcrypt.lib")
extern "C" int64_t lkl_syscall(int64_t, int64_t*);
namespace moco { namespace uwp { namespace kernel {
namespace {
struct Profile {
    char magic[8];
    std::uint64_t imageBytes, count;
    unsigned char digest[32];
    std::uint64_t reserved;
};
static_assert(sizeof(Profile) == 64, "Fixed little-endian profile ABI");
std::int64_t Call(std::int64_t n, std::int64_t a=0, std::int64_t b=0, std::int64_t c=0, std::int64_t d=0, std::int64_t e=0) {
    int64_t args[] = {a,b,c,d,e,0}; return lkl_syscall(n,args);
}
std::int64_t Pointer(const void* p) { return reinterpret_cast<std::int64_t>(p); }
struct File { std::int64_t fd; ~File() { if (fd >= 0) Call(57, fd); } };
bool Digest(const void* bytes, std::size_t size, unsigned char (&digest)[32]) {
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0) return false;
    const auto status = BCryptHash(algorithm, nullptr, 0,
        static_cast<PUCHAR>(const_cast<void*>(bytes)), static_cast<ULONG>(size), digest, sizeof(digest));
    BCryptCloseAlgorithmProvider(algorithm, 0);
    return status >= 0;
}
std::int64_t Read(const std::string& path, std::size_t limit, std::vector<unsigned char>& output) {
    const auto fd = Call(56, -100, Pointer(path.c_str()), 0);
    if (fd < 0) return fd;
    const File guard{fd};
    const auto size = Call(62, fd, 0, 2);
    std::int64_t result = size < 0 ? size : (size == 0 || static_cast<std::uint64_t>(size) > limit ? -8 : 0);
    if (!result) {
        result = Call(62, fd, 0, 0);
        if (!result) {
            output.resize(static_cast<std::size_t>(size));
            std::size_t done = 0;
            while (done < output.size()) {
                const auto read = Call(63, fd, Pointer(output.data()+done), output.size()-done);
                if (read <= 0 || static_cast<std::uint64_t>(read) > output.size()-done) { result = read < 0 ? read : -5; break; }
                done += static_cast<std::size_t>(read);
            }
        }
    }
    return result;
}
std::int64_t Write(const std::string& path, const void* bytes, std::size_t size, unsigned mode) {
    const auto fd = Call(56, -100, Pointer(path.c_str()), 0x241, mode);
    if (fd < 0) return fd;
    const File guard{fd};
    std::int64_t result = 0;
    std::size_t done = 0;
    while (done < size) {
        const auto count = Call(64, fd, Pointer(static_cast<const unsigned char*>(bytes)+done), size-done);
        if (count <= 0 || static_cast<std::uint64_t>(count) > size-done) { result = count < 0 ? count : -5; break; }
        done += static_cast<std::size_t>(count);
    }
    if (!result) result = Call(82, fd);
    return result;
}
}
static std::int64_t DecodeExecProfile(ExecImage image, const std::vector<unsigned char>& profile, ExecImage& output);
std::int64_t LoadMappedModule(const std::string& path,std::int64_t fd,ExecImage& output) {
    if(path.empty() || path.size()>4080) return -36;
    const auto position=Call(62,fd,0,1); if(position<0) return position;
    const auto size=Call(62,fd,0,2); const auto restored=Call(62,fd,position,0);
    if(restored<0) return restored;
    if(size<=0 || size>16*1024*1024) return -8;
    ExecImage image; image.bytes.resize(static_cast<std::size_t>(size));
    for(std::size_t done=0;done<image.bytes.size();) {
        const auto n=Call(67,fd,Pointer(image.bytes.data()+done),(std::min)(std::size_t(65536),image.bytes.size()-done),done);
        if(n<=0 || static_cast<std::uint64_t>(n)>image.bytes.size()-done) return n<0?n:-5;
        done+=static_cast<std::size_t>(n);
    }
    std::vector<unsigned char> profile; auto result=Read(path+".moco",64+8192*8,profile);
    if(result) return result==-2?-8:result;
    return DecodeExecProfile(std::move(image),profile,output);
}
static std::int64_t ReadExecModule(const std::string& path, ExecImage& output,bool executable=true) {
    if (path.empty()) return -2;
    if (path.size() > 4080) return -36;
    auto result = Call(48, -100, Pointer(path.c_str()), executable?1:4);
    if (result) return result;
    ExecImage image;
    result = Read(path, 16 * 1024 * 1024, image.bytes);
    if (result) return result;
    std::vector<unsigned char> profile;
    result = Read(path + ".moco", 64 + 8192 * 8, profile);
    if (result) return result == -2 ? -8 : result;
    return DecodeExecProfile(std::move(image), profile, output);
}
static std::int64_t LoadExecImageDepth(const std::string& path, ExecImage& output,unsigned depth) {
    try {
        std::string resolved=path;
        if(!path.empty() && path[0]!='/') {
            char cwd[4096]{}; const auto error=Call(17,Pointer(cwd),sizeof(cwd)); if(error<0) return error;
            if(!std::memchr(cwd,0,sizeof(cwd))) return -36;
            resolved=std::string(cwd)+"/"+path;
        }
        if(depth>4)return -40;
        auto access=Call(48,-100,Pointer(resolved.c_str()),1);if(access)return access;
        const auto fd=Call(56,-100,Pointer(resolved.c_str()),0);if(fd<0)return fd;
        char header[256]{};std::int64_t length=0;{const File close{fd};length=Call(67,fd,Pointer(header),sizeof header,0);}
        if(length<0)return length;
        if(length>=2 && header[0]=='#' && header[1]=='!'){
            std::string line(header+2,static_cast<std::size_t>(length)-2);const auto end=line.find('\n');
            if(end==std::string::npos && length==static_cast<std::int64_t>(sizeof header))return -8;
            if(end!=std::string::npos)line.resize(end);
            if(line.find('\0')!=std::string::npos)return -8;
            const auto begin=line.find_first_not_of(" \t");if(begin==std::string::npos)return -8;line.erase(0,begin);
            const auto last=line.find_last_not_of(" \t\r");line.resize(last+1);
            const auto separator=line.find_first_of(" \t");const auto interpreter=line.substr(0,separator);
            if(interpreter.empty() || interpreter[0]!='/')return -8;
            ExecImage script;auto error=LoadExecImageDepth(interpreter,script,depth+1);if(error)return error;
            if(script.scriptPrefix.empty())script.scriptPrefix.push_back(interpreter);
            if(separator!=std::string::npos){const auto extra=line.find_first_not_of(" \t",separator);if(extra!=std::string::npos)script.scriptPrefix.push_back(line.substr(extra));}
            script.scriptPrefix.push_back(resolved);script.arguments.execPath=resolved;output=std::move(script);return 0;
        }
        ExecImage image; auto result=ReadExecModule(resolved,image); if(result) return result;
        ProfiledElf linked;
        std::uint64_t phoff; std::uint16_t phnum; bool musl=false;
        std::memcpy(&phoff,image.bytes.data()+32,8); std::memcpy(&phnum,image.bytes.data()+56,2);
        for(unsigned i=0;i<phnum;++i) {
            std::uint32_t kind; std::memcpy(&kind,image.bytes.data()+phoff+i*56,4);
            if(kind==3) { std::uint64_t offset; std::memcpy(&offset,image.bytes.data()+phoff+i*56+8,8); musl=std::string(reinterpret_cast<const char*>(image.bytes.data()+offset))==MuslInterpreter; }
        }
        if(resolved==MuslInterpreter) result=PrepareMuslImage(image,ProfiledElf{},linked);
        else if(musl) {
            ExecImage interpreter; result=ReadExecModule(MuslInterpreter,interpreter,false); if(result) return result;
            result=PrepareMuslImage(image,interpreter,linked);
        } else result=LinkProfiledModules(image,resolved,[](const std::string& module,ProfiledElf& target) {
            ExecImage loaded; const auto error=ReadExecModule(module,loaded,false);
            if(!error) target=std::move(static_cast<ProfiledElf&>(loaded)); return error;
        },linked);
        if(result) return result;
        static_cast<ProfiledElf&>(image)=std::move(linked);
        image.arguments.auxEntry=image.auxEntry; image.arguments.auxPhdr=image.auxPhdr; image.arguments.auxPhnum=image.auxPhnum;
        image.arguments.auxBase=image.auxBase; image.arguments.execPath=resolved;
        output=std::move(image); return 0;
    } catch(const std::bad_alloc&) { return -12; }
}
std::int64_t LoadExecImage(const std::string& path,ExecImage& output){return LoadExecImageDepth(path,output,0);}
std::int64_t InstallBusyboxAliases(){
    for(const auto name:busyboxfixtures::Applets){
        const std::string path=std::string("/bin/")+name;
        auto result=Call(36,Pointer("busybox"),-100,Pointer(path.c_str()));if(result && result!=-17)return result;
        result=Call(36,Pointer("busybox.moco"),-100,Pointer((path+".moco").c_str()));if(result && result!=-17)return result;
    }
    return 0;
}
static std::int64_t DecodeExecProfile(ExecImage image, const std::vector<unsigned char>& profile, ExecImage& output) {
    if (image.bytes.empty() || image.bytes.size() > 16 * 1024 * 1024 || profile.size() < sizeof(Profile)) return -8;
    Profile header;
    std::memcpy(&header, profile.data(), sizeof(header));
    unsigned char digest[32];
    if (std::memcmp(header.magic, "MOCOELF1", 8) || header.reserved>1 || header.count > 8192 ||
        header.imageBytes != image.bytes.size() || profile.size() != sizeof(header) + header.count * 8) return -8;
    if (!Digest(image.bytes.data(), image.bytes.size(), digest)) return -5;
    if (std::memcmp(digest, header.digest, sizeof(digest))) return -8;
    image.fsProfiled=header.reserved==1;
    if(!image.fsProfiled && !RuntimeUsesNativeFs()) return -95;
    image.sites.resize(static_cast<std::size_t>(header.count));
    if(!image.sites.empty()) std::memcpy(image.sites.data(), profile.data()+sizeof(header), image.sites.size()*8);
    std::sort(image.sites.begin(), image.sites.end());
    if (std::adjacent_find(image.sites.begin(), image.sites.end()) != image.sites.end()) return -8;
    auto validated=ValidateProfiledModule(image,true);
    if(validated) return validated;
    std::uint16_t type; std::memcpy(&type,image.bytes.data()+16,2);
    // Dynamic modules are staged only after the whole dependency graph links.
    bool dynamic=type==3;
    std::uint64_t phoff; std::uint16_t phnum;
    std::memcpy(&phoff,image.bytes.data()+32,8); std::memcpy(&phnum,image.bytes.data()+56,2);
    for(unsigned i=0;i<phnum;++i) { std::uint32_t kind; std::memcpy(&kind,image.bytes.data()+phoff+i*56,4); dynamic=dynamic || kind==2; }
    if(dynamic) { output=std::move(image); return 0; }
    StagedElf staged;
    auto result = StageElf(image.bytes.data(), image.bytes.size(), staged);
    if (result) return result;
    std::uint64_t low = UserMmu::UserEnd, high = 0;
    for (const auto& segment : staged.segments) {
        if (!(segment.elfFlags & 4) || (segment.elfFlags & 3) == 3) return -95;
        low = (std::min)(low, segment.address & ~std::uint64_t(65535));
        high = (std::max)(high, segment.address + segment.size);
    }
    if (((high + 65535) & ~std::uint64_t(65535)) - low > 63 * 1024 * 1024) return -12;
    for (auto encoded : image.sites) {
        const auto site=SiteAddress(encoded);
        if((encoded&FsSiteTag) && header.reserved!=1) return -8;
        bool executable = false;
        for (const auto& segment : staged.segments)
            if ((segment.elfFlags & 1) && site >= segment.address && segment.size >= 2 && site-segment.address <= segment.size-2) executable = true;
        unsigned char instruction[2];
        if (!executable || !staged.memory->CopyIn(instruction, site, 2) || (!(encoded&FsSiteTag) && (instruction[0] != 0x0f || instruction[1] != 0x05))) return -8;
    }
    output = std::move(image);
    return 0;
}
std::int64_t InstallExecImage(const char* path, const void* bytes, std::size_t size, const std::uint64_t* sites, std::size_t count,bool fsProfiled) {
    if (!bytes || !size || size > 16 * 1024 * 1024 || (!sites && count) || count > 8192) return -22;
    Profile header{};
    std::memcpy(header.magic, "MOCOELF1", 8);
    header.imageBytes = size; header.count = count;header.reserved=fsProfiled?1:0;
    if (!Digest(bytes, size, header.digest)) return -5;
    std::vector<unsigned char> profile(sizeof(header) + count*8);
    std::memcpy(profile.data(), &header, sizeof(header));
    if(count) std::memcpy(profile.data()+sizeof(header), sites, count*8);
    auto result = Write(path, bytes, size, 0755);
    if (!result) result = Write(std::string(path)+".moco", profile.data(), profile.size(), 0644);
    return result;
}
static std::int64_t ReadHostBytes(const wchar_t* path, std::size_t limit, std::vector<unsigned char>& bytes) {
        if (!path) return -14;
        HANDLE file = CreateFileFromAppW(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_FILE_NOT_FOUND ? -2 : -5;
        struct Close { HANDLE file; ~Close() { CloseHandle(file); } } close{file};
        LARGE_INTEGER length;
        if (!GetFileSizeEx(file, &length) || length.QuadPart <= 0 || static_cast<std::uint64_t>(length.QuadPart) > limit) return -8;
        bytes.resize(static_cast<std::size_t>(length.QuadPart));
        std::size_t done = 0;
        while (done < bytes.size()) {
            DWORD count;
            const auto requested = static_cast<DWORD>((std::min)(bytes.size() - done, std::size_t(65536)));
            if (!ReadFile(file, bytes.data() + done, requested, &count, nullptr) || !count) return -5;
            done += count;
        }
        return 0;
    }
std::int64_t InstallDataFile(const char* path,const void* data,std::size_t size){return Write(path,data,size,0644);}
std::int64_t LoadHostExecPackage(const wchar_t* elfPath, const wchar_t* profilePath, ExecImage& output) {
    try {
        ExecImage image;
        auto result = ReadHostBytes(elfPath, 16 * 1024 * 1024, image.bytes);
        std::vector<unsigned char> profile;
        if (!result) result = ReadHostBytes(profilePath, 64 + 8192 * 8, profile);
        return result ? result : DecodeExecProfile(std::move(image), profile, output);
    } catch (const std::bad_alloc&) { return -12; }
}
std::int64_t LoadHostGraphicsBundle(const wchar_t* directory, GraphicsBundle& output) {
    if(!directory) return -14;
    const char* paths[]={"/bin/moco-wayland","/bin/moco-wayland-client","/bin/moco-desktop-app","/bin/moco-sessiond","/lib/libweston-10.so.0",
        "/lib/libweston-desktop-10.so.0","/lib/libwayland-server.so.0","/lib/libwayland-client.so.0",
        "/lib/libpixman-1.so.0","/lib/libxkbcommon.so.0","/lib/libdrm.so.2","/lib/libffi.so.8",
        "/lib/libweston-10/headless-backend.so"};
    try {
        GraphicsBundle bundle;
        for(const auto path:paths) {
            const std::string destination(path),leaf=destination.substr(destination.find_last_of('/')+1);
            std::wstring file(directory); file+=L"\\"; file.append(leaf.begin(),leaf.end());
            ExecImage image; const auto status=LoadHostExecPackage(file.c_str(),(file+L".moco").c_str(),image);
            if(status) return status;
            bundle.emplace_back(destination,std::move(image));
        }
        std::wstring alsaFile(directory);alsaFile+=L"/../LinuxAlsa/libasound.so.2";
        ExecImage alsaImage;const auto alsaStatus=LoadHostExecPackage(alsaFile.c_str(),(alsaFile+L".moco").c_str(),alsaImage);
        if(alsaStatus)return alsaStatus;bundle.emplace_back("/lib/libasound.so.2",std::move(alsaImage));
        std::wstring footDirectory(directory);footDirectory+=L"/../LinuxFoot/";
        ExecImage foot;const auto footStatus=LoadHostExecPackage((footDirectory+L"foot").c_str(),(footDirectory+L"foot.moco").c_str(),foot);
        if(footStatus!=-2){
            if(footStatus)return footStatus;bundle.emplace_back("/bin/foot",std::move(foot));
            const char* libraries[]={"libfcft.so.4","libfontconfig.so.1","libfreetype.so.6","libexpat.so.1","libwayland-cursor.so.0"};
            for(const auto name:libraries){std::wstring file=footDirectory;for(const auto c:std::string(name))file+=wchar_t(c);ExecImage image;const auto error=LoadHostExecPackage(file.c_str(),(file+L".moco").c_str(),image);if(error)return error;bundle.emplace_back(std::string("/lib/")+name,std::move(image));}
            const std::pair<const wchar_t*,const char*> files[]={
                {L"DejaVuSansMono.ttf","/usr/share/fonts/DejaVuSansMono.ttf"},
                {L"fonts.conf","/etc/fonts/fonts.conf"},{L"foot.ini","/etc/xdg/foot/foot.ini"},
                {L"foot.terminfo","/usr/share/terminfo/f/foot"},{L"Compose","/etc/xdg/foot/Compose"}};
            for(const auto& file:files){ExecImage image;image.dataOnly=true;const auto error=ReadHostBytes((footDirectory+file.first).c_str(),4*1024*1024,image.bytes);if(error)return error;bundle.emplace_back(file.second,std::move(image));}
        }
        output=std::move(bundle); return 0;
    } catch(const std::bad_alloc&) { return -12; }
}
std::int64_t InstallVfsProgram(const std::string& name, const ExecImage& image) {
    if (name.empty() || name.size() > 32) return -22;
    for (unsigned char ch : name)
        if (!(ch >= 'a' && ch <= 'z') && !(ch >= 'A' && ch <= 'Z') && !(ch >= '0' && ch <= '9') && ch != '-' && ch != '_') return -22;
    const std::string directory = "/home/apps", destination = directory + "/" + name, temporary = destination + ".new";
    auto result = Call(34, -100, Pointer(directory.c_str()), 0755);
    if (result && result != -17) return result;
    result = Call(34, -100, Pointer(temporary.c_str()), 0755);
    if (result) return result; // never reuse a directory from an interrupted install
    const auto program = temporary + "/program";
    result = InstallExecImage(program.c_str(), image.bytes.data(), image.bytes.size(), image.sites.data(), image.sites.size(),image.fsProfiled);
    if (!result) result = Call(276, -100, Pointer(temporary.c_str()), -100, Pointer(destination.c_str()), 1); // RENAME_NOREPLACE
    if (result) {
        const auto profile = program + ".moco";
        Call(35, -100, Pointer(profile.c_str()), 0);
        Call(35, -100, Pointer(program.c_str()), 0);
        Call(35, -100, Pointer(temporary.c_str()), 0x200);
    }
    return result;
}
} } }
