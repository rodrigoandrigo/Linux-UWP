/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "native_region.h"
#include <windows.h>
#include <memoryapi.h>
#include <cstring>
#include <new>
#include <algorithm>

namespace moco { namespace uwp {
namespace {
struct ModuleRegistration {
    std::vector<RUNTIME_FUNCTION> functions;
    bool registered=false;
    ~ModuleRegistration() { if(registered) RtlDeleteFunctionTable(functions.data()); }
};
}
bool NativeRegion::RegisterModule(const std::vector<std::pair<std::uint64_t,std::uint64_t>>& ranges,std::size_t meta,void* handler,void* cookie) {
    if(ranges.empty()) return true;
    if(registration_ || !handler || !cookie || meta>size_ || 8192>size_-meta) return false;
    try {
        auto registration=std::make_unique<ModuleRegistration>();
        if(!Protect(meta,8192,Access::ReadWrite)) return false;
        unsigned char unwind[16]={9,0,0,0}; const auto thunk=static_cast<DWORD>(meta+4096);
        std::memcpy(unwind+4,&thunk,4); std::memcpy(unwind+8,&cookie,8);
        unsigned char code[]={0x48,0xb8,0,0,0,0,0,0,0,0,0xff,0xe0}; std::memcpy(code+2,&handler,8);
        if(!Write(meta,unwind,sizeof(unwind)) || !Write(meta+4096,code,sizeof(code))) return false;
        const auto base=reinterpret_cast<std::uintptr_t>(base_);
        for(const auto& range:ranges) {
            if(range.first<base || range.second<=range.first || range.second-base>meta) return false;
            registration->functions.push_back({static_cast<DWORD>(range.first-base),static_cast<DWORD>(range.second-base),static_cast<DWORD>(meta)});
        }
        std::sort(registration->functions.begin(),registration->functions.end(),[](const auto& a,const auto& b) { return a.BeginAddress<b.BeginAddress; });
        if(registration->functions.empty() || !Protect(meta,4096,Access::Read) || !Protect(meta+4096,4096,Access::ExecuteRead)) return false;
        if(!RtlAddFunctionTable(registration->functions.data(),static_cast<DWORD>(registration->functions.size()),base)) return false;
        registration->registered=true; registration_=registration.release(); return true;
    } catch(const std::bad_alloc&) { return false; }
}
NativeSection::~NativeSection() {
    if(view_) UnmapViewOfFile(view_);
    if(handle_) CloseHandle(handle_);
}
bool NativeSection::Create() {
    if(handle_) return true;
    handle_=CreateFileMappingFromApp(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE|SEC_RESERVE,Limit,nullptr);
    if(!handle_) return false;
    view_=MapViewOfFileFromApp(handle_,FILE_MAP_READ|FILE_MAP_WRITE,0,Limit);
    if(!view_) { CloseHandle(handle_); handle_=nullptr; return false; }
    return true;
}
bool NativeSection::Commit(std::size_t bytes) {
    if(bytes>Limit || !Create()) return false;
    const auto rounded=(bytes+4095)&~std::size_t(4095);
    if(rounded<=committed_) return true;
    if(!VirtualAllocFromApp(static_cast<unsigned char*>(view_)+committed_,rounded-committed_,MEM_COMMIT,PAGE_READWRITE)) return false;
    committed_=rounded; return true;
}
NativeRegion::~NativeRegion() { Reset(); }
bool NativeRegion::MapShared(const std::shared_ptr<NativeSection>& section,std::size_t offset,std::size_t bytes,std::uintptr_t exactAddress) {
    const auto prefix=offset%65536;
    if(!section || !bytes || offset%4096 || bytes%4096 || offset>NativeSection::Limit || bytes>NativeSection::Limit-offset ||
        (exactAddress && (exactAddress<65536+prefix || (exactAddress-prefix)%65536))) { error_=ERROR_INVALID_PARAMETER; return false; }
    if(!section->Commit(offset+bytes)) { error_=ERROR_NOT_ENOUGH_MEMORY; return false; }
    if(exactAddress) {
        MEMORY_BASIC_INFORMATION info{};
        const auto requested=exactAddress-prefix;
        if(!VirtualQuery(reinterpret_cast<void*>(requested),&info,sizeof(info)) || info.State!=MEM_FREE || info.RegionSize<bytes+prefix) {
            error_=ERROR_INVALID_ADDRESS; return false;
        }
    }
    std::vector<Access> access(bytes/4096,Access::None);
    auto view=MapViewOfFile3FromApp(section->Handle(),GetCurrentProcess(),exactAddress ? reinterpret_cast<void*>(exactAddress-prefix) : nullptr,
        offset-prefix,bytes+prefix,0,PAGE_READWRITE,nullptr,0);
    if(!view) { error_=GetLastError(); return false; }
    // Windows requires a 64 KiB section offset. The prefix is outside the Linux
    // mapping and must not expose preceding file pages through this alias.
    ULONG previous;
    if(prefix && !VirtualProtectFromApp(view,prefix,PAGE_NOACCESS,&previous)) {
        error_=GetLastError(); UnmapViewOfFile(view); return false;
    }
    Reset(); view_=view; base_=static_cast<unsigned char*>(view)+prefix; size_=bytes;
    section_=section; sectionOffset_=offset; access_.swap(access);
    if(!Protect(0,bytes,Access::None)) { const auto e=error_; Reset(); error_=e; return false; }
    error_=ERROR_SUCCESS; return true;
}
bool NativeRegion::Allocate(std::size_t bytes, std::uintptr_t exactAddress)
{
    // Explicit per-region limit; allocation metadata/other regions are separate.
    if (!bytes || bytes % 4096 || bytes > 64 * 1024 * 1024 ||
        (exactAddress && (exactAddress < 65536 || exactAddress % 65536 ||
            bytes > UINTPTR_MAX - exactAddress))) {
        error_ = ERROR_INVALID_PARAMETER;
        return false;
    }
    try {
        std::vector<Access> nextAccess(bytes / 4096, Access::ReadWrite);
        void* next = VirtualAllocFromApp(reinterpret_cast<void*>(exactAddress), bytes,
            MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        if (!next) { error_ = GetLastError(); return false; }
        if (exactAddress && reinterpret_cast<std::uintptr_t>(next) != exactAddress) {
            VirtualFree(next, 0, MEM_RELEASE);
            error_ = ERROR_INVALID_ADDRESS;
            return false;
        }
        Reset();
        base_ = next;
        size_ = bytes;
        access_.swap(nextAccess);
        error_ = ERROR_SUCCESS;
        return true;
    } catch (const std::bad_alloc&) { error_ = ERROR_NOT_ENOUGH_MEMORY; return false; }
}
bool NativeRegion::Protect(std::size_t offset, std::size_t bytes, Access access)
{
    if (!base_ || !bytes || offset % 4096 || bytes % 4096 ||
        offset > size_ || bytes > size_ - offset) {
        error_ = ERROR_INVALID_PARAMETER;
        return false;
    }
    ULONG protection;
    switch (access) {
    case Access::None: protection = PAGE_NOACCESS; break;
    case Access::Read: protection = PAGE_READONLY; break;
    case Access::ReadWrite: protection = PAGE_READWRITE; break;
    case Access::ExecuteRead: protection = PAGE_EXECUTE_READ; break;
    default: error_ = ERROR_INVALID_PARAMETER; return false;
    }
    if(section_) {
        if(access==Access::ExecuteRead) { error_=ERROR_ACCESS_DENIED; return false; }
        const auto committed=section_->Committed();
        const auto start=sectionOffset_+offset;
        const auto count=start<committed ? (std::min)(bytes,committed-start) : 0;
        if(access!=Access::None && count!=bytes) { error_=ERROR_INVALID_ADDRESS; return false; }
        ULONG previous;
        if(count && !VirtualProtectFromApp(static_cast<unsigned char*>(base_)+offset,count,protection,&previous)) { error_=GetLastError(); return false; }
        std::fill(access_.begin()+offset/4096,access_.begin()+(offset+bytes)/4096,access);
        error_=ERROR_SUCCESS; return true;
    }
    auto address = static_cast<unsigned char*>(base_) + offset;
    // No RWX mode: executable pages are sealed after writing.
    if (access == Access::ExecuteRead &&
        !FlushInstructionCache(GetCurrentProcess(), address, bytes)) {
        error_ = GetLastError();
        return false;
    }
    ULONG previous;
    if (!VirtualProtectFromApp(address, bytes, protection, &previous)) {
        error_ = GetLastError();
        return false;
    }
    std::fill(access_.begin() + offset / 4096, access_.begin() + (offset + bytes) / 4096, access);
    error_ = ERROR_SUCCESS;
    return true;
}
bool NativeRegion::Check(std::size_t offset, std::size_t bytes, bool write) const
{
    if (!base_ || offset > size_ || bytes > size_ - offset) return false;
    if (!bytes) return true;
    for (auto page = offset / 4096; page <= (offset + bytes - 1) / 4096; ++page) {
        if (access_[page] == Access::None || (write && access_[page] != Access::ReadWrite)) return false;
    }
    return true;
}
bool NativeRegion::Read(std::size_t offset, void* output, std::size_t bytes) const
{
    if ((bytes && !output) || !Check(offset, bytes, false)) return false;
    if (bytes) std::memcpy(output, static_cast<unsigned char*>(base_) + offset, bytes);
    return true;
}
bool NativeRegion::Write(std::size_t offset, const void* input, std::size_t bytes)
{
    if ((bytes && !input) || !Check(offset, bytes, true)) return false;
    if (bytes) std::memcpy(static_cast<unsigned char*>(base_) + offset, input, bytes);
    return true;
}
void NativeRegion::Reset()
{
    delete static_cast<ModuleRegistration*>(registration_); registration_=nullptr;
    if(view_) UnmapViewOfFile(view_);
    else if (base_) VirtualFree(base_, 0, MEM_RELEASE);
    view_=nullptr; section_.reset(); sectionOffset_=0;
    base_ = nullptr;
    size_ = 0;
    access_.clear();
}
bool NativeRegion::Capture(Image& output)
{
    if (!base_) { error_ = ERROR_INVALID_ADDRESS; return false; }
    try {
        Image next;
        next.address = reinterpret_cast<std::uintptr_t>(base_);
        next.access = access_; next.bytes.resize(size_);
        // Shared views keep their live contents in the section, not a stale bank.
        if(section_) { output=std::move(next); error_=ERROR_SUCCESS; return true; }
        for (std::size_t page = 0; page < next.access.size(); ++page) {
            const auto offset = page * 4096;
            const bool hidden = next.access[page] == Access::None;
            if (hidden && !Protect(offset, 4096, Access::Read)) return false;
            std::memcpy(next.bytes.data() + offset, static_cast<const unsigned char*>(base_) + offset, 4096);
            if (hidden && !Protect(offset, 4096, Access::None)) {
                const auto failure = error_;
                Reset(); error_ = failure; return false; // fail closed if protection rollback fails
            }
        }
        output = std::move(next); error_ = ERROR_SUCCESS; return true;
    } catch (const std::bad_alloc&) { error_ = ERROR_NOT_ENOUGH_MEMORY; return false; }
}
bool NativeRegion::Valid(const Image& image)
{
    const auto size = image.bytes.size();
    if (!image.address || image.address < 65536 || image.address % 65536 || !size || size % 4096 ||
        size > 64 * 1024 * 1024 || size > UINTPTR_MAX - image.address || image.access.size() != size / 4096) {
        return false;
    }
    for (auto access : image.access) if (access != Access::None && access != Access::Read &&
        access != Access::ReadWrite && access != Access::ExecuteRead) return false;
    return true;
}
bool NativeRegion::Install(const Image& image)
{
    if(image.bytes.size()!=size_ || image.access.size()!=size_/4096) { error_=ERROR_INVALID_DATA; return false; }
    if (!section_ && (!Protect(0, size_, Access::ReadWrite) || !Write(0, image.bytes.data(), size_))) return false;
    for (std::size_t page = 0; page < image.access.size();) {
        auto end = page + 1;
        while (end < image.access.size() && image.access[end] == image.access[page]) ++end;
        if (!Protect(page * 4096, (end-page) * 4096, image.access[page])) return false;
        page = end;
    }
    return true;
}
bool NativeRegion::Apply(const Image& image)
{
    if (!Valid(image) || !base_ || image.address != reinterpret_cast<std::uintptr_t>(base_) || image.bytes.size() != size_) {
        error_ = ERROR_INVALID_DATA; return false;
    }
    Image previous;
    if (!Capture(previous)) return false;
    if (Install(image)) { error_ = ERROR_SUCCESS; return true; }
    const auto failure = error_;
    if (!Install(previous)) Reset(); // fail closed if the OS cannot restore protections
    error_ = failure; return false;
}
bool NativeRegion::Restore(const Image& image)
{
    if (base_) { error_ = ERROR_ALREADY_EXISTS; return false; }
    if (!Valid(image)) { error_ = ERROR_INVALID_DATA; return false; }
    NativeRegion next;
    if (!next.Allocate(image.bytes.size(), image.address) || !next.Install(image)) { error_ = next.LastError(); return false; }
    std::swap(base_, next.base_); std::swap(size_, next.size_); access_.swap(next.access_);
    error_ = ERROR_SUCCESS; return true;
}
} }
