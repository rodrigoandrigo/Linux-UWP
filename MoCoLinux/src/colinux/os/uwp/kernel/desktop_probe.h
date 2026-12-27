/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include "../user/diagnostic_log.h"
#include "lkl_disk.h"
#include "../user/lifecycle_acceptance.h"
#include "../user/console_session.h"
#include "../user/console_commands.h"
struct DesktopProbeOptions {
    unsigned lifecycleCycles=0;
    bool interactiveLaunch=false;
    bool testCancellation=false;
    std::function<void(const std::string&)> consoleOutput;
    std::function<bool(const std::string&)> consoleCommand;
    std::function<bool()> requestDesktop;
    std::function<bool(const std::vector<std::uint32_t>&)> functionalCapture;
    moco::uwp::LifecycleAcceptance* controlledLifecycle=nullptr;
    std::function<bool()> controlledCleanup;
    moco::uwp::UserDevices* devices=nullptr;
    moco::uwp::kernel::KernelBootResult* result=nullptr;
    std::function<bool(const std::vector<std::uint32_t>&)> capture;
    const moco::uwp::kernel::RootfsOptions* rootfs=nullptr;
    const moco::uwp::kernel::DataVolume* homeVolume=nullptr;
};
static int DesktopProbe(int argc,wchar_t **argv,const DesktopProbeOptions& options={})
{
    if(argc!=8) return 2;
    using namespace moco::uwp; using namespace moco::uwp::kernel;
    const bool verify=std::wstring(argv[1])==L"desktop-verify";
    ExecImage interpreter,busybox; GraphicsBundle bundle;
    auto loaded=LoadHostExecPackage(argv[3],argv[4],interpreter);
    if(!loaded) loaded=LoadHostGraphicsBundle(argv[5],bundle);
    if(!loaded) loaded=LoadHostExecPackage(argv[7],(std::wstring(argv[7])+L".moco").c_str(),busybox);
    if(loaded) {diagnostics::Emit("acceptance","bundle validation failed: "+std::to_string(loaded));
#ifdef MOCO_LKL_CONSOLE_PROBE
        std::printf("DESKTOP bundle=%lld\n",static_cast<long long>(loaded));
#endif
        return 3;
    }
    std::unique_ptr<UserDevices> local;if(!options.devices) local=std::make_unique<UserDevices>();
    UserDevices& devices=options.devices?*options.devices:*local;
    const std::string sessionCommands="session\ncat /home/Documents/note.txt\ncat /home/Documents/terminal.txt\ncat /home/.config/moco/session.conf\ncat /home/.local/state/moco/recovery.txt\nexit\n";
    if(options.interactiveLaunch)devices.FeedConsole("uname\n");else {devices.FeedConsole(sessionCommands);devices.CloseConsoleInput();}
    std::atomic<bool> done{false}; std::string output; int stage=options.interactiveLaunch?-2:0;bool capture=false;unsigned cycles=0,keyDownCount=0,typedCount=0;
    ConsoleSession interactiveConsole;Utf8Stream interactiveDecoder;std::wstring interactiveText;
    std::size_t terminalTextStart=0;unsigned terminalExpectedRevision=0;
    std::uint64_t pausedGeneration=0,resumeToken=0,resumedFrame=0;std::array<unsigned,5> owners{};unsigned restoredCount=0;
    auto* controlled=options.controlledLifecycle;
    const bool functional=controlled && controlled->State().functional;
    bool functionalPreludeDone=false,cancelled=false;unsigned focusCount=0,focusLostCount=0,ignoredCount=0,typedFocusCount=0,restoredFocusCount=0;
    std::thread driver([&] {
        auto key=[&](unsigned code,bool down) {devices.PushInput({HostInput::Kind::Key,code,0,0,down});};
        auto click=[&](int x,int y) {devices.PushInput({HostInput::Kind::PointerMove,0,x,y,false});devices.PushInput({HostInput::Kind::PointerButton,1,x,y,true});devices.PushInput({HostInput::Kind::PointerButton,2,x,y,false});};
        auto text=[&](const std::string& text) {for(unsigned char c:text) {
            unsigned code=0;bool shift=false;
            if(c>='a' && c<='z') code=c-'a'+'A'; else if(c>='A' && c<='Z') {code=c;shift=true;}
            else if(c>='0' && c<='9') code=c;
            else switch(c) {case '*':code=56;shift=true;break;case '&':code=55;shift=true;break;case '\'':code=222;break;case ' ':code=32;break;case '\n':code=13;break;case '-':code=189;break;case '/':code=191;break;case '.':code=190;break;case '>':code=190;shift=true;break;}
            if(!code) continue;if(shift) key(16,true);key(code,true);key(code,false);if(shift) key(16,false);
        }};
        auto ctrl=[&](unsigned code) {key(17,true);key(code,true);key(code,false);key(17,false);};
        auto has=[&](const char *value) {return output.find(value)!=std::string::npos;};
        auto count=[&](const char *value) {unsigned n=0;std::size_t at=0;while((at=output.find(value,at))!=std::string::npos) {++n;at+=std::strlen(value);}return n;};
        try {for(unsigned ticks=0;!done && (ticks<5000 || (controlled && (stage==44 || stage==45)));++ticks) {
            const auto chunk=devices.TakeConsoleOutput(); output+=chunk;
            if(stage<0 && options.consoleOutput && !chunk.empty()) options.consoleOutput(chunk);
            if(options.interactiveLaunch) {interactiveConsole.Observe(chunk);interactiveText+=interactiveDecoder.Feed(chunk);}
            if(stage==-2 && interactiveConsole.CanOpenDesktop() && has("Linux")) {
                const std::string command=u8"echo a\u00e7\u00e3o \u00f5\n";
                if(options.consoleCommand) {if(!options.consoleCommand(command))throw 12;interactiveConsole.Submitted(command);}
                else if(!SubmitConsole(devices,interactiveConsole,command))throw 12;
                stage=-1;
            } else if(stage==-1 && interactiveConsole.CanOpenDesktop() && interactiveText.find(L"\na\u00e7\u00e3o \u00f5\nlinux$ ")!=std::wstring::npos) {
                if(functional) {
                    if(!controlled->FunctionalStep("console-utf8"))throw 17;
                    const std::string fixture=u8"mkdir /home/Documents\nwrite /home/Documents/a\u00e7\u00e3o.txt a\u00e7\u00e3o \u00f5\n";
                    interactiveConsole.Submitted(fixture);if(!devices.FeedConsole(fixture))throw 13;stage=-3;continue;
                }
                interactiveConsole.Submitted("session\n");
                if(!devices.FeedConsole(std::string(u8"mkdir /home/Documents\nwrite /home/Documents/a\u00e7\u00e3o.txt a\u00e7\u00e3o \u00f5\n")+sessionCommands))throw 13;
                devices.CloseConsoleInput();diagnostics::Emit("m93","M9.3 console UTF-8 response and desktop launch PASS");stage=0;
            } else if(stage==-3 && interactiveConsole.CanOpenDesktop() && has("linux$ write /home/Documents/")) {
                const bool opened=options.requestDesktop?options.requestDesktop():OpenConsoleDesktop(devices,interactiveConsole);
                if(!opened)throw 18;
                if(options.requestDesktop)interactiveConsole.Submitted("session\n");
                devices.FeedConsole("cat /home/Documents/note.txt\ncat /home/Documents/terminal.txt\ncat /home/.config/moco/session.conf\ncat /home/.local/state/moco/recovery.txt\nexit\n");devices.CloseConsoleInput();
                diagnostics::Emit("functional","M9.4 console UTF-8 and Abrir desktop route PASS");stage=0;
            } else if(stage==0 && has("client-files: frame callback OK") && has("client-editor: frame callback OK") && has("client-terminal: frame callback OK")) {
                std::uint64_t generation=0;std::vector<std::uint32_t> pixels;
                if(devices.Snapshot(generation,pixels) && (pixels[80*1280+50]&0xffffffu)==0x234563 && (pixels[80*1280+560]&0xffffffu)==0x234563 && (pixels[420*1280+560]&0xffffffu)==0x234563) {
                    HANDLE file=CreateFileFromAppW(argv[6],GENERIC_WRITE,FILE_SHARE_READ,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
                    if(file!=INVALID_HANDLE_VALUE) {DWORD n=0;const auto bytes=static_cast<DWORD>(pixels.size()*4);capture=WriteFile(file,pixels.data(),bytes,&n,nullptr)!=FALSE && n==bytes && FlushFileBuffers(file);CloseHandle(file);}
                    if(capture && options.capture) {try{capture=options.capture(pixels);}catch(...){capture=false;diagnostics::Emit("acceptance","GPU capture callback exception");}}
                    if(functional && (!capture || !controlled->FunctionalStep("desktop-opened")))throw 19;
                    click(65,118);stage=1;
                }
            } else if(stage==1 && (verify?has("editor: opened /home/Documents/note.txt bytes=19"):has("files: created /home/Documents/note.txt"))) {
                if(verify) {click(750,530);text("cat /home/Documents/terminal.txt && echo b''usybox-cat-ok\n");stage=11;}
                else {
                    click(750,200);text("desktop persist ok\n");text("x");key(8,true);key(8,false);
                    key(37,true);key(37,false);text("x");key(37,true);key(37,false);key(46,true);key(46,false);key(39,true);key(39,false);
                    ctrl('S');stage=2;
                }
            } else if(stage==2 && has("editor: saved /home/Documents/note.txt bytes=19")) {click(250,146);stage=3;}
            else if(stage==3 && has("sessiond: settings saved light")) {click(70,172);stage=4;}
            else if(stage==4 && has("session: services ready generation=2")) {
                if(functional) {terminalTextStart=output.size();click(750,530);text("cat /home/Documents/*.txt\n");stage=72;continue;}
                click(750,200);text("unsaved draft");
                if(options.lifecycleCycles) stage=40;else {ctrl('Q');stage=5;}
            }
            else if(stage==5 && has("session: reaped editor status=0")) {click(70,146);stage=6;}
            else if(stage==6 && count("client-editor: frame callback OK")>=2 && count("editor: opened /home/Documents/note.txt bytes=19")>=1) {
                if(options.interactiveLaunch && !functional) {terminalTextStart=output.size();click(750,530);text("cat /home/Documents/*.txt\n");stage=72;}
                else {click(750,530);text("echo terminal-ok > /home/Documents/terminal.txt\n");text("cat /home/Documents/terminal.txt && echo b''usybox-cat-ok\n");text("/bin/moco-sessiond --probe\n");stage=7;}
            } else if(stage==7 && has("busybox-cat-ok") && has("sessiond-probe: credentials, singleton, malformed records and immutable settings OK")) {
                click(240,172);stage=10;
            } else if(stage==72 && output.find(u8"a\u00e7\u00e3o \u00f5",terminalTextStart)!=std::string::npos) {
                const auto at=output.find("terminal: PTY revision=",output.find(u8"a\u00e7\u00e3o \u00f5",terminalTextStart));
                if(at!=std::string::npos) {terminalExpectedRevision=static_cast<unsigned>(std::stoul(output.substr(at+std::strlen("terminal: PTY revision="))));stage=71;}
            } else if(stage==71) {
                std::uint64_t frame=0;std::vector<std::uint32_t> pixels;
                const auto at=output.rfind("client-terminal: frame revision=");
                const auto rendered=at==std::string::npos?0:static_cast<unsigned>(std::stoul(output.substr(at+std::strlen("client-terminal: frame revision="))));
                if(rendered>=terminalExpectedRevision && devices.Snapshot(frame,pixels)) {
                    FILE* file=nullptr;const auto path=std::wstring(argv[6])+L".terminal-utf8.bgra";
                    if(_wfopen_s(&file,path.c_str(),L"wb") || !file)throw 15;
                    const auto wrote=std::fwrite(pixels.data(),4,pixels.size(),file);std::fclose(file);if(wrote!=pixels.size())throw 16;
                    diagnostics::Emit("m93","M9.3 BusyBox PTY UTF-8 response and rendered frame PASS");
                    if(functional && !functionalPreludeDone) {
                        if((options.functionalCapture && !options.functionalCapture(pixels)) || !controlled->FunctionalStep("pty-utf8"))throw 20;
                        focusCount=count("client-editor: keyboard enter");click(750,200);stage=75;continue;
                    }
                    text("echo terminal-ok > /home/Documents/terminal.txt\n");text("cat /home/Documents/terminal.txt && echo b''usybox-cat-ok\n");text("/bin/moco-sessiond --probe\n");stage=7;
                }
            }
            else if(stage==75 && count("client-editor: keyboard enter")>focusCount) {
                focusLostCount=count("wayland: focus cleared reason=background");ignoredCount=count("wayland: key ignored without focus code=47");click(15,690);stage=76;
            } else if(stage==76 && count("wayland: focus cleared reason=background")>focusLostCount) {key('V',true);key('V',false);stage=77;}
            else if(stage==77 && count("wayland: key ignored without focus code=47")>ignoredCount) {
                focusLostCount=count("wayland: focus cleared reason=host");
                devices.PushInput({HostInput::Kind::PointerMove,0,650,420,false});devices.PushInput({HostInput::Kind::PointerButton,1,650,420,true});key(16,true);
                devices.PushInput({HostInput::Kind::FocusLost,0,0,0,false});stage=78;
            } else if(stage==78 && count("wayland: focus cleared reason=host")>focusLostCount) {
                devices.PushInput({HostInput::Kind::PointerMove,0,900,650,false});
                devices.PushInput({HostInput::Kind::PointerButton,2,900,650,false});key(16,false);
                typedFocusCount=count("editor: typed=118 bytes=20");click(750,200);key('V',true);key('V',false);stage=79;
            } else if(stage==79 && count("editor: typed=118 bytes=20")>typedFocusCount) {
                restoredFocusCount=count("editor: buffer bytes=19");key(8,true);key(8,false);stage=80;
            } else if(stage==80 && count("editor: buffer bytes=19")>restoredFocusCount) {
                std::uint64_t frame=0;std::vector<std::uint32_t> pixels;
                if(!has("wayland: unmatched button release ignored") || !devices.Snapshot(frame,pixels) || (pixels[420*1280+560]&0xffffffu)!=0x234563 || !controlled->FunctionalStep("mouse-focus"))throw 21;
                functionalPreludeDone=true;diagnostics::Emit("functional","M9.4 mouse/focus inside, background, host loss, drag and modifier release PASS");
                click(750,200);text("unsaved draft");stage=40;
            }
            else if(stage==11 && has("busybox-cat-ok")) {click(240,172);stage=10;}
            else if(stage==40 && has("editor: buffer bytes=32")) {
                keyDownCount=count("client-editor: key 42 1");key(16,true);stage=41;
            } else if(stage==41 && count("client-editor: key 42 1")>keyDownCount) {
                for(unsigned i=0;i<5;++i) {
                    const auto needle="lifecycle: registered role="+std::to_string(1u<<i)+" pid=";
                    const auto at=output.rfind(needle);if(at==std::string::npos) throw 1;
                    owners[i]=static_cast<unsigned>(std::stoul(output.substr(at+needle.size())));
                }
                if(controlled) {
                    if(!capture) throw 11;
                    controlled->Arm(owners,devices.lifecycle.State());stage=44;
                    diagnostics::Emit("m9","M9.1 READY: desktop and dirty draft active; use dashboard then return; no automatic logout");
                    continue;
                }
                resumeToken=devices.SuspendSession();
                struct ResumeOnExit {UserDevices& devices;~ResumeOnExit(){devices.ResumeSession();}} resumeOnExit{devices};
                if(!devices.lifecycle.Wait(resumeToken,3000)) throw 2;
                const auto state=devices.lifecycle.State();if(state.required!=31 || state.acknowledged!=31 || state.error || state.boots!=1) throw 3;
                std::vector<std::uint32_t> paused;if(!devices.Snapshot(pausedGeneration,paused)) throw 4;
                // Capture a consistent on-disk checkpoint before normal logout.
                if(!cycles) {
                    const auto path=std::wstring(argv[6])+L".checkpoint.img";
                    if(!CopyKernelDiskCheckpoint(path.c_str())) throw 5;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(700));
                std::uint64_t stable=0;std::vector<std::uint32_t> pixels;
                if(!devices.Snapshot(stable,pixels) || stable!=pausedGeneration || pixels!=paused) throw 6;
                if(devices.PushInput({HostInput::Kind::Key,'Q',0,0,true})) throw 7;
                diagnostics::Emit("lifecycle","M9 verified paused generation="+std::to_string(resumeToken)+"; roles=31; disk flushed; input rejected");
                stage=42;
            } else if(stage==44) {
                const auto evidence=controlled->State();
                if(evidence.cancelled) {cancelled=true;ticks=0;if(options.testCancellation) {typedFocusCount=count("editor: typed=113 bytes=33");devices.ResetInput();click(750,200);key('Q',true);key('Q',false);stage=90;}else stage=45;continue;}
                if(evidence.complete && !evidence.passed) throw 9;
                if(evidence.returned) {resumeToken=evidence.generation;pausedGeneration=evidence.pausedFrame;stage=42;ticks=4000;}
            } else if(stage==42) {
                bool resumed=true;
                for(unsigned i=0;i<5;++i) {
                    const auto marker="lifecycle: role="+std::to_string(1u<<i)+" resumed="+std::to_string(resumeToken)+" pid="+std::to_string(owners[i])+" tls=1";
                    if(!has(marker.c_str())) resumed=false;
                }
                std::uint64_t generation=0;std::vector<std::uint32_t> pixels;
                if(resumed && devices.Snapshot(generation,pixels) && generation>pausedGeneration) {
                    resumedFrame=generation;
                    const auto path=std::wstring(argv[6])+L".resumed"+std::to_wstring(cycles+1)+L".bgra";
                    FILE* file=nullptr;bool stored=!_wfopen_s(&file,path.c_str(),L"wb") && file;
                    if(stored) {stored=std::fwrite(pixels.data(),4,pixels.size(),file)==pixels.size();std::fclose(file);}
                    if(!stored || !options.capture || !options.capture(pixels)) throw 8;
                    typedCount=count("editor: typed=122 bytes=33");click(750,200);key('Z',true);key('Z',false);stage=43;
                }
            } else if(stage==43 && count("editor: typed=122 bytes=33")>typedCount) {
                restoredCount=count("editor: buffer bytes=32");key(8,true);key(8,false);++cycles;
                diagnostics::Emit("lifecycle","M9 resume verified cycle="+std::to_string(cycles)+"; same PIDs/TLS; new GPU frame; lowercase input OK");
                if(controlled) stage=46;else if(cycles<options.lifecycleCycles) stage=40;else {ctrl('Q');stage=5;}
            } else if(stage==46 && count("editor: buffer bytes=32")>restoredCount) {
                controlled->Verify(true,true,true,resumedFrame,devices.lifecycle.State());
                if(!controlled->State().passed) throw 10;
                stage=45;
            } else if(stage==45 && options.controlledCleanup && options.controlledCleanup()) {
                ticks=0;ctrl('Q');stage=5;
            } else if(stage==90 && count("editor: typed=113 bytes=33")>typedFocusCount) {
                key(8,true);key(8,false);diagnostics::Emit("functional","M9.4 cancelled wait; guest input usable; no suspend approval PASS");stage=45;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }}catch(int code) {if(controlled) controlled->Fail("desktop driver failed check="+std::to_string(code));diagnostics::Emit("acceptance","M9 driver failed check="+std::to_string(code));}
        catch(...) {if(controlled) controlled->Fail("desktop driver exception");diagnostics::Emit("acceptance","input driver exception");}
        if(controlled && !controlled->State().complete) controlled->Fail(done?"desktop ended before suspend/resume validation":"desktop preparation or resume verification timed out");
        if(!done) {key(27,true);output+="DESKTOP driver timeout\n";diagnostics::Emit("acceptance","driver watchdog/exception requested clean exit");}
    });
    struct JoinDriver {std::atomic<bool>& done;std::thread& thread;~JoinDriver(){done=true;if(thread.joinable())thread.join();}} join{done,driver};
    const auto result=RunLinuxSession(devices,argv[2],nullptr,nullptr,&busybox,&interpreter,&bundle,options.homeVolume,options.rootfs);
    done=true;driver.join();if(options.result) *options.result=result;
    const auto tail=devices.TakeConsoleOutput();output+=tail;
#ifdef MOCO_LKL_CONSOLE_PROBE
    // Print one complete guest transcript after halt. Kernel stdout on another
    // thread must not split terminal prompts used by the scripted assertions.
    std::fwrite(output.data(),1,output.size(),stdout);
#endif
    char summary[768];std::snprintf(summary,sizeof summary,"DESKTOP status=%lld; exit=%u; stage=%d; capture=%u; signal=%u; fault=%x; ip=%llx; address=%llx; vm_peak=%llu; mount=%lld; unmount=%lld; sync=%lld; flush=%lld\n",
        static_cast<long long>(result.status),result.terminalExit,stage,unsigned(capture),result.terminalSignal,result.terminalFaultCode,
        static_cast<unsigned long long>(result.terminalFaultInstruction),static_cast<unsigned long long>(result.terminalFaultAddress),static_cast<unsigned long long>(result.vmPeakSnapshotBytes),
        static_cast<long long>(result.mount),static_cast<long long>(result.unmount),static_cast<long long>(result.diskSync),static_cast<long long>(result.diskFlush));
    diagnostics::Emit("acceptance",summary);
#ifdef MOCO_LKL_CONSOLE_PROBE
    std::printf("%s",summary);
#endif
    if(options.lifecycleCycles) {const auto lifecycle=devices.lifecycle.State();if((!cancelled && cycles!=options.lifecycleCycles) || lifecycle.pauses!=cycles || lifecycle.resumes!=cycles || lifecycle.boots!=1) return 1;}
    return result.status || result.terminalExit || stage!=10 || !capture || output.find("busybox-cat-ok")==std::string::npos || output.find("cat: not found")!=std::string::npos || output.find("desktop persist ok\n")==std::string::npos || output.find("terminal-ok\n")==std::string::npos?1:0;
}
