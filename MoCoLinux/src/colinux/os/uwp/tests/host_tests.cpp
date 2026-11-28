// SPDX-License-Identifier: GPL-2.0-only
#include "../user/native_host.h"
#include <windows.h>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <limits>

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

void TestNativeElf();
void TestNativeRegion();
void TestMmuSyscalls();
void TestPresenter();
void TestDevicesElf();

int wmain()
{
    using namespace moco::uwp;
    GuestMemory ram;
    CHECK(!ram.Allocate(0));
    CHECK(!ram.Allocate(4095));
    CHECK(ram.Allocate(8192));
    auto bytes = static_cast<unsigned char*>(ram.Range(0, 8192));
    CHECK(bytes);
    for (unsigned i = 0; i != 8192; ++i) CHECK(bytes[i] == 0);
    bytes[8191] = 42;
    CHECK(!ram.Range(8192, 1));
    CHECK(!ram.Range((std::numeric_limits<std::uint64_t>::max)(), 2));
    CHECK(!ram.Range(1, (std::numeric_limits<std::size_t>::max)()));
    CHECK(!ram.Allocate(1));
    CHECK(*static_cast<unsigned char*>(ram.Range(8191, 1)) == 42);
    ram.Reset();
    CHECK(!ram.Range(0, 0));

    wchar_t folder[MAX_PATH], path[MAX_PATH];
    CHECK(GetTempPathW(MAX_PATH, folder));
    CHECK(GetTempFileNameW(folder, L"moc", 0, path));
    HANDLE file = CreateFileW(path, GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    CHECK(file != INVALID_HANDLE_VALUE);
    std::array<unsigned char, 1024> zero = {};
    DWORD written;
    CHECK(WriteFile(file, zero.data(), DWORD(zero.size()), &written, nullptr));
    CHECK(written == zero.size());
    CloseHandle(file);

    BlockImage disk;
    CHECK(disk.Open(path, true));
    CHECK(disk.Size() == 1024);
    std::array<unsigned char, 512> sector, back;
    sector.fill(0xa7);
    CHECK(disk.Write(512, sector.data(), sector.size()));
    CHECK(disk.Flush());
    CHECK(disk.Read(512, back.data(), back.size()));
    CHECK(back == sector);
    CHECK(!disk.Read(1024, back.data(), back.size()));
    CHECK(!disk.Read(1, back.data(), back.size()));
    CHECK(!disk.Read(0, nullptr, back.size()));
    CHECK(!disk.Read((std::numeric_limits<std::uint64_t>::max)() - 511, back.data(), back.size()));
    CHECK(!disk.Open(L"", false));
    CHECK(disk.Size() == 1024);
    disk.Close();
    CHECK(disk.Open(path, false));
    CHECK(disk.Read(512, back.data(), back.size()));
    CHECK(back == sector);
    CHECK(!disk.Write(0, sector.data(), sector.size()));
    disk.Close();
    CHECK(!disk.Read(0, back.data(), back.size()));
    CHECK(DeleteFileW(path));
    auto start = Monotonic100ns();
    Sleep(2);
    CHECK(Monotonic100ns() > start);
    TestNativeElf();
    TestNativeRegion();
    TestMmuSyscalls();
    TestDevicesElf();
    TestPresenter();
    std::puts("PASS: memory bounds, zero fill, allocation preservation, block persistence, read-only, alignment, overflow, monotonic clock");
}



