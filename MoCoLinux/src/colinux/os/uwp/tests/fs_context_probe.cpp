/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include <cstdint>
#include <cstdio>
extern "C" std::uint64_t MocoNativeReadFsBase();
extern "C" void MocoNativeWriteFsBase(std::uint64_t);
static CONTEXT captured;
static volatile LONG phase=0;
static void CALLBACK Noop(ULONG_PTR) {}
int main()
{
    if (!IsProcessorFeaturePresent(PF_RDWRFSGSBASE_AVAILABLE)) return 2;
    const auto original=MocoNativeReadFsBase();
    std::uint64_t storage=0x12345678;
    const auto sentinel=reinterpret_cast<std::uint64_t>(&storage);
    unsigned lost=0;
    std::uint64_t firstLost=UINT64_MAX;
    for (unsigned i=0;i<1000;++i) {
        MocoNativeWriteFsBase(sentinel); Sleep(i%32 ? 0 : 1);
        const auto observed=MocoNativeReadFsBase();
        if (observed!=sentinel) { ++lost; if (firstLost==UINT64_MAX) firstLost=observed; }
        MocoNativeWriteFsBase(original);
    }
    std::printf("FS sleep/context-switch losses=%u first=%llx\n",lost,static_cast<unsigned long long>(firstLost));
    const DWORD modes[]={CONTEXT_FULL,CONTEXT_ALL};
    for (const auto flags : modes) {
        phase=0;
        RtlCaptureContext(&captured);
        if (!phase) {
            phase=1; captured.ContextFlags=flags;
            MocoNativeWriteFsBase(sentinel);
            RtlRestoreContext(&captured,nullptr);
            return 3;
        }
        const auto actual=MocoNativeReadFsBase(); MocoNativeWriteFsBase(original);
        std::printf("FS RtlRestoreContext flags=%lx selector=%x expected=%llx actual=%llx\n",
            static_cast<unsigned long>(flags),captured.SegFs,static_cast<unsigned long long>(sentinel),static_cast<unsigned long long>(actual));
    }
    if (!QueueUserAPC(&Noop,GetCurrentThread(),0)) return 4;
    MocoNativeWriteFsBase(sentinel);
    const auto waited=SleepEx(0,TRUE);
    const auto actual=MocoNativeReadFsBase();
    MocoNativeWriteFsBase(original);
    std::printf("FS APC wait=%lu expected=%llx actual=%llx\n",static_cast<unsigned long>(waited),
        static_cast<unsigned long long>(sentinel),static_cast<unsigned long long>(actual));
    return 0;
}
