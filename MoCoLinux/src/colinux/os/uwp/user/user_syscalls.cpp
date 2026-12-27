/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "user_syscalls.h"
#include "native_host.h"
#include "user_devices.h"
#include <new>

namespace moco { namespace uwp {
void UserSyscalls::Dispatch(X64SyscallFrame& frame) noexcept
{
    std::int64_t result;
    try { result = Invoke(frame); }
    catch (const std::bad_alloc&) { result = -12; }
    catch (...) { result = -5; }
    frame.rax = static_cast<std::uint64_t>(result);
}
std::int64_t UserSyscalls::Invoke(const X64SyscallFrame& frame)
{
    std::int64_t result;
    if (backend_ && backend_->Invoke(frame, memory_, result)) return result;
    if (frame.rax == 19 || frame.rax == 20) { // readv/writev for console/device transports
        struct Vector { std::uint64_t address, length; };
        if (frame.rdx > 1024) return -22;
        std::vector<Vector> vectors(static_cast<std::size_t>(frame.rdx));
        if (!vectors.empty() && !memory_.CopyIn(vectors.data(), frame.rsi, vectors.size() * sizeof(Vector))) return -14;
        std::uint64_t requested = 0;
        for (const auto& vector : vectors) {
            if (vector.length > INT64_MAX - requested) return -22;
            requested += vector.length;
        }
        std::int64_t done = 0;
        for (const auto& vector : vectors) {
            if (!vector.length) continue;
            auto part = frame; part.rax = frame.rax == 19 ? 0 : 1;
            part.rsi = vector.address; part.rdx = vector.length;
            const auto count = Invoke(part);
            if (count < 0) return done ? done : count;
            done += count;
            if (static_cast<std::uint64_t>(count) < vector.length) break;
        }
        return done;
    }
    switch (frame.rax) {
    case 0: // read: optional nonblocking console transport on fd 0
        if (!devices_) return -38;
        if (frame.rdi != 0) return -9;
        if (frame.rdx > static_cast<std::uint64_t>(SIZE_MAX)) return -22;
        return devices_->ConsoleRead(memory_, frame.rsi, static_cast<std::size_t>(frame.rdx));
    case 1: // write: stdout/stderr share one host console sink
        if (!devices_) return -38;
        if (frame.rdi != 1 && frame.rdi != 2) return -9;
        if (frame.rdx > static_cast<std::uint64_t>(SIZE_MAX)) return -22;
        return devices_->ConsoleWrite(memory_, frame.rsi, static_cast<std::size_t>(frame.rdx));
    case 9: { // x86-64 mmap: addr, len, prot, flags, fd, offset
        constexpr std::uint64_t PrivateAnonymous = 0x22, SharedAnonymous = 0x21;
        constexpr std::uint64_t NoReplace = 0x100000;
        if (frame.rdx & ~7ULL) return -22;
        const auto flags=frame.r10 & ~(NoReplace|0x4000000ULL); // Ignore the optional MAP_UNINITIALIZED hint.
        if (flags != PrivateAnonymous && flags != SharedAnonymous) return -95;
        if (frame.r9) return -22;
        if (flags==SharedAnonymous) return memory_.MapSharedAnonymous(frame.rdi,frame.rsi,static_cast<unsigned>(frame.rdx),(frame.r10&NoReplace)!=0);
        return memory_.MapAnonymous(frame.rdi, frame.rsi, static_cast<unsigned>(frame.rdx),
            (frame.r10 & NoReplace) != 0);
    }
    case 26: // msync
        if(frame.rdx&~7ULL) return -22;
        return memory_.SyncMapped(frame.rdi,frame.rsi,static_cast<unsigned>(frame.rdx));
    case 10: // mprotect
        if (frame.rdx & ~7ULL) return -22;
        return memory_.Protect(frame.rdi, frame.rsi, static_cast<unsigned>(frame.rdx));
    case 11: // munmap
        return memory_.Unmap(frame.rdi, frame.rsi);
    case 228: { // clock_gettime, CLOCK_MONOTONIC only
        if (frame.rdi != 1) return -22;
        struct Timespec64 { std::int64_t seconds, nanoseconds; };
        static_assert(sizeof(Timespec64) == 16, "Linux x86-64 timespec layout");
        const auto ticks = Monotonic100ns();
        const Timespec64 time = { static_cast<std::int64_t>(ticks / 10000000),
            static_cast<std::int64_t>((ticks % 10000000) * 100) };
        return memory_.CopyOut(frame.rsi, &time, sizeof(time)) ? 0 : -14;
    }
    default:
        return -38; // ENOSYS: never pretend that an unimplemented call succeeded
    }
}
} }
