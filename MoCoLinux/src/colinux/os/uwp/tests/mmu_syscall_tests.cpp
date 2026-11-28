/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "../user/user_syscalls.h"
#include <array>
#include <cstdio>
#include <cstdlib>
#include <limits>

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "FAIL MMU/syscall line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

void TestMmuSyscalls()
{
    using namespace moco::uwp;
    UserMmu memory(8);
    const auto mapped = memory.MapAnonymous(0x20000, 8192, 3, true);
    CHECK(mapped == 0x20000);
    CHECK(memory.MappedPages() == 2);
    CHECK(memory.MapAnonymous(0x20000, 4096, 3, true) == -17);
    CHECK(memory.MapAnonymous(0x20001, 4096, 3, true) == -22);
    CHECK(memory.MapAnonymous(UserMmu::UserEnd, 4096, 3, true) == -22);
    CHECK(memory.MapAnonymous(0, 9 * 4096, 3) == -12);
    CHECK(memory.MapAnonymous(0, 4096, 4) == -95);
    CHECK(memory.MapAnonymous(0, (std::numeric_limits<std::uint64_t>::max)(), 3) == -22);
    std::array<unsigned char, 64> source, target;
    source.fill(0xac);
    CHECK(memory.CopyIn(target.data(), 0x20000, target.size()));
    for (auto value : target) CHECK(value == 0);
    CHECK(memory.CopyOut(0x20ff0, source.data(), source.size()));
    CHECK(memory.CopyIn(target.data(), 0x20ff0, target.size()));
    CHECK(source == target); // crosses a guest page boundary
    auto child = memory.Clone();
    CHECK(child);
    source.fill(0x25);
    CHECK(child->CopyOut(0x20ff0, source.data(), source.size()));
    CHECK(memory.CopyIn(target.data(), 0x20ff0, target.size()));
    for (auto value : target) CHECK(value == 0xac);
    CHECK(child->CopyIn(target.data(), 0x20ff0, target.size()));
    CHECK(source == target);
    CHECK(memory.Protect(0x21000, 4096, 1) == 0);
    CHECK(!memory.CopyOut(0x20ff0, source.data(), source.size()));
    CHECK(memory.CopyIn(target.data(), 0x20ff0, target.size()));
    for (auto value : target) CHECK(value == 0xac); // failed copy made no partial write
    CHECK(memory.Protect(0x20000, 3 * 4096, 0) == -12);
    CHECK(memory.CopyIn(target.data(), 0x20ff0, target.size()));
    CHECK(memory.Protect(0x21000, 4096, 0) == 0);
    CHECK(!memory.CopyIn(target.data(), 0x21000, 1));
    CHECK(memory.Unmap(0x20000, 1) == 0);
    CHECK(memory.MappedPages() == 1);
    CHECK(!memory.CopyIn(target.data(), 0x20000, 1));
    CHECK(memory.Unmap(0x20000, 4096) == 0); // unmapped hole allowed
    CHECK(child->CopyIn(target.data(), 0x20000, 1));
    CHECK(!child->CopyIn(target.data(), UserMmu::UserEnd - 1, 2));
    CHECK(!child->CopyIn(target.data(), 0xffff800000000000ULL, 1));
    CHECK(!child->CopyOut(0x20000, nullptr, 1));

    UserMmu process(4);
    UserSyscalls syscalls(process);
    X64SyscallFrame frame;
    frame.rax = 9; frame.rsi = 8192; frame.rdx = 3; frame.r10 = 0x22;
    frame.r8 = (std::numeric_limits<std::uint64_t>::max)();
    syscalls.Dispatch(frame);
    CHECK(static_cast<std::int64_t>(frame.rax) > 0);
    const auto address = frame.rax;
    CHECK(frame.rsi == 8192 && frame.rdx == 3 && frame.r10 == 0x22);
    frame = {}; frame.rax = 228; frame.rdi = 1; frame.rsi = address + 4090;
    syscalls.Dispatch(frame); // timespec crosses two pages
    CHECK(frame.rax == 0);
    std::array<std::int64_t, 2> time;
    CHECK(process.CopyIn(time.data(), address + 4090, 16));
    CHECK(time[0] >= 0 && time[1] >= 0 && time[1] < 1000000000);
    frame.rax = 228; frame.rsi = UserMmu::UserEnd;
    syscalls.Dispatch(frame);
    CHECK(static_cast<std::int64_t>(frame.rax) == -14);
    frame = {}; frame.rax = 10; frame.rdi = address; frame.rsi = 8192; frame.rdx = 1;
    syscalls.Dispatch(frame);
    CHECK(frame.rax == 0);
    frame = {}; frame.rax = 228; frame.rdi = 1; frame.rsi = address;
    syscalls.Dispatch(frame);
    CHECK(static_cast<std::int64_t>(frame.rax) == -14);
    frame = {}; frame.rax = 11; frame.rdi = address; frame.rsi = 8192;
    syscalls.Dispatch(frame);
    CHECK(frame.rax == 0 && process.MappedPages() == 0);
    frame = {}; frame.rax = 9; frame.rsi = 4096; frame.rdx = 3; frame.r10 = 0x32;
    syscalls.Dispatch(frame); // MAP_FIXED requires semantics not yet implemented
    CHECK(static_cast<std::int64_t>(frame.rax) == -95);
    frame = {}; frame.rax = 9; frame.rsi = 4096; frame.rdx = 0x100000003ULL; frame.r10 = 0x22;
    syscalls.Dispatch(frame);
    CHECK(static_cast<std::int64_t>(frame.rax) == -22);
    frame = {}; frame.rax = 0x40000009; // x32 ABI is not x86-64
    syscalls.Dispatch(frame);
    CHECK(static_cast<std::int64_t>(frame.rax) == -38);
    frame = {}; frame.rax = 59;
    syscalls.Dispatch(frame); 
    CHECK(static_cast<std::int64_t>(frame.rax) == -38); // no simulated execve success
    std::puts("PASS: MMU cross-page copies, permissions, COW isolation, syscall x64 ABI and negative errno");
}

