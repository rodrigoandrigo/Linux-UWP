/* SPDX-License-Identifier: GPL-2.0-or-later */
// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string>

namespace moco {
namespace uwp {

// Host services for a future native user-mode architecture port.
// This is NOT the existing coLinux driver ABI and cannot execute vmlinux.
// Guest RAM is data, never an executable image or a host physical address.
class GuestMemory final {
public:
    GuestMemory() = default;
    ~GuestMemory();
    GuestMemory(const GuestMemory&) = delete;
    GuestMemory& operator=(const GuestMemory&) = delete;
    bool Allocate(std::uint64_t bytes) noexcept;
    void Reset() noexcept;
    void* Range(std::uint64_t offset, std::size_t bytes) noexcept;
    std::uint64_t Size() const noexcept { return size_; }
private:
    void* data_ = nullptr;
    std::uint64_t size_ = 0;
};

// Fixed-size, existing raw images only. No implicit creation or truncation.
// Host path must be accessible to the AppContainer (for example LocalFolder).
// Calls are synchronous; the kernel adapter must use a worker, not the UI thread.
class BlockImage final {
public:
    BlockImage() = default;
    ~BlockImage();
    BlockImage(const BlockImage&) = delete;
    BlockImage& operator=(const BlockImage&) = delete;
    bool Open(const std::wstring& path, bool writable) noexcept;
    void Close() noexcept;
    bool Read(std::uint64_t offset, void* buffer, std::size_t bytes) noexcept;
    bool Write(std::uint64_t offset, const void* buffer, std::size_t bytes) noexcept;
    bool Flush() noexcept;
    std::uint64_t Size() const noexcept;
private:
    bool Transfer(std::uint64_t offset, void* buffer, std::size_t bytes, bool write) noexcept;
    mutable std::mutex mutex_;
    void* handle_ = nullptr;
    std::uint64_t size_ = 0;
    bool writable_ = false;
};

// Monotonic host time, not wall-clock time. Units are 100 ns, as in MoCoLinux.
std::uint64_t Monotonic100ns() noexcept;

} // namespace uwp
} // namespace moco
