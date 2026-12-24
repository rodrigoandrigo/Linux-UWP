/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include "kernel_boot.h"
#include "elf_exec.h"
#include "acceptance_disk.h"
#include "../user/process_diagnostics.h"
#include <cstdio>
#include <atomic>
#include <thread>
#include <chrono>
#include <functional>
struct DesktopRecoveryResult {
    bool complete=false,passed=false,existingDisk=false,legacy=false,document=false,terminal=false,gpu=false;
    unsigned apps=0,savedBytes=0,draftBytes=0,cursor=0;std::string theme,error;
    std::string Json(const std::string& previous,const std::string& family,bool uwp) const {
        using namespace moco::uwp;auto b=[](bool v){return v?"true":"false";};auto trace=SharedProcessDiagnostics();const auto run=trace?trace->State().current.runId:std::string();
        const bool previousCheckpoint=trace && trace->State().previous.checkpoint;
        return "{\"schema\":\"moco-m95-recovery-v1\",\"milestone\":\"M9.5\",\"source\":"+diagnostics::Json(uwp?"uwp":"script")+",\"deviceFamily\":"+diagnostics::Json(family)+",\"runId\":"+diagnostics::Json(run)+",\"previousRunId\":"+diagnostics::Json(previous)+",\"processId\":"+std::to_string(GetCurrentProcessId())+
            ",\"complete\":"+b(complete)+",\"passed\":"+b(passed)+",\"hardwarePassed\":"+b(passed && uwp && family=="Windows.Xbox")+",\"existingDisk\":"+b(existingDisk)+",\"diskRecreated\":false,\"sameProcessResume\":false,\"previousCheckpointConfirmed\":"+b(previousCheckpoint)+",\"recoveredAfterRestart\":"+b(passed && !previous.empty() && previous!=run)+
            ",\"appsMask\":"+std::to_string(apps)+",\"legacyCheckpoint\":"+b(legacy)+",\"documentLoaded\":"+b(document)+",\"savedDocumentUnchanged\":"+b(document)+",\"savedBytes\":"+std::to_string(savedBytes)+",\"draftBytes\":"+std::to_string(draftBytes)+",\"cursor\":"+std::to_string(cursor)+",\"theme\":"+diagnostics::Json(theme)+",\"terminalReady\":"+b(terminal)+",\"gpuPassed\":"+b(gpu)+",\"error\":"+diagnostics::Json(error)+"}\n";
    }
};
struct DesktopRecoveryOptions {
    moco::uwp::UserDevices* devices=nullptr;bool autoExit=false;
    const moco::uwp::kernel::DataVolume* dataVolume=nullptr;
    std::function<void(const std::string&)> consoleOutput;
    std::function<bool(const DesktopRecoveryResult&)> publish;
    std::function<bool(const std::vector<std::uint32_t>&)> capture;
};
static int DesktopRecovery(int argc,wchar_t** argv,const DesktopRecoveryOptions& options) {
    using namespace moco::uwp;using namespace moco::uwp::kernel;
    DesktopRecoveryResult report;
    auto publish=[&] {if(options.publish && !options.publish(report)) {report.passed=false;report.complete=true;report.error="recovery report write failed";diagnostics::Emit("recovery",report.error);}};
    auto fail=[&](const std::string& error) {report.complete=true;report.passed=false;report.error=error;publish();diagnostics::Emit("recovery",error);TraceProcess("recovery.failed",error);};
    if(argc!=8 || !options.devices) {fail("invalid recovery parameters");return 2;}
    // No seed argument or create path exists in this recovery entry point.
    if(!PrepareAcceptanceDisk(argv[2],L"",true)) {fail("existing recovery disk required; nothing created");return 3;}
    report.existingDisk=true;publish();TraceProcess("recovery.begin","existing M9 disk; no seed or recreation path");
    ExecImage interpreter,busybox;GraphicsBundle graphics;
    auto error=LoadHostExecPackage(argv[3],argv[4],interpreter);
    if(!error)error=LoadHostGraphicsBundle(argv[5],graphics);
    if(!error)error=LoadHostExecPackage(argv[7],(std::wstring(argv[7])+L".moco").c_str(),busybox);
    if(error) {fail("recovery bundle validation failed");return 3;}
    auto& devices=*options.devices;
    const std::string commands=options.autoExit?"session-recover\ncat /home/Documents/note.txt\ncat /home/.local/state/moco/recovery.txt\ncat /home/.config/moco/session.conf\nexit\n":"session-recover\n";
    if(!devices.FeedConsole(commands)) {fail("recovery console unavailable");return 3;}
    if(options.autoExit)devices.CloseConsoleInput();
    std::atomic<bool> done{false};std::string output;
    std::thread driver([&] {
        auto has=[&](const char* marker){return output.find(marker)!=std::string::npos;};
        auto quit=[&]{devices.PushInput({HostInput::Kind::Key,27,0,0,true});};
        try {
            for(unsigned ticks=0;!done;++ticks) {
                if(report.complete && !options.autoExit)output.clear();
                const auto bytes=devices.TakeConsoleOutput();output+=bytes;if(options.consoleOutput && !bytes.empty())options.consoleOutput(bytes);
                if(!report.complete) {
                    const auto at=output.find("recovery: session apps=");
                    if(at!=std::string::npos) {unsigned mask=0;int legacy=0;if(sscanf_s(output.c_str()+at,"recovery: session apps=%u legacy=%d",&mask,&legacy)==2){report.apps=mask;report.legacy=legacy!=0;}}
                    const auto editor=output.find("recovery: editor ready saved=");
                    if(editor!=std::string::npos) {int legacy=0;if(sscanf_s(output.c_str()+editor,"recovery: editor ready saved=%u draft=%u cursor=%u legacy=%d",&report.savedBytes,&report.draftBytes,&report.cursor,&legacy)==4){report.document=true;report.legacy=report.legacy || legacy!=0;}}
                    const auto theme=output.find("sessiond: ready theme=");
                    if(theme!=std::string::npos) {char value[8]{};if(sscanf_s(output.c_str()+theme,"sessiond: ready theme=%7s",value,unsigned(sizeof value))==1)report.theme=value;}
                    report.terminal=has("terminal: BusyBox PTY started") && has("client-terminal: frame callback OK");
                    bool ready=at!=std::string::npos && has("session: services ready generation=1") && !report.theme.empty();
                    for(unsigned i=0;i<3;++i) if(report.apps&(1u<<i)) {const char* names[]={"files","editor","terminal"};if(!has((std::string("client-")+names[i]+": frame callback OK").c_str()))ready=false;}
                    if((report.apps&2) && (!report.document || !has("client-editor: frame revision=1")))ready=false;
                    if((report.apps&4) && !report.terminal)ready=false;
                    if(has("recovery: editor allocation failed") || has("recovery: editor metadata invalid") || has("recovery: draft invalid") || has("recovery: saved document changed") || has("recovery: saved document verification failed") || has("recovery: invalid session manifest") || has("recovery: session manifest read failed")) {fail("checkpoint metadata or data invalid; saved files preserved");if(options.autoExit)quit();}
                    else if(ready) {
                        std::uint64_t generation=0;std::vector<std::uint32_t> pixels;
                        if(devices.Snapshot(generation,pixels) && generation && pixels.size()==1280*720) {
                            FILE* file=nullptr;bool stored=!_wfopen_s(&file,argv[6],L"wb") && file;
                            if(stored){stored=std::fwrite(pixels.data(),4,pixels.size(),file)==pixels.size();std::fclose(file);}
                            report.gpu=stored && options.capture && options.capture(pixels);
                            if(!report.gpu)fail("recovered GPU frame validation failed");
                            else {report.complete=report.passed=true;publish();TraceProcess(report.passed?"recovery.ready":"recovery.failed","new guest processes; saved files preserved");diagnostics::Emit("recovery",report.passed?"M9.5 recovered desktop ready; existing disk preserved":"M9.5 recovery evidence failed");}
                            if(options.autoExit)quit();
                        }
                    }else if(ticks>=9000){fail("recovery readiness timeout");if(options.autoExit)quit();}
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
        }catch(...) {fail("recovery driver exception");if(options.autoExit)quit();}
    });
    struct Join {std::atomic<bool>& done;std::thread& thread;~Join(){done=true;if(thread.joinable())thread.join();}} join{done,driver};
    const auto result=RunLinuxSession(devices,argv[2],nullptr,nullptr,&busybox,&interpreter,&graphics,options.dataVolume);
    done=true;driver.join();output+=devices.TakeConsoleOutput();
#ifdef MOCO_LKL_CONSOLE_PROBE
    std::fwrite(output.data(),1,output.size(),stdout);
    std::printf("M95 status=%lld; exit=%u; mount=%lld; sync=%lld; flush=%lld; recovered=%u\n",static_cast<long long>(result.status),result.terminalExit,static_cast<long long>(result.mount),static_cast<long long>(result.diskSync),static_cast<long long>(result.diskFlush),unsigned(report.passed));
#endif
    if(!report.complete)fail("session ended before recovery was verified");
    return result.status || result.terminalExit || result.mount || result.diskSync || result.diskFlush || !report.passed?1:0;
}
