/* SPDX-License-Identifier: GPL-2.0-or-later */
// SPDX-License-Identifier: GPL-2.0-only
#include "native_host.h"
#include <windows.h>
#include <memoryapi.h>
#include <fileapifromapp.h>
#include <chrono>
#include <algorithm>
#include <limits>

namespace moco {
namespace uwp {

GuestMemory::~GuestMemory() { Reset(); }

bool GuestMemory::Allocate(std::uint64_t bytes) noexcept
{
    // Keep an existing allocation intact on failure. 4 KiB guest page granularity.
    if (!bytes || bytes % 4096 || bytes > (std::numeric_limits<SIZE_T>::max)())
        return false;
    void* next = VirtualAllocFromApp(nullptr, static_cast<SIZE_T>(bytes),
        MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (!next) return false;
    Reset();
    data_ = next;
    size_ = bytes;
    return true;
}

void GuestMemory::Reset() noexcept
{
    if (data_) VirtualFree(data_, 0, MEM_RELEASE);
    data_ = nullptr;
    size_ = 0;
}

void* GuestMemory::Range(std::uint64_t offset, std::size_t bytes) noexcept
{
    if (!data_ || offset > size_ || bytes > size_ - offset) return nullptr;
    return static_cast<unsigned char*>(data_) + static_cast<SIZE_T>(offset);
}

BlockImage::~BlockImage() { Close(); }

bool BlockImage::Open(const std::wstring& path, bool writable) noexcept
{
    std::lock_guard<std::mutex> lock(mutex_);
    HANDLE next = CreateFileFromAppW(path.c_str(), GENERIC_READ | (writable ? GENERIC_WRITE : 0),
        writable ? 0 : FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (next == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER length;
    if (!GetFileSizeEx(next, &length) || length.QuadPart <= 0 || length.QuadPart % 512) {
        CloseHandle(next);
        return false;
    }
    if (handle_) CloseHandle(handle_);
    handle_ = next;
    size_ = static_cast<std::uint64_t>(length.QuadPart);
    writable_ = writable;
    return true;
}

void BlockImage::Close() noexcept
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (handle_) CloseHandle(handle_);
    handle_ = nullptr;
    size_ = 0;
    writable_ = false;
}

std::uint64_t BlockImage::Size() const noexcept
{
    std::lock_guard<std::mutex> lock(mutex_);
    return size_;
}

bool BlockImage::Transfer(std::uint64_t offset, void* buffer, std::size_t bytes, bool write) noexcept
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (!handle_ || (write && !writable_) || offset > size_ || bytes > size_ - offset ||
        (bytes && !buffer) || offset % 512 || bytes % 512) return false;
    LARGE_INTEGER position;
    position.QuadPart = static_cast<LONGLONG>(offset);
    if (!SetFilePointerEx(handle_, position, nullptr, FILE_BEGIN)) return false;
    auto data = static_cast<unsigned char*>(buffer);
    while (bytes) {
        const DWORD chunk = static_cast<DWORD>((std::min)(bytes, std::size_t(1024 * 1024)));
        DWORD done = 0;
        const BOOL ok = write ? WriteFile(handle_, data, chunk, &done, nullptr)
                              : ReadFile(handle_, data, chunk, &done, nullptr);
        if (!ok || done == 0) return false;
        data += done;
        bytes -= done;
    }
    return true;
}

bool BlockImage::Read(std::uint64_t offset, void* buffer, std::size_t bytes) noexcept
{ return Transfer(offset, buffer, bytes, false); }

bool BlockImage::Write(std::uint64_t offset, const void* buffer, std::size_t bytes) noexcept
{ return Transfer(offset, const_cast<void*>(buffer), bytes, true); }

bool BlockImage::Flush() noexcept
{
    std::lock_guard<std::mutex> lock(mutex_);
    return handle_ && (!writable_ || FlushFileBuffers(handle_));
}

std::uint64_t Monotonic100ns() noexcept
{
    using ticks = std::chrono::duration<std::uint64_t, std::ratio<1, 10000000>>;
    return std::chrono::duration_cast<ticks>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

} // namespace uwp
} // namespace moco
