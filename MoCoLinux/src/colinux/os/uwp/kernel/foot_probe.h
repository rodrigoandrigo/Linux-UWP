/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
// Console-only component harness, using the existing session and input queue.
static int FootProbe(int argc,wchar_t** argv){
    using namespace moco::uwp;using namespace moco::uwp::kernel;
    if(argc!=8)return 2;ExecImage interpreter,busybox;GraphicsBundle bundle;
    auto error=LoadHostExecPackage(argv[3],argv[4],interpreter);
    if(!error)error=LoadHostExecPackage(argv[7],(std::wstring(argv[7])+L".moco").c_str(),busybox);
    if(!error)error=LoadHostGraphicsBundle(argv[5],bundle);if(error){std::printf("FOOT bundle=%lld\n",static_cast<long long>(error));return 3;}
    const bool m26=std::wstring(argv[1])==L"foot-m26";
    const bool m25=std::wstring(argv[1])==L"foot-m25";
    UserDevices devices;devices.FeedConsole(m26?"session\ncat /home/m26-foot.txt\nexit\n":m25?"session\ncat /home/m25-jobs.txt\ncat /home/m25-edit.txt\ncat /home/.ash_history\nexit\n":"session\ncat /home/foot-proof.txt\ncat /home/foot-input.txt\nexit\n");devices.CloseConsoleInput();
    const bool scripted=GetEnvironmentVariableW(L"MOCO_FOOT_TEST_COMMAND",nullptr,0)!=0;
    std::atomic<bool> done{false};std::string output;bool mapped=false,capture=false,lifecycle=false,resized=false;
    std::atomic<unsigned> acquirePid{0},acquireParent{0},foreground{0},stoppedPid{0},continuedPid{0},spawnPid{0},spawnParent{0};
    if(m25 || m26)diagnostics::SetCallback([&](const std::string& line){
        unsigned a=0,b=0,c=0;std::size_t at;
        if((at=line.find("acquire pid="))!=std::string::npos && sscanf_s(line.c_str()+at,"acquire pid=%u parent=%u",&a,&b)==2){acquirePid=a;acquireParent=b;foreground=a;}
        if((at=line.find("foreground session="))!=std::string::npos && sscanf_s(line.c_str()+at,"foreground session=%u group=%u",&a,&b)==2 && a==acquirePid.load())foreground=b;
        if((at=line.find("transition pid="))!=std::string::npos && sscanf_s(line.c_str()+at,"transition pid=%u stopped=%u signal=%u",&a,&b,&c)==3){if(b)stoppedPid=a;else continuedPid=a;}
        if((at=line.find("spawn pid="))!=std::string::npos && sscanf_s(line.c_str()+at,"spawn pid=%u parent=%u",&a,&b)==2){spawnPid=a;spawnParent=b;}
    });
    std::thread driver([&]{
        unsigned mappedTicks=0,m25Stage=0,stageTicks=0,shellPid=0,workerPid=0;bool launch=false;std::uint64_t token=0;
        auto click=[&](int x,int y){devices.PushInput({HostInput::Kind::PointerMove,0,x,y,false});devices.PushInput({HostInput::Kind::PointerButton,1,x,y,true});devices.PushInput({HostInput::Kind::PointerButton,2,x,y,false});};
        auto key=[&](unsigned code,bool down){devices.PushInput({HostInput::Kind::Key,code,0,0,down});};
        auto type=[&](const char* text){for(;*text;++text){unsigned code=0;bool shift=false;
            if(*text>='a' && *text<='z')code=*text-'a'+'A';else if(*text>='A' && *text<='Z'){code=*text;shift=true;}else if(*text>='0' && *text<='9')code=*text;
            else switch(*text){case '\n':code=13;break;case ' ':code=32;break;case '-':code=189;break;case '=':code=187;break;case '/':code=191;break;case '.':code=190;break;case '>':code=190;shift=true;break;case '\'':code=222;break;case '\\':code=220;break;case ';':code=186;break;case '&':code=55;shift=true;break;case '$':code=52;shift=true;break;case '%':code=53;shift=true;break;}
            if(!code)continue;if(shift)key(16,true);key(code,true);key(code,false);if(shift)key(16,false);
            if(m25 || m26)std::this_thread::sleep_for(std::chrono::milliseconds(*text=='\n'?180:25));
        }};
        for(unsigned tick=0;!done.load() && tick<18000;++tick){
            output+=devices.TakeConsoleOutput();mapped=output.find("wayland: mapped moco.foot")!=std::string::npos;
            if(!launch && output.find("session: launched foot")!=std::string::npos)launch=true;
            if(!launch && output.find("wayland: mapped moco.terminal")!=std::string::npos && tick>200){click(335,145);launch=true;}
            if(mapped)++mappedTicks;
            if(m26){
                auto next=[&]{++m25Stage;stageTicks=0;};++stageTicks;
                if(m25Stage==0 && mapped && mappedTicks>100 && acquirePid.load()){
                    shellPid=acquirePid.load();click(800,470);type("echo shell-before=$$ > /home/m26-foot.txt\nps -T >> /home/m26-foot.txt\ntop -d 1\n");next();
                }else if(m25Stage==1 && foreground.load()!=shellPid && foreground.load()){
                    const auto snapshot=devices.proc->Snapshot();for(const auto& t:snapshot->tasks)if(t.tid==foreground.load() && (t.comm=="top" || t.cmdline.find("top")!=std::string::npos)){workerPid=t.tid;next();break;}
                }else if(m25Stage==2 && stageTicks>300){
                    const auto snapshot=devices.proc->Snapshot();bool found=false;for(const auto& t:snapshot->tasks)if(t.tid==workerPid && (t.comm=="top" || t.cmdline.find("top")!=std::string::npos))found=true;
                    std::printf("M26_TOP running=%u pid=%u shell=%u\n",unsigned(found),workerPid,shellPid);
                    if(!found)break;
                    token=devices.SuspendSession();const bool paused=devices.lifecycle.Wait(token,8000);const auto state=devices.lifecycle.State();lifecycle=paused && state.required==63 && state.acknowledged==63 && !state.error && state.boots==1;devices.ResumeSession();next();
                }else if(m25Stage==3 && stageTicks>100){
                    devices.PushInput({HostInput::Kind::PointerMove,0,1232,500,false});devices.PushInput({HostInput::Kind::PointerButton,1,1232,500,true});next();
                }else if(m25Stage==4 && output.find("wayland: resize started")!=std::string::npos){devices.PushInput({HostInput::Kind::PointerMove,0,1180,500,false});next();
                }else if(m25Stage==5 && output.find("wayland: Foot buffer 628x264")!=std::string::npos){devices.PushInput({HostInput::Kind::PointerButton,2,1180,500,false});next();
                }else if(m25Stage==6 && stageTicks>200){click(800,470);type("q");next();
                }else if(m25Stage==7 && foreground.load()==shellPid){
                    type("echo shell-after=$$ >> /home/m26-foot.txt\nps -T >> /home/m26-foot.txt\necho m26-top-quit >> /home/m26-foot.txt\n");next();
                }else if(m25Stage==8 && stageTicks>200){
                    const auto snapshot=devices.proc->Snapshot();bool found=false;for(const auto& t:snapshot->tasks)if(t.tid==workerPid)found=true;
                    const auto state=devices.lifecycle.State();lifecycle=lifecycle && state.resumes==1 && !found;
                    resized=true;std::uint64_t generation=0;std::vector<std::uint32_t> pixels;
                    if(devices.Snapshot(generation,pixels)){FILE* file=nullptr;if(!_wfopen_s(&file,argv[6],L"wb") && file){capture=std::fwrite(pixels.data(),4,pixels.size(),file)==pixels.size();std::fclose(file);}}
                    std::printf("M26_TOP reaped=%u resumes=%llu\n",unsigned(!found),static_cast<unsigned long long>(state.resumes));
                    key(17,true);key('D',true);key('D',false);key(17,false);next();
                }else if(m25Stage==9 && output.find("session: reaped foot status=0")!=std::string::npos){click(245,170);next();}
                if(tick==17900){std::printf("M26 driver timeout stage=%u fg=%u shell=%u\n",m25Stage,foreground.load(),shellPid);click(245,170);}
                std::this_thread::sleep_for(std::chrono::milliseconds(5));continue;
            }
            if(m25){
                auto ctrl=[&](unsigned code){key(17,true);key(code,true);key(code,false);key(17,false);};
                auto next=[&]{++m25Stage;stageTicks=0;};++stageTicks;
                if(m25Stage==0 && mapped && mappedTicks>100){
                    click(800,470);type("echo shell-before=$$ > /home/m25-jobs.txt\nsleep 120\n");next();
                }else if(m25Stage==1 && acquirePid.load() && foreground.load()!=acquirePid.load()){
                    shellPid=acquirePid.load();workerPid=foreground.load();ctrl('Z');next();
                }else if(m25Stage==2 && stoppedPid.load()==workerPid && foreground.load()==shellPid){
                    type("jobs >> /home/m25-jobs.txt\nbg\n");next();
                }else if(m25Stage==3 && continuedPid.load()==workerPid){
                    type("jobs >> /home/m25-jobs.txt\nfg\n");next();
                }else if(m25Stage==4 && foreground.load()==workerPid){ctrl('C');next();
                }else if(m25Stage==5 && foreground.load()==shellPid){
                    type("echo m25-fg-after-int >> /home/m25-jobs.txt\nsleep 120 &\n");next();
                }else if(m25Stage==6 && spawnParent.load()==shellPid && spawnPid.load()!=workerPid){type("jobs >> /home/m25-jobs.txt\n");next();
                }else if(m25Stage==7 && stageTicks>200){
                    token=devices.SuspendSession();const bool paused=devices.lifecycle.Wait(token,8000);const auto state=devices.lifecycle.State();lifecycle=paused && state.required==63 && state.acknowledged==63 && !state.error && state.boots==1;devices.ResumeSession();next();
                }else if(m25Stage==8 && stageTicks>200){
                    click(800,470);type("echo shell-after=$$ >> /home/m25-jobs.txt\njobs >> /home/m25-jobs.txt\nkill %1\nwait\necho m25-job-collected >> /home/m25-jobs.txt\ntrap 'echo winch-ok >> /home/m25-jobs.txt' WINCH\n");next();
                }else if(m25Stage==9 && stageTicks>200){
                    devices.PushInput({HostInput::Kind::PointerMove,0,1232,500,false});devices.PushInput({HostInput::Kind::PointerButton,1,1232,500,true});next();
                }else if(m25Stage==10 && output.find("wayland: resize started")!=std::string::npos){devices.PushInput({HostInput::Kind::PointerMove,0,1180,500,false});next();
                }else if(m25Stage==11 && output.find("wayland: Foot buffer 628x264")!=std::string::npos){devices.PushInput({HostInput::Kind::PointerButton,2,1180,500,false});next();
                }else if(m25Stage==12 && stageTicks>100){
                    click(800,470);type("echo edit-oops");for(int i=0;i<4;++i){key(8,true);key(8,false);}type("ok > /home/m25-edit.txt\necho history-ok >> /home/m25-edit.txt\n");next();
                }else if(m25Stage==13 && stageTicks>100){key(38,true);key(38,false);key(13,true);key(13,false);next();
                }else if(m25Stage==14 && stageTicks>100){type("echo complete-ok >> /home/m25-edi");key(9,true);key(9,false);key(13,true);key(13,false);next();
                }else if(m25Stage==15 && stageTicks>200){
                    const auto state=devices.lifecycle.State();lifecycle=lifecycle && state.resumes==1 && output.find("lifecycle: role=32 resumed="+std::to_string(token))!=std::string::npos;resized=true;
                    std::uint64_t generation=0;std::vector<std::uint32_t> pixels;if(devices.Snapshot(generation,pixels)){
                        FILE* file=nullptr;if(!_wfopen_s(&file,argv[6],L"wb") && file){capture=std::fwrite(pixels.data(),4,pixels.size(),file)==pixels.size();std::fclose(file);}
                    }ctrl('D');next();
                }else if(m25Stage==16 && output.find("session: reaped foot status=0")!=std::string::npos){click(335,145);next();
                }else if(m25Stage==17){
                    const auto first=output.find("wayland: mapped moco.foot");
                    if(first!=std::string::npos && output.find("wayland: mapped moco.foot",first+1)!=std::string::npos && stageTicks>150){click(800,470);type("echo m25-reopened >> /home/m25-jobs.txt\n");next();}
                }else if(m25Stage==18 && stageTicks>200){click(245,170);next();}
                if(tick==17900){std::printf("M25 driver timeout stage=%u fg=%u shell=%u stopped=%u\n",m25Stage,foreground.load(),shellPid,stoppedPid.load());click(245,170);}
                std::this_thread::sleep_for(std::chrono::milliseconds(5));continue;
            }
            if(mappedTicks==100){click(800,470);type(scripted?"before\n":"echo input-before=interactive-before > /home/foot-input.txt\n");}
            if(mappedTicks==250){devices.PushInput({HostInput::Kind::PointerMove,0,1232,500,false});devices.PushInput({HostInput::Kind::PointerButton,1,1232,500,true});}
            if(mappedTicks==350)devices.PushInput({HostInput::Kind::PointerMove,0,1180,500,false});
            if(mappedTicks==450)devices.PushInput({HostInput::Kind::PointerButton,2,1180,500,false});
            if(mappedTicks==600){
                token=devices.SuspendSession();
                const bool paused=devices.lifecycle.Wait(token,8000);const auto state=devices.lifecycle.State();
                lifecycle=paused && state.required==63 && state.acknowledged==63 && !state.error && state.boots==1;
                devices.ResumeSession();
            }
            if(mappedTicks==700)click(335,145); // LAUNCH of an existing client must focus it.
            if(mappedTicks==750){click(800,470);type(scripted?"after\n":"echo input-after=interactive-after >> /home/foot-input.txt\n");}
            if(mappedTicks==1000){
                const auto state=devices.lifecycle.State();
                lifecycle=lifecycle && state.resumes==1 && output.find("lifecycle: role=32 resumed="+std::to_string(token))!=std::string::npos;
                resized=output.find("wayland: resize started")!=std::string::npos && output.find("wayland: Foot buffer 628x264")!=std::string::npos;
                std::vector<std::uint32_t> pixels;std::uint64_t generation=0;
                if(devices.Snapshot(generation,pixels) && pixels.size()==1280*720){
                    const auto file=CreateFileFromAppW(argv[6],GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
                    if(file!=INVALID_HANDLE_VALUE){DWORD written=0;const auto size=static_cast<DWORD>(pixels.size()*4);capture=WriteFile(file,pixels.data(),size,&written,nullptr) && written==size;FlushFileBuffers(file);CloseHandle(file);}
                }
                click(245,170);
            }
            if((!mapped && output.find("session: reaped foot")!=std::string::npos) || tick==17900)click(245,170);
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        if(!done.load())devices.PushInput({HostInput::Kind::Key,27,0,0,true});
    });
    const auto result=RunLinuxSession(devices,argv[2],nullptr,nullptr,&busybox,&interpreter,&bundle);
    done.store(true);driver.join();if(m25 || m26)diagnostics::SetCallback({});output+=devices.TakeConsoleOutput();std::fwrite(output.data(),1,output.size(),stdout);
    std::printf("FOOT status=%lld; exit=%u; mapped=%u; capture=%u; lifecycle=%u; resized=%u; signal=%u; fault=%x; unmount=%lld; sync=%lld; flush=%lld\n",static_cast<long long>(result.status),result.terminalExit,unsigned(mapped),unsigned(capture),unsigned(lifecycle),unsigned(resized),result.terminalSignal,result.terminalFaultCode,static_cast<long long>(result.unmount),static_cast<long long>(result.diskSync),static_cast<long long>(result.diskFlush));
    return result.status || result.terminalExit || !mapped || !capture || !lifecycle || !resized?1:0;
}
