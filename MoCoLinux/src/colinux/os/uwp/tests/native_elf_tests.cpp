/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "../user/native_elf.h"
#include "../user/native_mappings.h"
#include "../user/native_fs_probe.h"
#include "fixtures/native_smoke_image.h"
#include <cstdio>
#include <cstdlib>
#include <vector>
#include <cstring>
#include <windows.h>
extern "C" std::uint64_t MocoNativeReadFsBase();
extern "C" void MocoNativeWriteFsBase(std::uint64_t);

void TestNativeElf()
{
    using namespace moco::uwp;
    {
        NativeMappings memory;
        const auto base = memory.MapAnonymous(0, 12288, 3);
        if (base < 0) std::abort();
        const auto address = static_cast<std::uint64_t>(base);
        std::uint64_t value = 123, readback = 99;
        if (!memory.CopyIn(&readback, address + 4096, sizeof(readback)) || readback != 0 ||
            !memory.CopyOut(address + 4096, &value, sizeof(value)) ||
            memory.Protect(address + 4096, 1, 1) ||
            memory.CopyOut(address + 4096, &value, sizeof(value)) ||
            !memory.CopyIn(&readback, address + 4096, sizeof(readback)) || readback != value ||
            memory.Unmap(address + 4096, 4096) ||
            memory.CopyIn(&readback, address + 4096, sizeof(readback)) ||
            memory.Protect(address, 12288, 3) != -12 ||
            !memory.CopyOut(address, &value, sizeof(value)) ||
            !memory.CopyOut(address + 8192, &value, sizeof(value)) ||
            memory.Unmap(address, 12288) || memory.CopyIn(&readback, address, sizeof(readback)) ||
            memory.MapAnonymous(0, 4096, 7) != -95 ||
            memory.MapAnonymous(0, 4096, 4) != -95 ||
            memory.Unmap(UINT64_MAX - 4095, 8192) != -22)
            std::abort();
        std::puts("PASS: native anonymous mappings, zero fill, read-only copies, partial unmap holes and W+X rejection");
    }
    UserDevices devices;
    NativeElfArguments invalidArguments;
    invalidArguments.argv.assign(33, "x");
    if (RunTrustedStaticElf(fixture::Image, sizeof(fixture::Image), fixture::Sites, 3, devices, nullptr, &invalidArguments).status != -7)
        std::abort();
    invalidArguments.argv = {std::string("x\0y", 3)};
    if (RunTrustedStaticElf(fixture::Image, sizeof(fixture::Image), fixture::Sites, 3, devices, nullptr, &invalidArguments).status != -7)
        std::abort();
    invalidArguments.argv = {std::string(4096, 'x')};
    if (RunTrustedStaticElf(fixture::Image, sizeof(fixture::Image), fixture::Sites, 3, devices, nullptr, &invalidArguments).status != -7)
        std::abort();
    const auto result = RunTrustedStaticElf(fixture::Image, sizeof(fixture::Image),
        fixture::Sites, sizeof(fixture::Sites) / sizeof(fixture::Sites[0]), devices);
    const auto output = devices.TakeConsoleOutput();
    std::printf("Native ELF: status=%lld hostError=%u fault=0x%x exit=%u syscalls=%llu\n%s",
        static_cast<long long>(result.status), result.hostError, result.faultCode, result.exitCode,
        static_cast<unsigned long long>(result.syscallCount), output.c_str());
    if (result.status || result.exitCode != 37 || result.syscallCount != 3 ||
        output != "Linux ELF x86-64: native write/exit OK\n") std::exit(1);
    std::puts("PASS: static Linux ELF native CPU entry, initial argc/alignment, clock_gettime on guest stack, write and exit (not a Linux kernel boot)");
    const std::uint64_t invalidSites[] = {fixture::Sites[0] + 1, fixture::Sites[1], fixture::Sites[2]};
    if (RunTrustedStaticElf(fixture::Image, sizeof(fixture::Image), invalidSites, 3, devices).status != -8)
        std::exit(1);
    // An undeclared UD2 is a guest fault and must return without killing the host.
    std::vector<unsigned char> faulty(fixture::Image, fixture::Image + sizeof(fixture::Image));
    // ELF64 e_entry and PT_LOAD offsets: locate the entry's file bytes.
    std::uint64_t entry, phoff;
    std::uint16_t phnum;
    std::memcpy(&entry, faulty.data() + 24, 8);
    std::memcpy(&phoff, faulty.data() + 32, 8);
    std::memcpy(&phnum, faulty.data() + 56, 2);
    for (unsigned i = 0; i < phnum; ++i) {
        const auto ph = faulty.data() + phoff + i * 56;
        std::uint32_t type;
        std::uint64_t offset, address, filesz;
        std::memcpy(&type, ph, 4); std::memcpy(&offset, ph + 8, 8);
        std::memcpy(&address, ph + 16, 8); std::memcpy(&filesz, ph + 32, 8);
        if (type == 1 && entry >= address && entry - address + 2 <= filesz) {
            faulty[static_cast<std::size_t>(offset + entry - address)] = 0x0f;
            faulty[static_cast<std::size_t>(offset + entry - address + 1)] = 0x0b;
        }
    }
    const auto fault = RunTrustedStaticElf(faulty.data(), faulty.size(), fixture::Sites, 3, devices);
    if (fault.status != -8 || fault.faultCode != 0xc000001d) std::exit(1);
    const auto repeat = RunTrustedStaticElf(fixture::Image, sizeof(fixture::Image), fixture::Sites, 3, devices);
    if (repeat.status || repeat.exitCode != 37) std::exit(1);
    std::puts("PASS: syscall site validation, guest fault return, function-table cleanup and repeat execution");
    if (NativeFsAvailable()) {
        const auto original = MocoNativeReadFsBase();
        std::uint64_t sentinelData = 0x1234;
        const auto sentinel = reinterpret_cast<std::uint64_t>(&sentinelData);
        MocoNativeWriteFsBase(sentinel);
        const auto success = RunTrustedStaticElf(fixture::Image, sizeof(fixture::Image), fixture::Sites, 3, devices);
        const auto afterSuccess = MocoNativeReadFsBase();
        const auto failure = RunTrustedStaticElf(faulty.data(), faulty.size(), fixture::Sites, 3, devices);
        const auto afterFault = MocoNativeReadFsBase();
        MocoNativeWriteFsBase(original);
        if (success.status || failure.status != -8 || afterSuccess != sentinel || afterFault != sentinel) std::abort();
        std::puts("PASS: nonzero host FS base restored after native guest exit and fault");
    }
}


