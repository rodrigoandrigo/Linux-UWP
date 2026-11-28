/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "elf_exec.h"
#include "lkl_host_ops.h"
#include "../user/elf_stage.h"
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
std::int64_t LoadExecImage(const std::string& path, ExecImage& output) {
    if (path.empty()) return -2;
    if (path.size() > 4080) return -36;
    auto result = Call(48, -100, Pointer(path.c_str()), 1); // executable access
    if (result) return result;
    ExecImage image;
    result = Read(path, 16 * 1024 * 1024, image.bytes);
    if (result) return result;
    std::vector<unsigned char> profile;
    result = Read(path + ".moco", 64 + 128 * 8, profile);
    if (result) return result == -2 ? -8 : result;
    return DecodeExecProfile(std::move(image), profile, output);
}
static std::int64_t DecodeExecProfile(ExecImage image, const std::vector<unsigned char>& profile, ExecImage& output) {
    if (image.bytes.empty() || image.bytes.size() > 16 * 1024 * 1024 || profile.size() < sizeof(Profile)) return -8;
    Profile header;
    std::memcpy(&header, profile.data(), sizeof(header));
    unsigned char digest[32];
    if (std::memcmp(header.magic, "MOCOELF1", 8) || header.reserved || !header.count || header.count > 128 ||
        header.imageBytes != image.bytes.size() || profile.size() != sizeof(header) + header.count * 8) return -8;
    if (!Digest(image.bytes.data(), image.bytes.size(), digest)) return -5;
    if (std::memcmp(digest, header.digest, sizeof(digest))) return -8;
    image.sites.resize(static_cast<std::size_t>(header.count));
    std::memcpy(image.sites.data(), profile.data()+sizeof(header), image.sites.size()*8);
    std::sort(image.sites.begin(), image.sites.end());
    if (std::adjacent_find(image.sites.begin(), image.sites.end()) != image.sites.end()) return -8;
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
    for (auto site : image.sites) {
        bool executable = false;
        for (const auto& segment : staged.segments)
            if ((segment.elfFlags & 1) && site >= segment.address && segment.size >= 2 && site-segment.address <= segment.size-2) executable = true;
        unsigned char instruction[2];
        if (!executable || !staged.memory->CopyIn(instruction, site, 2) || instruction[0] != 0x0f || instruction[1] != 0x05) return -8;
    }
    output = std::move(image);
    return 0;
}
std::int64_t InstallExecImage(const char* path, const void* bytes, std::size_t size, const std::uint64_t* sites, std::size_t count) {
    if (!bytes || !size || size > 16 * 1024 * 1024 || !sites || !count || count > 128) return -22;
    Profile header{};
    std::memcpy(header.magic, "MOCOELF1", 8);
    header.imageBytes = size; header.count = count;
    if (!Digest(bytes, size, header.digest)) return -5;
    std::vector<unsigned char> profile(sizeof(header) + count*8);
    std::memcpy(profile.data(), &header, sizeof(header));
    std::memcpy(profile.data()+sizeof(header), sites, count*8);
    auto result = Write(path, bytes, size, 0755);
    if (!result) result = Write(std::string(path)+".moco", profile.data(), profile.size(), 0644);
    return result;
}
std::int64_t LoadHostExecPackage(const wchar_t* elfPath, const wchar_t* profilePath, ExecImage& output) {
    auto read = [](const wchar_t* path, std::size_t limit, std::vector<unsigned char>& bytes) -> std::int64_t {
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
    };
    try {
        ExecImage image;
        auto result = read(elfPath, 16 * 1024 * 1024, image.bytes);
        std::vector<unsigned char> profile;
        if (!result) result = read(profilePath, 64 + 128 * 8, profile);
        return result ? result : DecodeExecProfile(std::move(image), profile, output);
    } catch (const std::bad_alloc&) { return -12; }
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
    result = InstallExecImage(program.c_str(), image.bytes.data(), image.bytes.size(), image.sites.data(), image.sites.size());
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
