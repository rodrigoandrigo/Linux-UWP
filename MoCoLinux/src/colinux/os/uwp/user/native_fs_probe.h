/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include <windows.h>
#include <intrin.h>
#include <cstdint>
#include <cstddef>
#include <thread>
#include <array>
#include <string>
namespace moco { namespace uwp {
struct FsProbeData {
    std::uint64_t before=0,observed=0,value=0,after=0,canary=0x4653544c53505242ULL,stage=0;
};
static_assert(offsetof(FsProbeData,canary)==32 && offsetof(FsProbeData,stage)==40,"FS probe ABI");
struct FsProbeResult {
    bool osReported=false,cpuSupported=false,attempted=false,available=false,restored=false;
    DWORD exception=0;std::uint64_t gsBefore=0,gsAfter=0;FsProbeData data;
    std::array<std::uint32_t,4> leaf0{},leaf1{},leaf7{};
};
inline std::string FsProbeMetadataJson(const FsProbeResult& result) {
    const auto registers=[](const std::array<std::uint32_t,4>& values) {
        return "["+std::to_string(values[0])+","+std::to_string(values[1])+","+std::to_string(values[2])+","+std::to_string(values[3])+"]";
    };
    return "\"probeVersion\":\"M7.1\",\"cpuid\":{\"registerOrder\":\"EAX,EBX,ECX,EDX\",\"leaf0\":"+registers(result.leaf0)+
        ",\"leaf1\":"+registers(result.leaf1)+",\"leaf7Subleaf0\":"+registers(result.leaf7)+
        ",\"leaf1Available\":"+(result.leaf0[0]>=1?"true":"false")+",\"leaf7Available\":"+(result.leaf0[0]>=7?"true":"false")+"}";
}
extern "C" void MocoNativeProbeFs(FsProbeData*,unsigned);
extern "C" void MocoNativeProbeFsEnd();
extern "C" std::uint64_t MocoNativeReadFsBase();
extern "C" void MocoNativeWriteFsBase(std::uint64_t);
inline int FsProbeFilter(EXCEPTION_POINTERS* info) {
    const auto ip=reinterpret_cast<std::uintptr_t>(info->ExceptionRecord->ExceptionAddress);
    const auto code=info->ExceptionRecord->ExceptionCode;
    return ip>=reinterpret_cast<std::uintptr_t>(&MocoNativeProbeFs) && ip<reinterpret_cast<std::uintptr_t>(&MocoNativeProbeFsEnd) &&
        (code==EXCEPTION_ILLEGAL_INSTRUCTION || code==EXCEPTION_PRIV_INSTRUCTION || code==EXCEPTION_ACCESS_VIOLATION)?EXCEPTION_EXECUTE_HANDLER:EXCEPTION_CONTINUE_SEARCH;
}
// No C++ objects, callbacks, allocation or host calls while FS is changed.
inline void FsProbeLeaf(FsProbeResult* result,unsigned fault) {
    __try {__try {MocoNativeProbeFs(&result->data,fault);}
        __finally {
            if(result->data.stage) {
                __try {
                    if(MocoNativeReadFsBase()!=result->data.before) MocoNativeWriteFsBase(result->data.before);
                    result->data.after=MocoNativeReadFsBase();result->restored=result->data.after==result->data.before;
                }__except(EXCEPTION_EXECUTE_HANDLER) {result->exception=GetExceptionCode();}
            }
        }
    }__except(FsProbeFilter(GetExceptionInformation())) {result->exception=GetExceptionCode();}
    if(result->data.stage>=2 && !result->restored) RaiseFailFastException(nullptr,nullptr,0);
}
// Metadata never authorizes or skips instructions. Only the guarded result does.
inline void ProbeFsInstructions(FsProbeResult& result,unsigned injectedFault=0) {
    result.attempted=true;result.gsBefore=__readgsqword(0x30);FsProbeLeaf(&result,injectedFault);result.gsAfter=__readgsqword(0x30);
    result.available=!result.exception && result.restored && result.gsBefore==result.gsAfter && result.data.stage==3 && result.data.value==result.data.canary && result.data.observed==reinterpret_cast<std::uint64_t>(&result.data.canary);
}
inline FsProbeResult ProbeFsOnCurrentThread(unsigned injectedFault=0) {
    FsProbeResult result;result.osReported=IsProcessorFeaturePresent(PF_RDWRFSGSBASE_AVAILABLE)!=FALSE;
    int cpu[4]{};__cpuid(cpu,0);for(unsigned i=0;i<4;++i) result.leaf0[i]=static_cast<std::uint32_t>(cpu[i]);
    if(result.leaf0[0]>=1) {__cpuidex(cpu,1,0);for(unsigned i=0;i<4;++i) result.leaf1[i]=static_cast<std::uint32_t>(cpu[i]);}
    if(result.leaf0[0]>=7) {__cpuidex(cpu,7,0);for(unsigned i=0;i<4;++i) result.leaf7[i]=static_cast<std::uint32_t>(cpu[i]);result.cpuSupported=(result.leaf7[1]&1)!=0;}
    ProbeFsInstructions(result,injectedFault);
    return result;
}
inline FsProbeResult ProbeNativeFs(unsigned injectedFault=0) {
    FsProbeResult result;std::thread worker([&] {result=ProbeFsOnCurrentThread(injectedFault);});worker.join();return result;
}
inline bool NativeFsAvailable() {
    // C++/CX forbids dynamic initialization of thread-local objects.
    static thread_local int state=0;if(!state) state=ProbeFsOnCurrentThread().available?1:-1;return state>0;
}
inline bool RuntimeUsesNativeFs() {
    wchar_t mode[2]{};GetEnvironmentVariableW(L"MOCO_FORCE_SOFTWARE_TLS",mode,2);
    return mode[0]!=L'1' && NativeFsAvailable();
}
inline const char* RuntimeTlsBackend() {return RuntimeUsesNativeFs()?"native":"software";}
} }
