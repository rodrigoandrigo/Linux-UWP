// SPDX-License-Identifier: GPL-2.0-only
#include "../user/native_host.h"
#include "../user/native_fs_probe.h"
#include "../kernel/m7_state.h"
#include "../kernel/acceptance_disk.h"
#include <windows.h>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

void TestNativeElf();
void TestNativeRegion();
void TestMmuSyscalls();
void TestPresenter();
void TestDevicesElf();
void TestSoftwareFs();
void TestLifecycle();

int wmain()
{
    using namespace moco::uwp;
    TestLifecycle();
    {
        wchar_t folder[MAX_PATH]{},seed[MAX_PATH]{},disk[MAX_PATH]{};
        CHECK(GetTempPathW(MAX_PATH,folder) && GetTempFileNameW(folder,L"sed",0,seed) && GetTempFileNameW(folder,L"acc",0,disk));
        const unsigned char original[]={1,2,3,4},retained[]={9,8,7,6};DWORD n=0;
        HANDLE file=CreateFileW(seed,GENERIC_WRITE,0,nullptr,OPEN_EXISTING,0,nullptr);CHECK(file!=INVALID_HANDLE_VALUE);
        CHECK(WriteFile(file,original,sizeof(original),&n,nullptr) && n==sizeof(original));CloseHandle(file);
        CHECK(PrepareAcceptanceDisk(disk,seed,false));
        file=CreateFileW(disk,GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_EXISTING,0,nullptr);CHECK(file!=INVALID_HANDLE_VALUE);
        unsigned char bytes[4]{};CHECK(ReadFile(file,bytes,4,&n,nullptr) && n==4 && !std::memcmp(bytes,original,4));
        LARGE_INTEGER zero{};CHECK(SetFilePointerEx(file,zero,nullptr,FILE_BEGIN));CHECK(WriteFile(file,retained,4,&n,nullptr) && n==4 && FlushFileBuffers(file));CloseHandle(file);
        CHECK(DeleteFileW(seed));
        // Deny write/delete sharing: persistence must succeed without either.
        file=CreateFileW(disk,GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);CHECK(file!=INVALID_HANDLE_VALUE);
        BY_HANDLE_FILE_INFORMATION before{},after{};CHECK(GetFileInformationByHandle(file,&before));
        CHECK(PrepareAcceptanceDisk(disk,seed,true));
        CHECK(GetFileInformationByHandle(file,&after) && before.nFileIndexHigh==after.nFileIndexHigh && before.nFileIndexLow==after.nFileIndexLow);
        CHECK(ReadFile(file,bytes,4,&n,nullptr) && n==4 && !std::memcmp(bytes,retained,4));CloseHandle(file);
        CHECK(DeleteFileW(disk));
        file=CreateFileW(seed,GENERIC_WRITE,0,nullptr,CREATE_NEW,0,nullptr);CHECK(file!=INVALID_HANDLE_VALUE);
        CHECK(WriteFile(file,original,4,&n,nullptr) && n==4);CloseHandle(file);
        CHECK(!PrepareAcceptanceDisk(disk,seed,true) && !AcceptanceDiskExists(disk));CHECK(DeleteFileW(seed));
        std::puts("PASS: M6 persistence retains existing image bytes and identity, needs no seed/write/delete access and never recreates missing disk");
    }
    TestSoftwareFs();
    kernel::M7Stages skipped;CHECK(!skipped.Passed());skipped.Finish();CHECK(skipped.states[0]=="not-run");
    kernel::M7Stages failed;failed.Line("M7 static_tls begin");failed.Finish();CHECK(failed.states[0]=="fail" && !failed.Passed());
    kernel::M7Stages unordered;unordered.Line("M7 pthreads begin");CHECK(unordered.invalid && !unordered.Passed());
    kernel::M7Stages invalid;invalid.Line("M7 static_tls pass");CHECK(invalid.invalid && !invalid.Passed());
    kernel::M7Stages completed;
    for(const auto name:completed.names) {completed.Line(std::string("M7 ")+name+" begin");completed.Line(std::string("M7 ")+name+" pass");}
    CHECK(completed.Passed());completed.Line("M7 static_tls pass");CHECK(!completed.Passed());
    std::puts("PASS: M7 stage accounting rejects skipped, incomplete and unstarted PASS");
    const auto fs=ProbeNativeFs();
    CHECK(!fs.available || (fs.restored && fs.gsBefore==fs.gsAfter && fs.data.before==fs.data.after && fs.data.value==fs.data.canary));
    const auto beforeFault=ProbeNativeFs(1);
    CHECK(fs.attempted && beforeFault.attempted && !beforeFault.available && beforeFault.exception==EXCEPTION_ILLEGAL_INSTRUCTION);
    CHECK(fs.cpuSupported==((fs.leaf7[1]&1)!=0));
    FsProbeResult negativeMetadata,negativeFault;
    std::thread negativeWorker([&] {ProbeFsInstructions(negativeMetadata);ProbeFsInstructions(negativeFault,1);});negativeWorker.join();
    CHECK(negativeMetadata.attempted && !negativeMetadata.osReported && !negativeMetadata.cpuSupported && negativeMetadata.available==fs.available);
    CHECK(negativeFault.attempted && !negativeFault.available && negativeFault.exception==EXCEPTION_ILLEGAL_INSTRUCTION);
    std::puts("PASS: M7.1 negative OS/CPUID metadata executes protected FS probe; illegal instruction stays unavailable");
    if(fs.available) {
        for(unsigned i=0;i<16;++i) {
            const auto fault=ProbeNativeFs(2);
            CHECK(!fault.available && fault.restored && fault.gsBefore==fault.gsAfter && fault.exception==EXCEPTION_ILLEGAL_INSTRUCTION && fault.data.before==fault.data.after);
            CHECK(ProbeNativeFs().available);
        }
    }
    std::printf("PASS: M7 guarded FS probe; os=%u effective=%u; before/after-write exception recovery\n",unsigned(fs.osReported),unsigned(fs.available));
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



