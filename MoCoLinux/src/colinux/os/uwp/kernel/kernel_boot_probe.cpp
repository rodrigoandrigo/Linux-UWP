/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "kernel_boot.h"
#include "elf_exec.h"
#include "../user/user_devices.h"
#include <cstdio>
#include <array>
#include <thread>
#include <atomic>
#include <chrono>
#include <cstring>
#include "desktop_probe.h"
#include "desktop_recovery.h"
#include "m7_probe.h"
#include "acceptance_capture.h"
#include "acceptance_disk.h"
#include "../user/diagnostic_files.h"
#include "../user/dashboard_collection.h"
int wmain(int argc, wchar_t** argv)
{
    wchar_t diagnosticPath[32768]{};
    const auto diagnosticLength=GetEnvironmentVariableW(L"MOCO_DIAGNOSTIC_LOG",diagnosticPath,32768);
    if(diagnosticLength && diagnosticLength<32768) {
        if(!moco::uwp::diagnostics::Open(diagnosticPath)) return 4;
        moco::uwp::diagnostics::SetCallback([](const std::string&) {});
        moco::uwp::diagnostics::Correlate("host-component-validation");
    }
    if(argc>1 && std::wstring(argv[1])==L"m7") {
        if(argc!=6) return 2;
        moco::uwp::UserDevices devices;
        auto checkpoint=[&](const moco::uwp::kernel::M7Result& result) {
            FILE* file=nullptr;if(_wfopen_s(&file,argv[5],L"wb") || !file) return;
            const auto json=result.Json("host-component-validation","Windows.Desktop");std::fwrite(json.data(),1,json.size(),file);std::fclose(file);
        };
        const auto result=moco::uwp::kernel::RunM7Probe(devices,argv[2],argv[3],argv[4],checkpoint);
        std::printf("%s",result.Json("host-component-validation","Windows.Desktop").c_str());
        moco::uwp::diagnostics::Flush();return result.passed?0:1;
    }
    if(argc==4 && std::wstring(argv[1])==L"continuity-start") {
        using namespace moco::uwp;std::string previous;diagnostics::ReadBounded(argv[2],previous);
        const auto started=GetTickCount64();
        ProcessDiagnostics trace(GetCurrentProcessId(),"host-"+std::to_string(GetCurrentProcessId())+"-"+std::to_string(started),started,previous,[&](const std::string& state,const std::string& json) {
            return diagnostics::WriteAtomic(argv[2],state) && diagnostics::WriteAtomic(argv[3],json);
        });
        const auto state=trace.State();std::printf("CONTINUITY outcome=%s; pid=%u; runId=%s\n",state.previousOutcome.c_str(),state.current.pid,state.current.runId.c_str());
        return state.storageHealthy?0:1;
    }
    if(argc>1 && std::wstring(argv[1])==L"desktop-recover") {
        if(argc!=8 && argc!=9)return 2;
        using namespace moco::uwp;std::string previous;
        if(argc==9 && !diagnostics::ReadBounded(argv[8],previous))return 3;
        const auto started=GetTickCount64();const auto base=std::wstring(argv[6]);
        SharedProcessDiagnostics()=std::make_shared<ProcessDiagnostics>(GetCurrentProcessId(),"host-"+std::to_string(GetCurrentProcessId())+"-"+std::to_string(started),started,previous,[&](const std::string& state,const std::string& json) {
            return diagnostics::WriteAtomic(base+L".continuity.state",state) && diagnostics::WriteAtomic(base+L".continuity.json",json);
        });
        const auto prior=SharedProcessDiagnostics()->State().previous.runId;
        UserDevices devices;DesktopRecoveryOptions options;options.devices=&devices;options.autoExit=true;
        options.publish=[&](const DesktopRecoveryResult& result){return diagnostics::WriteAtomic(base+L".recovery.json",result.Json(prior,"Windows.Desktop",false));};
        options.capture=[&](const std::vector<std::uint32_t>& pixels){return CaptureAcceptanceFrame(pixels,(base+L".gpu.bmp").c_str());};
        const int status=DesktopRecovery(8,argv,options);diagnostics::Flush();return status;
    }
    if(argc>1 && (std::wstring(argv[1])==L"desktop" || std::wstring(argv[1])==L"desktop-verify" || std::wstring(argv[1])==L"desktop-lifecycle" || std::wstring(argv[1])==L"desktop-controlled" || std::wstring(argv[1])==L"desktop-dashboard" || std::wstring(argv[1])==L"desktop-functional" || std::wstring(argv[1])==L"desktop-cancel" || std::wstring(argv[1])==L"desktop-recovery-seed")) {
        const bool recoverySeed=std::wstring(argv[1])==L"desktop-recovery-seed";
        const bool lifecycle=std::wstring(argv[1])==L"desktop-lifecycle";
        const bool cancelTest=std::wstring(argv[1])==L"desktop-cancel";
        const bool functional=recoverySeed || std::wstring(argv[1])==L"desktop-functional" || cancelTest;
        const bool dashboard=std::wstring(argv[1])==L"desktop-dashboard" || functional;
        const bool controlled=std::wstring(argv[1])==L"desktop-controlled" || dashboard;
        if(argc==9) {
            const bool persistence=std::wstring(argv[1])==L"desktop-verify";
            const bool prepared=moco::uwp::PrepareAcceptanceDisk(argv[2],argv[8],persistence);
            std::printf("ACCEPTANCE_DISK phase=%s; prepared=%u; preserved=%u\n",persistence?"persistence":"initial",unsigned(prepared),unsigned(persistence && prepared));
            if(!prepared) return 3;
            argc=8;
        }
        if(!diagnosticLength) return controlled?2:DesktopProbe(argc,argv);
        moco::uwp::UserDevices external;moco::uwp::kernel::KernelBootResult completed;unsigned captures=0;
        const auto fs=moco::uwp::ProbeNativeFs();
        moco::uwp::diagnostics::Emit("cpuid","{"+moco::uwp::FsProbeMetadataJson(fs)+"}");
        moco::uwp::diagnostics::Emit("tls",std::string("backend=")+moco::uwp::RuntimeTlsBackend());
        DesktopProbeOptions options;options.devices=&external;options.result=&completed;options.lifecycleCycles=lifecycle?2:0;options.interactiveLaunch=dashboard;
        std::unique_ptr<moco::uwp::LifecycleAcceptance> acceptance;
        std::atomic<bool> controllerDone{false},controlledCleanup{false},controlledRetention{false};std::thread controller;
        auto collect=[&] {
            using namespace moco::uwp;const auto folder=std::wstring(argv[6]).substr(0,std::wstring(argv[6]).find_last_of(L"\\/"));
            std::vector<std::pair<std::wstring,std::wstring>> files={{argv[6],L"m9-framebuffer.bgra"},{std::wstring(argv[6])+(cancelTest?L".gpu1.bmp":L".gpu2.bmp"),L"m9-gpu.bmp"}};
            if(!cancelTest)files.push_back({std::wstring(argv[6])+L".resumed1.bgra",L"m9-framebuffer.bgra.resumed1.bgra"});
            if(functional) {files.push_back({std::wstring(argv[6])+L".terminal-utf8.bgra",L"m9-framebuffer.bgra.terminal-utf8.bgra"});files.push_back({std::wstring(argv[6])+L".pty-gpu.bmp",L"m9-pty-gpu.bmp"});}
            for(const auto& file:files) {std::string bytes;if(!diagnostics::ReadBounded(file.first,bytes,64*1024*1024) || !diagnostics::WriteAtomic(folder+L"\\"+file.second,bytes))return false;}
            return CollectDashboard(folder,folder+L"\\collection",*SharedProcessDiagnostics());
        };
        if(controlled) {
            using namespace moco::uwp;
            const auto started=GetTickCount64();
            SharedProcessDiagnostics()=std::make_shared<ProcessDiagnostics>(GetCurrentProcessId(),"host-"+std::to_string(GetCurrentProcessId())+"-"+std::to_string(started),started,"",[&](const std::string& state,const std::string& json) {
                const auto folder=std::wstring(argv[6]).substr(0,std::wstring(argv[6]).find_last_of(L"\\/"));
                return diagnostics::WriteAtomic(std::wstring(argv[6])+L".continuity.state",state) && diagnostics::WriteAtomic(std::wstring(argv[6])+L".continuity.json",json) && (!dashboard || (diagnostics::WriteAtomic(folder+L"\\m9-continuity.state",state) && diagnostics::WriteAtomic(folder+L"\\m9-continuity.json",json)));
            });
            acceptance=std::make_unique<moco::uwp::LifecycleAcceptance>("host-component-validation","Windows.Desktop",false,[&](const std::string& json) {
                FILE* file=nullptr;const auto path=std::wstring(argv[6])+L".acceptance.json";
                if(_wfopen_s(&file,path.c_str(),L"wb") || !file) return false;
                const bool wrote=std::fwrite(json.data(),1,json.size(),file)==json.size();
                const auto folder=std::wstring(argv[6]).substr(0,std::wstring(argv[6]).find_last_of(L"\\/"));
                return std::fclose(file)==0 && wrote && (!dashboard || diagnostics::WriteAtomic(folder+L"\\m9-acceptance.json",json));
            });
            if(functional) {
                acceptance->BeginFunctional();options.testCancellation=cancelTest;
                options.functionalCapture=[&](const std::vector<std::uint32_t>& pixels){return CaptureAcceptanceFrame(pixels,(std::wstring(argv[6])+L".pty-gpu.bmp").c_str());};
            }
            options.controlledLifecycle=acceptance.get();options.lifecycleCycles=1;options.controlledCleanup=[&]{return controlledCleanup.load();};
            controller=std::thread([&] {
                using namespace moco::uwp;
                for(unsigned i=0;!controllerDone && i<6000;++i) {
                    const auto evidence=acceptance->State();if(evidence.complete) return;
                    if(evidence.armed) {
                        if(cancelTest) {
                            if(!acceptance->CancelWait())return;
                            std::this_thread::sleep_for(std::chrono::milliseconds(700));
                            const auto retained=external.lifecycle.State();
                            controlledRetention=retained.active && retained.registered==31 && retained.boots==1 && !retained.pauses && !retained.resumes;
                            if(!collect())controlledRetention=false;
                            diagnostics::Emit("functional",controlledRetention?"M9.4 cancellation retained session without suspend approval PASS":"M9.4 cancellation retention FAIL");
                            controlledCleanup=true;return;
                        }
                        if(dashboard) {if(!SharedProcessDiagnostics()->PrepareDashboard()) {acceptance->Fail("dashboard departure marker failed");return;}TraceProcess("window.visibility","visible=0");}
                        TraceProcess("suspend.hook.enter","script simulation");
                        const auto generation=external.SuspendSession();
                        struct ResumeOnExit {UserDevices& devices;bool needed=true;~ResumeOnExit(){if(needed)devices.ResumeSession();}} resume{external};
                        acceptance->Suspending(generation,external.lifecycle.State());
                        if(!external.lifecycle.Wait(generation,3000)) {acceptance->Fail("scripted checkpoint timeout");return;}
                        std::uint64_t frame=0;std::vector<std::uint32_t> pixels;external.Snapshot(frame,pixels);
                        SharedProcessDiagnostics()->Checkpoint(external.lifecycle.State());
                        acceptance->Checkpoint(generation,external.lifecycle.State(),frame);
                        std::string pausedState;
                        if(!diagnostics::ReadBounded(std::wstring(argv[6])+L".continuity.state",pausedState) || !diagnostics::WriteAtomic(std::wstring(argv[6])+L".continuity.paused.state",pausedState)) {acceptance->Fail("paused diagnostic state copy failed");return;}
                        if(!moco::uwp::kernel::CopyKernelDiskCheckpoint((std::wstring(argv[6])+L".checkpoint.img").c_str())) {acceptance->Fail("checkpoint copy failed");return;}
                        if(recoverySeed) {
                            diagnostics::Emit("recovery","M95_CHECKPOINT_READY");diagnostics::Flush();
                            while(!controllerDone)std::this_thread::sleep_for(std::chrono::milliseconds(10));
                            return;
                        }
                        TraceProcess("suspend.deferral.complete.begin","script simulation");
                        std::this_thread::sleep_for(std::chrono::milliseconds(700));
                        std::uint64_t stable=0;std::vector<std::uint32_t> after;external.Snapshot(stable,after);
                        if(stable!=frame || after!=pixels || external.PushInput({HostInput::Kind::Key,'Q',0,0,true})) {acceptance->Fail("paused frame or input changed");return;}
                        diagnostics::Emit("lifecycle","M9 verified paused generation="+std::to_string(generation)+"; roles=31; disk flushed; input rejected");
                        TraceProcess("resume.hook.enter","script simulation");
                        std::string enteredState;
                        if(!diagnostics::ReadBounded(std::wstring(argv[6])+L".continuity.state",enteredState) || !diagnostics::WriteAtomic(std::wstring(argv[6])+L".continuity.entered.state",enteredState)) {acceptance->Fail("resume diagnostic state copy failed");return;}
                        TraceProcess("scheduler.wake.request");
                        external.ResumeSession();resume.needed=false;TraceProcess("scheduler.wake.return");
                        TraceProcess("graphics.validate.begin","WARP shared presentation path");TraceProcess("graphics.validate.exit","script simulation; actual UWP device validation pending");
                        TraceProcess("render.start.begin","script capture");TraceProcess("render.start.exit","script capture");
                        acceptance->Resuming(external.lifecycle.State());TraceProcess("resume.hook.exit","script simulation");
                        if(dashboard)TraceProcess("window.visibility","visible=1");
                        for(unsigned n=0;!controllerDone && n<1200;++n) {
                            if(acceptance->State().complete) {
                                if(!acceptance->State().passed) return;
                                std::this_thread::sleep_for(std::chrono::milliseconds(700));
                                const auto retained=external.lifecycle.State();
                                controlledRetention=retained.active && retained.registered==31 && retained.boots==1 && retained.pauses==1 && retained.resumes==1;
                                diagnostics::Emit("m9",controlledRetention?"M9.1 desktop kept active after PASS; scripted cleanup follows":"M9.1 desktop retention FAILED");
                                if(dashboard) {
                                    SharedProcessDiagnostics()->ConfirmDashboardReturn();
                                    const bool copied=collect();
                                    if(!copied)controlledRetention=false;
                                    diagnostics::Emit("m93",copied?"M9.3 dashboard collection PASS":"M9.3 dashboard collection FAILED");
                                }
                                controlledCleanup=true;return;
                            }
                            std::this_thread::sleep_for(std::chrono::milliseconds(10));
                        }
                        acceptance->Fail("scripted resume verification timeout");return;
                    }
                    std::this_thread::sleep_for(std::chrono::milliseconds(10));
                }
                acceptance->Fail("scripted controller preparation timeout");
            });
        }
        struct JoinController {std::atomic<bool>& done;std::thread& worker;~JoinController(){done=true;if(worker.joinable())worker.join();}} joinController{controllerDone,controller};
        options.capture=[&](const std::vector<std::uint32_t>& pixels) {
            ++captures;const auto path=std::wstring(argv[6])+((lifecycle || controlled)?L".gpu"+std::to_wstring(captures)+L".bmp":L".gpu.bmp");
            const bool passed=CaptureAcceptanceFrame(pixels,path.c_str());
            if(controlled) moco::uwp::TraceProcess(passed?"gpu.readback.pass":"gpu.readback.fail","script WARP capture");
            return passed;
        };
        const auto status=DesktopProbe(argc,argv,options);moco::uwp::diagnostics::Flush();
        std::printf("M8 backend=%s; software_tls=%llu\n",moco::uwp::RuntimeTlsBackend(),static_cast<unsigned long long>(completed.softwareTlsInstructions));
        const auto stats=moco::uwp::diagnostics::Snapshot();
        if(lifecycle || controlled) {const auto state=external.lifecycle.State();std::printf("M9 boots=%llu; pauses=%llu; resumes=%llu; error=%lld\n",static_cast<unsigned long long>(state.boots),static_cast<unsigned long long>(state.pauses),static_cast<unsigned long long>(state.resumes),static_cast<long long>(state.error));}
        std::printf("M6 shared_controller=1; external_devices=1; captures=%u; log_records=%llu; log_callbacks=%llu; log_errors=%llu\n",captures,stats.records,stats.callbacks,stats.errors);
        return status || captures!=(lifecycle?3u:cancelTest?1u:controlled?2u:1u) || completed.status || stats.errors || !stats.callbacks || (controlled && (!(cancelTest?acceptance->State().cancelled:acceptance->State().passed) || !controlledRetention))?1:0;
    }
    if(argc>1 && (std::wstring(argv[1])==L"graphics" || std::wstring(argv[1])==L"graphics-shell")) {
        if(argc!=7) return 2;
        const bool shell=std::wstring(argv[1])==L"graphics-shell";
        moco::uwp::kernel::ExecImage interpreter; moco::uwp::kernel::GraphicsBundle bundle;
        auto loaded=moco::uwp::kernel::LoadHostExecPackage(argv[3],argv[4],interpreter);
        if(!loaded) loaded=moco::uwp::kernel::LoadHostGraphicsBundle(argv[5],bundle);
        if(loaded) { std::printf("GRAPHICS bundle=%lld\n",static_cast<long long>(loaded)); return 3; }
        moco::uwp::UserDevices devices; devices.FeedConsole(shell?"wayland\nexit\n":"exec /bin/moco-wayland --test\n"); devices.CloseConsoleInput();
        std::atomic<bool> done{false}; std::string output; int stage=0; bool capture=false,observed=false;
        std::thread driver([&] {
            using Input=moco::uwp::HostInput;
            auto key=[&](unsigned code,bool down) { devices.PushInput({Input::Kind::Key,code,0,0,down}); };
            auto click=[&](unsigned button,int x,int y) { devices.PushInput({Input::Kind::PointerMove,0,x,y,false}); devices.PushInput({Input::Kind::PointerButton,button,x,y,true}); devices.PushInput({Input::Kind::PointerButton,button+1,x,y,false}); };
            for(unsigned ticks=0;!done && ticks<4500;++ticks) {
                output+=devices.TakeConsoleOutput();
                auto has=[&](const char* text) { return output.find(text)!=std::string::npos; };
                std::uint64_t generation=0; std::vector<std::uint32_t> pixels;
                if(!observed && has("client-red: frame callback OK") && has("client-blue: frame callback OK") && devices.Snapshot(generation,pixels)) {
                    observed=true; char values[160]; std::snprintf(values,sizeof(values),"GRAPHICS observed RGB: %06x/%06x/%06x; generation=%llu\n",pixels[200*1280+150]&0xffffffu,pixels[250*1280+300]&0xffffffu,pixels[250*1280+600]&0xffffffu,static_cast<unsigned long long>(generation)); output+=values;
                }
                if(stage==0 && has("client-red: frame callback OK") && has("client-blue: frame callback OK") && devices.Snapshot(generation,pixels) &&
                    (pixels[200*1280+150]&0xffffffu)==0xff0000u && (pixels[250*1280+300]&0xffffffu)==0x7f0080u && (pixels[250*1280+600]&0xffffffu)==0x000080u) {
                    FILE* file=nullptr; if(!_wfopen_s(&file,argv[6],L"wb") && file) { capture=std::fwrite(pixels.data(),4,pixels.size(),file)==pixels.size(); std::fclose(file); }
                    output+="GRAPHICS scene: two independent wl_shm clients, alpha and stacking OK\n";
                    click(0,150,200); stage=1;
                } else if(stage==1 && has("client-red: button 272 1")) {
                    key('A',true);key('A',false); devices.PushInput({Input::Kind::Wheel,120,150,200,false}); devices.PushInput({Input::Kind::PointerButton,3,150,200,true}); stage=2;
                } else if(stage==2 && has("wayland: resize started")) {
                    devices.PushInput({Input::Kind::PointerMove,0,110,160,false}); devices.PushInput({Input::Kind::PointerButton,4,110,160,false}); stage=20;
                } else if(stage==20 && has("client-red: configure 440x320 ack") && has("client-red: key 30 0") && has("client-red: wheel")) {
                    click(0,600,250); stage=3;
                } else if(stage==3 && has("client-blue: button 272 1")) {
                    key('B',true);key('B',false);key(16,true); devices.PushInput({Input::Kind::FocusLost,0,0,0,false});key('R',true);key('R',false);stage=4;
                } else if(stage==4 && has("client-blue: configure 1280x720 ack") && has("client-blue: key 48 0") && has("client-blue: key 42 0")) {
                    key('Q',true);key('Q',false);stage=5;
                } else if(stage==5 && has("client-blue: disconnected")) { click(0,150,200);stage=6;
                } else if(stage==6 && has("client-red: keyboard enter") && has("client-blue: keyboard leave")) { key('Q',true);key('Q',false);stage=7; }
                else if(shell && stage==7 && has("client-red: disconnected")) { key(27,true);key(27,false);stage=8; }
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
            if(!done) { output+="GRAPHICS driver timeout\n"; key(27,true); }
        });
        const auto result=moco::uwp::kernel::RunLinuxSession(devices,argv[2],nullptr,nullptr,nullptr,&interpreter,&bundle);
        done=true; driver.join(); output+=devices.TakeConsoleOutput();
        std::printf("%sGRAPHICS status=%lld; exit=%u; stage=%d; capture=%u; signal=%u; fault=%x; ip=%llx; address=%llx; mount=%lld; unmount=%lld; sync=%lld; flush=%lld\n",output.c_str(),
            static_cast<long long>(result.status),result.terminalExit,stage,unsigned(capture),result.terminalSignal,result.terminalFaultCode,
            static_cast<unsigned long long>(result.terminalFaultInstruction),static_cast<unsigned long long>(result.terminalFaultAddress),
            static_cast<long long>(result.mount),static_cast<long long>(result.unmount),static_cast<long long>(result.diskSync),static_cast<long long>(result.diskFlush));
        return result.status || result.terminalExit || stage!=(shell?8:7) || !capture?1:0;
    }
    if(argc>1 && std::wstring(argv[1])==L"link-host") {
        if(argc!=5) return 2;
        moco::uwp::kernel::ExecImage image;
        auto status=moco::uwp::kernel::LoadHostExecPackage(argv[2],argv[3],image);
        moco::uwp::ProfiledElf linked; linked.bytes={0xa5}; linked.sites={0xdeadbeef}; unsigned modules=0;
        if(!status) status=moco::uwp::LinkProfiledModules(image,"/modules/program",[&](const std::string& name,moco::uwp::ProfiledElf& output)->std::int64_t {
            const auto at=name.find_last_of('/'); const auto leaf=name.substr(at==std::string::npos?0:at+1);
            std::wstring file=std::wstring(argv[4])+L"\\"; file.append(leaf.begin(),leaf.end());
            moco::uwp::kernel::ExecImage loaded;
            const auto error=moco::uwp::kernel::LoadHostExecPackage(file.c_str(),(file+L".moco").c_str(),loaded);
            if(!error) { output=std::move(static_cast<moco::uwp::ProfiledElf&>(loaded)); ++modules; } return error;
        },linked);
        std::printf("LINK status=%lld; dependencies=%u; bytes=%llu; sites=%llu; entry=%llx; phdr=%llx; preserved=%u\n",static_cast<long long>(status),modules,
            static_cast<unsigned long long>(linked.bytes.size()),static_cast<unsigned long long>(linked.sites.size()),
            static_cast<unsigned long long>(linked.auxEntry),static_cast<unsigned long long>(linked.auxPhdr),
            unsigned(linked.bytes==std::vector<unsigned char>{0xa5} && linked.sites==std::vector<std::uint64_t>{0xdeadbeef}));
        return status?3:0;
    }
    if (argc > 1 && (std::wstring(argv[1]) == L"script" || std::wstring(argv[1])==L"script-musl" || std::wstring(argv[1])==L"script-volume")) {
        const bool withMusl=std::wstring(argv[1])==L"script-musl";
        const bool withVolume=std::wstring(argv[1])==L"script-volume";
        if (argc != (withVolume?7:withMusl?6:4)) { std::puts("usage: kernel_boot_probe script image commands-file [musl-elf musl-profile for script-musl]"); return 2; }
        moco::uwp::kernel::ExecImage interpreter;
        if(withMusl) { const auto error=moco::uwp::kernel::LoadHostExecPackage(argv[4],argv[5],interpreter); if(error) { std::printf("MUSL validation=%lld\n",static_cast<long long>(error)); return 3; } }
        std::FILE* file = nullptr;
        if (_wfopen_s(&file, argv[3], L"rb") || !file) return 2;
        std::array<char, 65537> bytes;
        const auto size = std::fread(bytes.data(), 1, bytes.size(), file);
        const bool failed = std::ferror(file) != 0;
        std::fclose(file);
        if (failed || size > 65536) { std::puts("Script must be at most 64 KiB."); return 2; }
        moco::uwp::UserDevices devices;
        if (!devices.FeedConsole(std::string(bytes.data(), size))) return 2;
        devices.CloseConsoleInput();
        moco::uwp::kernel::DataVolume volume;
        if(withVolume){volume.path=argv[4];const std::wstring type(argv[5]);volume.filesystem.clear();for(const auto ch:type){if(ch>127)return 2;volume.filesystem.push_back(static_cast<char>(ch));}const std::wstring mode(argv[6]);if(mode!=L"ro" && mode!=L"rw")return 2;volume.readOnly=mode==L"ro";}
        const auto result = moco::uwp::kernel::RunLinuxSession(devices, argv[2],nullptr,nullptr,nullptr,withMusl?&interpreter:nullptr,nullptr,withVolume?&volume:nullptr);
        if(withVolume)std::printf("DATA_VOLUME filesystem=%s; readonly=%u; mount=%lld; unmount=%lld\n",result.dataFilesystem.c_str(),unsigned(result.dataReadOnly),static_cast<long long>(result.dataMount),static_cast<long long>(result.dataUnmount));
        std::printf("%s", devices.TakeConsoleOutput().c_str());
        std::printf("SCRIPT status=%lld; exit=%u; exec=%llu; mount=%lld; unmount=%lld; sync=%lld; flush=%lld; signal=%u; resumes=%llu; yields=%llu; fs_repairs=%llu; vm_copy_bytes=%llu; vm_peak_snapshot_bytes=%llu\n",
            static_cast<long long>(result.status), result.terminalExit, static_cast<unsigned long long>(result.execTransitions),
            static_cast<long long>(result.mount), static_cast<long long>(result.unmount),
            static_cast<long long>(result.diskSync), static_cast<long long>(result.diskFlush), result.terminalSignal,
            static_cast<unsigned long long>(result.terminalResumes),static_cast<unsigned long long>(result.terminalYields),
            static_cast<unsigned long long>(result.terminalTlsRecoveries),
            static_cast<unsigned long long>(result.vmSnapshotBytes),static_cast<unsigned long long>(result.vmPeakSnapshotBytes));
        return result.status ? 1 : static_cast<int>(result.terminalExit);
    }
    if (argc > 1 && std::wstring(argv[1]) == L"install") {
        if (argc != 6) { std::puts("usage: kernel_boot_probe install image elf profile name"); return 2; }
        std::string name;
        for (const wchar_t* p = argv[5]; *p; ++p) { if (*p > 127) return 2; name.push_back(static_cast<char>(*p)); }
        moco::uwp::kernel::ExecImage image;
        const auto loaded = moco::uwp::kernel::LoadHostExecPackage(argv[3], argv[4], image);
        if (loaded) { std::printf("INSTALL validation=%lld; image untouched\n", static_cast<long long>(loaded)); return 3; }
        moco::uwp::UserDevices devices;
        devices.FeedConsole("exit\n");
        const auto result = moco::uwp::kernel::RunLinuxSession(devices, argv[2], &image, name.c_str());
        std::printf("INSTALL status=%lld; install=%lld; mount=%lld; unmount=%lld; sync=%lld; flush=%lld\n",
            static_cast<long long>(result.status), static_cast<long long>(result.install), static_cast<long long>(result.mount),
            static_cast<long long>(result.unmount), static_cast<long long>(result.diskSync), static_cast<long long>(result.diskFlush));
        if (!result.status) std::printf("Installed /home/apps/%s/program\n", name.c_str());
        return result.status ? 1 : 0;
    }
    std::puts("Starting actual Linux 6.12 LKL kernel with native UWP host callbacks...");
    moco::uwp::UserDevices terminal;
    const bool persistent = argc > 2;
    const bool readOnlyTest = argc > 1 && std::wstring(argv[1]) == L"persist-read";
    if (persistent) {
        terminal.FeedConsole("exec /bin/missing\n");
        if (!readOnlyTest) terminal.FeedConsole("cp /bin/moco-argv /home/moco-argv\ncp /bin/moco-argv.moco /home/moco-argv.moco\nexec /home/moco-argv hello Linux\nchmod 755 /home/moco-argv\n");
        terminal.FeedConsole("exec /home/moco-argv hello Linux\n");
    }
    if (persistent && !readOnlyTest) terminal.FeedConsole("write /home/persistent.txt disk-roundtrip-ok\n");
    if (persistent) terminal.FeedConsole("cat /home/persistent.txt\n");
    if (argc > 1) {
        terminal.FeedConsole(std::string("uname\npwd\nmkdir /work\ncd /work\nwrite note terminal-vfs-ok\ncat note\nls\ngraphics\ndesktop\ncat ") +
            (persistent ? "/home/desktop-note.txt" : "/desktop-note.txt") + "\nexit\n");
        terminal.PushInput({moco::uwp::HostInput::Kind::PointerButton, 1, 880, 140, true});
        terminal.PushInput({moco::uwp::HostInput::Kind::PointerButton, 2, 880, 140, false});
        terminal.PushInput({moco::uwp::HostInput::Kind::PointerButton, 1, 1060, 140, true});
    }
    const auto result = argc > 1 ? moco::uwp::kernel::RunLinuxSession(terminal, persistent ? argv[2] : nullptr) : moco::uwp::kernel::RunKernelBootProbe();
    std::printf("%s", result.log.c_str());
    std::printf("status=%lld boot=%d running=%d uname=%lld release=%s write=%lld read=%lld halt=%lld\n",
        static_cast<long long>(result.status), result.boot, int(result.running), static_cast<long long>(result.uname),
        result.release.c_str(), static_cast<long long>(result.written), static_cast<long long>(result.read),
        static_cast<long long>(result.halt));
    std::printf("ELF status=%lld exit=%u syscalls=%llu kernel_calls=%llu fork_state=%lld\n%s",
        static_cast<long long>(result.elfStatus), result.elfExit,
        static_cast<unsigned long long>(result.elfSyscalls), static_cast<unsigned long long>(result.kernelCalls),
        static_cast<long long>(result.forkState), result.elfOutput.c_str());
    if (argc > 1) {
        const auto output = terminal.TakeConsoleOutput();
        if (persistent && (result.execTransitions != 3 || output.find("execve: argc argv envp OK\n") == std::string::npos ||
            output.find("execve: hash/EFAULT/E2BIG rejection and failed-exec descriptor preservation OK\n") == std::string::npos ||
            output.find("execve: CLOEXEC and inherited descriptor OK\n") == std::string::npos ||
            output.find("execve: nova imagem do terminal iniciada\n") == std::string::npos ||
            output.find("execve TEST FAIL") != std::string::npos || output.find("ERRO: execve retornou") != std::string::npos)) {
            std::printf("exec transitions=%llu\n%s", static_cast<unsigned long long>(result.execTransitions), output.c_str()); return 4;
        }
        std::printf("DISK mount=%lld unmount=%lld flush=%lld\n", static_cast<long long>(result.mount),
            static_cast<long long>(result.unmount), static_cast<long long>(result.diskFlush));
        if (persistent && (result.mount || result.unmount || result.diskFlush ||
            output.find("linux$ cat /home/persistent.txt\ndisk-roundtrip-ok\n") == std::string::npos)) return 3;
        std::printf("TERMINAL status=%lld exit=%u syscalls=%llu\n%s", static_cast<long long>(result.terminalStatus),
            result.terminalExit, static_cast<unsigned long long>(result.terminalSyscalls), output.c_str());
        std::uint64_t generation = 0;
        std::vector<std::uint32_t> pixels;
        if (result.terminalStatus || result.terminalExit || output.find("linux$ cat note\nterminal-vfs-ok\n") == std::string::npos ||
            output.find("note\n") == std::string::npos || output.find("framebuffer: 1280x720") == std::string::npos ||
            output.find("desktop: file created\n") == std::string::npos ||
            output.find(std::string("linux$ cat ") + (persistent ? "/home/desktop-note.txt" : "/desktop-note.txt") +
                "\narquivo-criado-pela-interface-linux\n") == std::string::npos ||
            !terminal.Snapshot(generation, pixels) || pixels.size() != 1280 * 720 || pixels[0] != 0xff101c30u) return 2;
        std::puts("PASS: native Linux terminal, kernel directories/files and ELF-produced framebuffer pixels");
    }
    if (result.status) return 1;
    std::puts("PASS: real Linux kernel boot, uname, VFS create/write/read and clean halt on Windows host");
    return 0;
}
