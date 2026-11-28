/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "native_region.h"
#include <windows.h>
#include <memoryapi.h>
#include <cstring>
#include <new>
#include <algorithm>

namespace moco { namespace uwp {
NativeRegion::~NativeRegion() { Reset(); }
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
    if (base_) VirtualFree(base_, 0, MEM_RELEASE);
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
    if (!Protect(0, size_, Access::ReadWrite) || !Write(0, image.bytes.data(), size_)) return false;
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
