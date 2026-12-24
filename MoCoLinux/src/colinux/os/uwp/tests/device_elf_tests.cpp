/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "../user/elf_stage.h"
#include "../user/user_devices.h"
#include "../user/user_syscalls.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "FAIL devices/ELF line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

namespace {
template<class T> void Put(std::vector<unsigned char>& bytes, std::size_t offset, T value)
{ std::memcpy(bytes.data() + offset, &value, sizeof(value)); }
std::vector<unsigned char> Fixture()
{
    std::vector<unsigned char> bytes(4100);
    const unsigned char ident[] = {0x7f, 'E', 'L', 'F', 2, 1, 1};
    std::memcpy(bytes.data(), ident, sizeof(ident));
    Put<std::uint16_t>(bytes, 16, 2); Put<std::uint16_t>(bytes, 18, 62);
    Put<std::uint32_t>(bytes, 20, 1); Put<std::uint64_t>(bytes, 24, 0x400000);
    Put<std::uint64_t>(bytes, 32, 64); Put<std::uint16_t>(bytes, 52, 64);
    Put<std::uint16_t>(bytes, 54, 56); Put<std::uint16_t>(bytes, 56, 1);
    Put<std::uint32_t>(bytes, 64, 1); Put<std::uint32_t>(bytes, 68, 5);
    Put<std::uint64_t>(bytes, 72, 4096); Put<std::uint64_t>(bytes, 80, 0x400000);
    Put<std::uint64_t>(bytes, 96, 4); Put<std::uint64_t>(bytes, 104, 8192);
    Put<std::uint64_t>(bytes, 112, 4096);
    bytes[4096] = 0x90; bytes[4097] = 0x90; bytes[4098] = 0xc3;
    return bytes;
}
}
void TestDevicesElf()
{
    using namespace moco::uwp;
    UserDevices devices;
    CHECK(devices.ConsolePoll(false) == 0 && devices.ConsolePoll(true) == 0x104);
    UserMmu memory(4);
    CHECK(memory.MapAnonymous(0x10000, 4096, 3, true) == 0x10000);
    CHECK(memory.CopyOut(0x10000, "hello", 5));
    UserSyscalls syscalls(memory, &devices);
    X64SyscallFrame frame;
    frame.rax = 1; frame.rdi = 1; frame.rsi = 0x10000; frame.rdx = 5;
    syscalls.Dispatch(frame);
    CHECK(frame.rax == 5 && devices.TakeConsoleOutput() == "hello");
    frame.rax = 0; frame.rdi = 0;
    syscalls.Dispatch(frame);
    CHECK(static_cast<std::int64_t>(frame.rax) == -11);
    CHECK(devices.FeedConsole("abc"));
    CHECK(devices.ConsolePoll(false) == 0x41);
    CHECK(devices.ConsoleRead(memory, 0xffffffffffffffffULL, 3) == -14);
    CHECK(devices.ConsolePoll(false) == 0x41);
    CHECK(devices.ConsoleRead(memory, 0x10000, 3) == 3);
    CHECK(devices.ConsolePoll(false) == 0);
    char input[3];
    CHECK(memory.CopyIn(input, 0x10000, 3) && !std::memcmp(input, "abc", 3));
    CHECK(!devices.FeedConsole(std::string(65537, 'x')));
    CHECK(devices.FeedConsole("z"));
    devices.CloseConsoleInput();
    CHECK(devices.ConsolePoll(false) == 0x51);
    CHECK(!devices.FeedConsole("after EOF"));
    CHECK(devices.ConsoleRead(memory, 0x10000, 8) == 1);
    CHECK(devices.ConsoleRead(memory, 0x10000, 8) == 0);
    CHECK(devices.ConsolePoll(false) == 0x51);
    for (unsigned i = 0; i < 16; ++i) CHECK(devices.ConsoleWrite(memory, 0x10000, 4096) == 4096);
    CHECK(devices.ConsolePoll(true) == 0 && devices.ConsoleWrite(memory, 0x10000, 1) == -11);
    CHECK(devices.TakeConsoleOutput().size() == 65536 && devices.ConsolePoll(true) == 0x104);
    frame.rax = 1; frame.rdi = 3;
    syscalls.Dispatch(frame);
    CHECK(static_cast<std::int64_t>(frame.rax) == -9);
    HostInput event = {HostInput::Kind::Key, 65, 0, 0, true}, received;
    for (unsigned i = 0; i < 1024; ++i) CHECK(devices.PushInput(event));
    CHECK(!devices.PushInput(event));
    for (unsigned i = 0; i < 1024; ++i) CHECK(devices.PopInput(received) && received.code == 65 && received.pressed);
    CHECK(devices.PopInput(received) && received.kind==HostInput::Kind::FocusLost);
    CHECK(!devices.PopInput(received));
    std::uint64_t generation = 0;
    std::vector<std::uint32_t> pixels;
    CHECK(devices.Snapshot(generation, pixels));
    CHECK(pixels.size() == 1280 * 720 && pixels[0] == 0xff000000);
    CHECK(!devices.Snapshot(generation, pixels));
    const std::uint32_t pattern[] = {0xff0000ff, 0xff00ff00, 0xffff0000, 0xffffffff};
    CHECK(devices.WritePixels(1278, 718, 2, 2, pattern, sizeof(pattern), 8));
    CHECK(!devices.WritePixels(1279, 718, 2, 2, pattern, sizeof(pattern), 8));
    CHECK(!devices.WritePixels(0, 0, 2, 2, pattern, sizeof(pattern), (std::numeric_limits<std::size_t>::max)()));
    CHECK(!devices.WritePixels(0, 0, 2, 2, pattern, sizeof(pattern) - 1, 8));
    CHECK(devices.Snapshot(generation, pixels));
    CHECK(pixels[718 * 1280 + 1278] == pattern[0]);
    CHECK(pixels[719 * 1280 + 1279] == pattern[3]);

    auto elf = Fixture();
    StagedElf staged;
    CHECK(StageElf(elf.data(), elf.size(), staged) == 0);
    CHECK(staged.entry == 0x400000 && staged.segments.size() == 1);
    unsigned char data[4];
    CHECK(staged.memory->CopyIn(data, staged.entry, 4));
    CHECK(data[0] == 0x90 && data[2] == 0xc3);
    CHECK(!staged.memory->CopyOut(staged.entry, "x", 1));
    CHECK(staged.memory->CopyIn(data, 0x401000, 4));
    for (auto byte : data) CHECK(byte == 0);
    CHECK(StageElf(elf.data(), 60, staged) == -8);
    CHECK(staged.entry == 0x400000); // failure preserves previous image
    Put<std::uint16_t>(elf, 16, 3);
    CHECK(StageElf(elf.data(), elf.size(), staged) == -95);
    elf = Fixture(); Put<std::uint64_t>(elf, 72, (std::numeric_limits<std::uint64_t>::max)());
    CHECK(StageElf(elf.data(), elf.size(), staged) == -8);
    // PT_TLS is a runtime template discovered through mapped program headers.
    elf = Fixture();
    Put<std::uint64_t>(elf, 72, 0); Put<std::uint64_t>(elf, 96, elf.size());
    Put<std::uint64_t>(elf, 24, 0x401000); Put<std::uint16_t>(elf, 56, 2);
    Put<std::uint32_t>(elf, 120, 7); Put<std::uint32_t>(elf, 124, 4);
    Put<std::uint64_t>(elf, 128, 4096); Put<std::uint64_t>(elf, 136, 0x401000);
    Put<std::uint64_t>(elf, 152, 4); Put<std::uint64_t>(elf, 160, 64); Put<std::uint64_t>(elf, 168, 16);
    CHECK(StageElf(elf.data(), elf.size(), staged) == 0 && staged.programHeaders == 0x400040 &&
        staged.programHeaderSize == 56 && staged.programHeaderCount == 2);
    const auto tlsFixture = elf;
    Put<std::uint64_t>(elf, 160, 3); CHECK(StageElf(elf.data(), elf.size(), staged) == -8);
    elf = tlsFixture; Put<std::uint64_t>(elf, 168, 3); CHECK(StageElf(elf.data(), elf.size(), staged) == -8);
    elf = tlsFixture; Put<std::uint64_t>(elf, 160, 1024 * 1024 + 1); CHECK(StageElf(elf.data(), elf.size(), staged) == -8);
    elf = tlsFixture; Put<std::uint64_t>(elf, 136, 0x402000); CHECK(StageElf(elf.data(), elf.size(), staged) == -8);
    elf = tlsFixture; Put<std::uint16_t>(elf, 56, 3); std::memcpy(elf.data()+176, elf.data()+120, 56);
    CHECK(StageElf(elf.data(), elf.size(), staged) == -8);
    elf = Fixture(); Put<std::uint16_t>(elf, 56, 2); Put<std::uint32_t>(elf, 120, 3);
    CHECK(StageElf(elf.data(), elf.size(), staged) == -95);
    elf = Fixture(); Put<std::uint64_t>(elf, 24, 0x402000);
    CHECK(StageElf(elf.data(), elf.size(), staged) == -8);
    std::puts("PASS: console syscall transport, input queue limits, framebuffer pixels/bounds, static ELF data staging and rejection");
}
