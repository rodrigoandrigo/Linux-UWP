/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include "../user/diagnostic_log.h"
#include "lkl_disk.h"
struct DesktopProbeOptions {
    unsigned lifecycleCycles=0;
    moco::uwp::UserDevices* devices=nullptr;
    moco::uwp::kernel::KernelBootResult* result=nullptr;
    std::function<bool(const std::vector<std::uint32_t>&)> capture;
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
    devices.FeedConsole("session\ncat /home/Documents/note.txt\ncat /home/Documents/terminal.txt\ncat /home/.config/moco/session.conf\ncat /home/.local/state/moco/recovery.txt\nexit\n");devices.CloseConsoleInput();
    std::atomic<bool> done{false}; std::string output; int stage=0;bool capture=false;unsigned cycles=0,keyDownCount=0,typedCount=0;
    std::uint64_t pausedGeneration=0,resumeToken=0;std::array<unsigned,5> owners{};
    std::thread driver([&] {
        auto key=[&](unsigned code,bool down) {devices.PushInput({HostInput::Kind::Key,code,0,0,down});};
        auto click=[&](int x,int y) {devices.PushInput({HostInput::Kind::PointerMove,0,x,y,false});devices.PushInput({HostInput::Kind::PointerButton,1,x,y,true});devices.PushInput({HostInput::Kind::PointerButton,2,x,y,false});};
        auto text=[&](const std::string& text) {for(unsigned char c:text) {
            unsigned code=0;bool shift=false;
            if(c>='a' && c<='z') code=c-'a'+'A'; else if(c>='A' && c<='Z') {code=c;shift=true;}
            else if(c>='0' && c<='9') code=c;
            else switch(c) {case '&':code=55;shift=true;break;case '\'':code=222;break;case ' ':code=32;break;case '\n':code=13;break;case '-':code=189;break;case '/':code=191;break;case '.':code=190;break;case '>':code=190;shift=true;break;}
            if(!code) continue;if(shift) key(16,true);key(code,true);key(code,false);if(shift) key(16,false);
        }};
        auto ctrl=[&](unsigned code) {key(17,true);key(code,true);key(code,false);key(17,false);};
        auto has=[&](const char *value) {return output.find(value)!=std::string::npos;};
        auto count=[&](const char *value) {unsigned n=0;std::size_t at=0;while((at=output.find(value,at))!=std::string::npos) {++n;at+=std::strlen(value);}return n;};
        try {for(unsigned ticks=0;!done && ticks<5000;++ticks) {
            const auto chunk=devices.TakeConsoleOutput(); output+=chunk;
            if(stage==0 && has("client-files: frame callback OK") && has("client-editor: frame callback OK") && has("client-terminal: frame callback OK")) {
                std::uint64_t generation=0;std::vector<std::uint32_t> pixels;
                if(devices.Snapshot(generation,pixels) && (pixels[80*1280+50]&0xffffffu)==0x234563 && (pixels[80*1280+560]&0xffffffu)==0x234563 && (pixels[420*1280+560]&0xffffffu)==0x234563) {
                    HANDLE file=CreateFileFromAppW(argv[6],GENERIC_WRITE,FILE_SHARE_READ,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
                    if(file!=INVALID_HANDLE_VALUE) {DWORD n=0;const auto bytes=static_cast<DWORD>(pixels.size()*4);capture=WriteFile(file,pixels.data(),bytes,&n,nullptr)!=FALSE && n==bytes && FlushFileBuffers(file);CloseHandle(file);}
                    if(capture && options.capture) {try{capture=options.capture(pixels);}catch(...){capture=false;diagnostics::Emit("acceptance","GPU capture callback exception");}}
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
                click(750,200);text("unsaved draft");
                if(options.lifecycleCycles) stage=40;else {ctrl('Q');stage=5;}
            }
            else if(stage==5 && has("session: reaped editor status=0")) {click(70,146);stage=6;}
            else if(stage==6 && count("client-editor: frame callback OK")>=2 && count("editor: opened /home/Documents/note.txt bytes=19")>=1) {
                click(750,530);text("echo terminal-ok > /home/Documents/terminal.txt\n");text("cat /home/Documents/terminal.txt && echo b''usybox-cat-ok\n");text("/bin/moco-sessiond --probe\n");stage=7;
            } else if(stage==7 && has("busybox-cat-ok") && has("sessiond-probe: credentials, singleton, malformed records and immutable settings OK")) {click(240,172);stage=10;}
            else if(stage==11 && has("busybox-cat-ok")) {click(240,172);stage=10;}
            else if(stage==40 && has("editor: buffer bytes=32")) {
                keyDownCount=count("client-editor: key 42 1");key(16,true);stage=41;
            } else if(stage==41 && count("client-editor: key 42 1")>keyDownCount) {
                for(unsigned i=0;i<5;++i) {
                    const auto needle="lifecycle: registered role="+std::to_string(1u<<i)+" pid=";
                    const auto at=output.rfind(needle);if(at==std::string::npos) throw 1;
                    owners[i]=static_cast<unsigned>(std::stoul(output.substr(at+needle.size())));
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
            } else if(stage==42) {
                bool resumed=true;
                for(unsigned i=0;i<5;++i) {
                    const auto marker="lifecycle: role="+std::to_string(1u<<i)+" resumed="+std::to_string(resumeToken)+" pid="+std::to_string(owners[i])+" tls=1";
                    if(!has(marker.c_str())) resumed=false;
                }
                std::uint64_t generation=0;std::vector<std::uint32_t> pixels;
                if(resumed && devices.Snapshot(generation,pixels) && generation>pausedGeneration) {
                    const auto path=std::wstring(argv[6])+L".resumed"+std::to_wstring(cycles+1)+L".bgra";
                    FILE* file=nullptr;bool stored=!_wfopen_s(&file,path.c_str(),L"wb") && file;
                    if(stored) {stored=std::fwrite(pixels.data(),4,pixels.size(),file)==pixels.size();std::fclose(file);}
                    if(!stored || !options.capture || !options.capture(pixels)) throw 8;
                    typedCount=count("editor: typed=122 bytes=33");key('Z',true);key('Z',false);stage=43;
                }
            } else if(stage==43 && count("editor: typed=122 bytes=33")>typedCount) {
                key(8,true);key(8,false);++cycles;
                diagnostics::Emit("lifecycle","M9 resume verified cycle="+std::to_string(cycles)+"; same PIDs/TLS; new GPU frame; lowercase input OK");
                if(cycles<options.lifecycleCycles) stage=40;else {ctrl('Q');stage=5;}
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }}catch(int code) {diagnostics::Emit("acceptance","M9 driver failed check="+std::to_string(code));}
        catch(...) {diagnostics::Emit("acceptance","input driver exception");}
        if(!done) {key(27,true);output+="DESKTOP driver timeout\n";diagnostics::Emit("acceptance","driver watchdog/exception requested clean exit");}
    });
    struct JoinDriver {std::atomic<bool>& done;std::thread& thread;~JoinDriver(){done=true;if(thread.joinable())thread.join();}} join{done,driver};
    const auto result=RunLinuxSession(devices,argv[2],nullptr,nullptr,&busybox,&interpreter,&bundle);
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
    if(options.lifecycleCycles) {const auto lifecycle=devices.lifecycle.State();if(cycles!=options.lifecycleCycles || lifecycle.pauses!=cycles || lifecycle.resumes!=cycles || lifecycle.boots!=1) return 1;}
    return result.status || result.terminalExit || stage!=10 || !capture || output.find("busybox-cat-ok")==std::string::npos || output.find("cat: not found")!=std::string::npos || output.find("desktop persist ok\n")==std::string::npos || output.find("terminal-ok\n")==std::string::npos?1:0;
}
