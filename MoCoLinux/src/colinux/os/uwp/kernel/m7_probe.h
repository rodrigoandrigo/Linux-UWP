/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include "kernel_boot.h"
#include "../user/native_fs_probe.h"
#include "../user/user_devices.h"
#include "../user/diagnostic_log.h"
#include "m7_state.h"
#include <functional>
#include <atomic>
#include <chrono>
namespace moco { namespace uwp { namespace kernel {
struct M7Result {
    FsProbeResult fs;M7Stages stages;KernelBootResult kernel;
    bool complete=false,passed=false,assetsLoaded=false,kernelExecuted=false,softwareTls=false;
    std::string error;
    std::string Json(const std::string& nonce,const std::string& family) const {
        const auto b=[](bool v) {return v?"true":"false";};
        const auto logs=diagnostics::Snapshot();
        return "{\"schema\":\"moco-m7-probe-v1\",\"nonce\":"+diagnostics::Json(nonce)+",\"deviceFamily\":"+diagnostics::Json(family)+
            ","+FsProbeMetadataJson(fs)+",\"complete\":"+b(complete)+",\"passed\":"+b(passed)+",\"hardwarePassed\":"+b(passed && family=="Windows.Xbox")+
            ",\"runtimeVersion\":\"M8\",\"tlsBackend\":"+diagnostics::Json(softwareTls?"software":"native")+",\"softwareTlsInstructions\":"+std::to_string(kernel.softwareTlsInstructions)+",\"osReportedFs\":"+b(fs.osReported)+",\"cpuSupportedFs\":"+b(fs.cpuSupported)+",\"fsAttempted\":"+b(fs.attempted)+
            ",\"fsEffective\":"+b(fs.available)+",\"fsRestored\":"+b(fs.restored)+",\"fsException\":"+std::to_string(fs.exception)+
            ",\"fsBefore\":"+std::to_string(fs.data.before)+",\"fsAfter\":"+std::to_string(fs.data.after)+
            ",\"gsUnchanged\":"+b(fs.attempted && fs.gsBefore==fs.gsAfter)+
            ",\"assetsLoaded\":"+b(assetsLoaded)+",\"kernelExecuted\":"+b(kernelExecuted)+",\"stages\":"+stages.Json()+
            ",\"kernelStatus\":"+std::to_string(kernel.status)+",\"terminalStatus\":"+std::to_string(kernel.terminalStatus)+
            ",\"exit\":"+std::to_string(kernel.terminalExit)+",\"signal\":"+std::to_string(kernel.terminalSignal)+
            ",\"halt\":"+std::to_string(kernel.halt)+",\"fsRepairs\":"+std::to_string(kernel.terminalTlsRecoveries)+
            ",\"mount\":"+std::to_string(kernel.mount)+",\"unmount\":"+std::to_string(kernel.unmount)+
            ",\"sync\":"+std::to_string(kernel.diskSync)+",\"flush\":"+std::to_string(kernel.diskFlush)+
            ",\"logRecords\":"+std::to_string(logs.records)+",\"logCallbacks\":"+std::to_string(logs.callbacks)+",\"logErrors\":"+std::to_string(logs.errors)+
            ",\"logFile\":\"linux-runtime.jsonl\",\"error\":"+diagnostics::Json(error)+"}\n";
    }
};
// The same one-boot ladder is used by the CLI and Xbox. Caller provides a fresh scratch disk.
inline M7Result RunM7Probe(UserDevices& devices,const std::wstring& disk,const std::wstring& assets,
    const std::wstring& interpreter,const std::function<void(const M7Result&)>& checkpoint={}) {
    M7Result result;
    auto save=[&] {if(checkpoint) checkpoint(result);};
    save(); // Invalidate a previous report before executing any FS instruction.
    result.fs=ProbeNativeFs();result.softwareTls=!RuntimeUsesNativeFs();save();
    diagnostics::Emit("cpuid","{"+FsProbeMetadataJson(result.fs)+"}");
    diagnostics::Emit("m7","effective FS="+std::to_string(result.fs.available)+"; OS reported="+std::to_string(result.fs.osReported));
    diagnostics::Emit("m7",std::string("TLS backend=")+(result.softwareTls?"software":"native"));
    ExecImage loader;GraphicsBundle bundle;
    auto load=LoadHostExecPackage(interpreter.c_str(),(interpreter+L".moco").c_str(),loader);
    const wchar_t* files[]={L"m7-static.elf",L"program.elf",L"libneeded.so",L"liblate.so",L"liblate.so",L"liblate.so",L"libbroken.so"};
    const char* destinations[]={"/bin/m7-static","/bin/m7-dynamic","/bin/libneeded.so","/bin/liblate.so","/bin/liblate-original.so","/bin/librejected.so","/bin/libbroken.so"};
    for(unsigned i=0;!load && i<7;++i) {
        ExecImage image;const auto path=assets+L"\\"+files[i];
        load=LoadHostExecPackage(path.c_str(),(path+L".moco").c_str(),image);
        if(!load) bundle.emplace_back(destinations[i],std::move(image));
    }
    if(load) {result.error="profiled assets rejected: "+std::to_string(load);result.complete=true;save();return result;}
    result.assetsLoaded=true;save();
    devices.FeedConsole("exec /bin/m7-static\n");devices.CloseConsoleInput();
    std::atomic<bool> done{false};std::string output,pending;result.kernelExecuted=true;
    std::thread monitor([&] {
        do {
            const bool last=done.load();
            const auto bytes=devices.TakeConsoleOutput();output+=bytes;pending+=bytes;
            for(auto end=pending.find('\n');end!=std::string::npos;end=pending.find('\n')) {
                auto line=pending.substr(0,end);pending.erase(0,end+1);if(!line.empty() && line.back()=='\r') line.pop_back();
                if(line.compare(0,3,"M7 ")==0) {result.stages.Line(line);diagnostics::Emit("m7",line);save();}
            }
            if(last) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        } while(true);
    });
    KernelBootResult boot;
    try {boot=RunLinuxSession(devices,disk.c_str(),nullptr,nullptr,nullptr,&loader,&bundle);}
    catch(...) {done=true;monitor.join();result.stages.Finish();result.error="kernel exception";result.complete=true;save();return result;}
    done=true;monitor.join();result.kernel=boot;result.stages.Finish();
    result.passed=result.stages.Passed() && !boot.status && !boot.terminalStatus && !boot.terminalExit && !boot.terminalSignal &&
        !boot.halt && !boot.mount && !boot.unmount && !boot.diskSync && !boot.diskFlush && (result.softwareTls?boot.softwareTlsInstructions>=16:boot.terminalTlsRecoveries>=16) &&
        output.find("plugin destructor at process exit OK")!=std::string::npos && output.find("needed destructor OK")!=std::string::npos;
    if(!result.passed) result.error="M7 ladder failed; consult per-stage status and correlated runtime log";
    result.complete=true;save();diagnostics::Emit("m7",result.passed?"M7 PASS":"M7 FAIL");return result;
}
} } }
