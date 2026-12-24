/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "../user/session_lifecycle.h"
#include "../user/user_devices.h"
#include "../user/lifecycle_acceptance.h"
#include "../user/diagnostic_files.h"
#include "../user/dashboard_collection.h"
#include "../user/console_session.h"
#include "../user/console_commands.h"
#include "../user/pointer_boundary.h"
#include "../user/programs/session_checkpoint.h"
#include "../user/native_task_limits.h"
#include "../user/native_process_state.h"
#include <cstdio>
#include <cstdlib>
#include <thread>
#include <future>
#define CHECK(x) do {if(!(x)){std::fprintf(stderr,"FAIL lifecycle line %d: %s\n",__LINE__,#x);std::exit(1);}}while(0)
void TestLifecycle() {
    {
        using namespace moco::uwp;
        CHECK(NativeTaskLimit==64 && NativeSnapshotFits(0,NativeSnapshotBudget));
        CHECK(!NativeSnapshotFits(NativeSnapshotBudget,1) && !NativeSnapshotFits(UINT64_MAX,1));
        CHECK(!NativeSnapshotFits(1,UINT64_MAX) && NativeSnapshotFits(NativeSnapshotBudget-1,1));
        NativeProcessState signals;signals.QueueSignal(10,101,7,0);signals.QueueSignal(10,202,8,-6);
        CHECK(signals.PendingInfo(10).pid==101 && signals.PendingInfo(10).uid==7);
        signals.ConsumeSignal(NativeProcessState::Bit(10));signals.QueueSignal(10,202,8,-6);
        CHECK(signals.PendingInfo(10).pid==202 && signals.PendingInfo(10).code==-6);
        std::puts("PASS: M10 64-task capacity, snapshot admission overflow/bounds and standard-signal metadata coalescing");
    }
    {
        editor_checkpoint value{};unsigned mask=99;
        CHECK(!editor_checkpoint_parse("MOCO_EDITOR_V1\n/home/Documents/note.txt\n1 32 32 1\n","/home",&value));
        CHECK(value.dirty==1 && value.length==32 && value.cursor==32 && value.generation==1);
        CHECK(!editor_checkpoint_parse("MOCO_EDITOR_V1\n/home/note\n18446744073709551615 0 0 0\n","/home",&value));
        for(const char* bad:{"MOCO_EDITOR_V1\n/home/note\n0 32 32 1\n","MOCO_EDITOR_V1\n/home/note\n1 16385 0 1\n","MOCO_EDITOR_V1\n/home/note\n1 31 32 1\n","MOCO_EDITOR_V1\n/home/note\n1 32 32 2\n","MOCO_EDITOR_V1\n/home/note\n1 32 32 1","MOCO_EDITOR_V1\n/home/note\n1 32 32 1\nextra","MOCO_EDITOR_V1\n/home/note\n1 4294967328 0 1\n","MOCO_EDITOR_V1\n/home/note\n18446744073709551616 0 0 0\n","MOCO_EDITOR_V1\n/home/note\n1 -0 0 0\n","MOCO_EDITOR_V1\n/home/../outside\n1 32 32 1\n","MOCO_EDITOR_V1\n/other/note\n1 32 32 1\n"})CHECK(editor_checkpoint_parse(bad,"/home",&value));
        CHECK(!session_checkpoint_parse("MOCO_SESSION_V1\n7\n",&mask) && mask==7);
        CHECK(!session_checkpoint_parse("MOCO_SESSION_V1\n0\n",&mask) && mask==0);
        for(const char* bad:{"MOCO_SESSION_V1\n8\n","MOCO_SESSION_V1\n4294967296\n","MOCO_SESSION_V1\n-0\n","MOCO_SESSION_V1\n7","MOCO_SESSION_V1\n7\nextra","MOCO_SESSION_V1\n\n"})CHECK(session_checkpoint_parse(bad,&mask));
        std::puts("PASS: M9.5 strict checkpoint parsing, closed-app mask, bounds, truncation, overflow and document path isolation");
    }
    using namespace moco::uwp;SessionLifecycle c;CHECK(c.Request()==0 && c.Wait(0,0));
    {
        std::string json;LifecycleAcceptance functional("m94","Windows.Xbox",false,[&](const std::string& value){json=value;return true;});
        functional.BeginFunctional();CHECK(!functional.CancelWait());
        CHECK(functional.FunctionalStep("console-utf8") && functional.FunctionalStep("desktop-opened") && functional.FunctionalStep("pty-utf8") && functional.FunctionalStep("mouse-focus"));
        SessionLifecycle::Snapshot running;running.active=true;running.phase=SessionLifecycle::Phase::Running;running.registered=31;running.boots=1;
        functional.Arm({{1,2,3,4,5}},running);CHECK(functional.State().armed && functional.CancelWait());
        CHECK(functional.State().cancelled && functional.State().complete && !functional.State().passed && !functional.CancelWait());
        CHECK(json.find("\"hardwarePassed\":false")!=std::string::npos && json.find("\"cancelled\":true")!=std::string::npos);
        LifecycleAcceptance invalid("invalid","Windows.Xbox",false,[](const std::string&){return true;});invalid.BeginFunctional();CHECK(!invalid.FunctionalStep("mouse-focus") && !invalid.State().passed);
        LifecycleAcceptance incomplete("incomplete","Windows.Xbox",false,[](const std::string&){return true;});incomplete.BeginFunctional();incomplete.Arm({{1,2,3,4,5}},running);CHECK(!incomplete.State().armed && !incomplete.State().passed);
        UserDevices devices;ConsoleSession session;session.Observe("linux$ ");CHECK(OpenConsoleDesktop(devices,session) && !OpenConsoleDesktop(devices,session));
        CHECK(!SubmitConsole(devices,session,std::string(256,'x')+'\n'));
        PointerBoundary pointer;int x=0,y=0;bool lost=false;
        CHECK(pointer.Map(1000,1000,500,500,x,y,lost) && !lost);
        CHECK(!pointer.Map(1000,1000,500,5,x,y,lost) && lost);
        CHECK(!pointer.Map(1000,1000,500,5,x,y,lost) && !lost);
        CHECK(pointer.Map(1000,1000,500,500,x,y,lost));pointer.Reset();
        CHECK(!pointer.Map(1000,1000,-1,500,x,y,lost) && !lost);
        std::puts("PASS: M9.4 ordered functional stages, incomplete-stage rejection, cancellation never approves suspend, shared console/desktop route, pointer exit and letterbox rejection");
    }
    {
        const std::string input=u8"a\u00e7\u00e3o \u00f5 \u00e7 \u00e3 \U0001f642";
        const std::wstring expected=L"a\u00e7\u00e3o \u00f5 \u00e7 \u00e3 \xd83d\xde42";
        for(std::size_t split=0;split<=input.size();++split) {Utf8Stream decoder;auto text=decoder.Feed(input.substr(0,split));text+=decoder.Feed(input.substr(split));CHECK(text==expected);}
        Utf8Stream bytes;std::wstring text;for(char ch:input)text+=bytes.Feed(std::string(1,ch));CHECK(text==expected);
        Utf8Stream malformed;CHECK(malformed.Feed("\xc0\xaf")==L"\xfffd\xfffd");
        ConsoleSession console;CHECK(!console.CanOpenDesktop());console.Observe("lin");console.Observe("ux$ ");CHECK(console.CanOpenDesktop());
        console.Submitted("echo response\n");console.Observe("echo response\nresponse\nlinux$ ");CHECK(console.CanOpenDesktop());
        console.Submitted("session\n");console.Observe("session\n");CHECK(console.requested && !console.CanOpenDesktop());
        console.Observe("client-files: frame callback OK\n");CHECK(console.desktop && !console.CanOpenDesktop());
        console.Observe("wayland: status=0\nlinux$ ");CHECK(console.CanOpenDesktop() && !console.desktop);
        std::puts("PASS: M9.3 UTF-8 at every byte boundary, Portuguese and supplementary characters, malformed input, console replies and desktop command routing");
    }
    {
        std::string state,json;ProcessDiagnostics trace(90,"dashboard-A",100,"",[&](const std::string& s,const std::string& j){state=s;json=j;return true;});
        CHECK(!trace.PrepareDashboard());trace.Acceptance("armed",false);CHECK(trace.PrepareDashboard() && !trace.PrepareDashboard());
        const auto departure=state;
        trace.Step("window.visibility","visible=0");trace.Step("window.visibility","visible=1");trace.ConfirmDashboardReturn();
        CHECK(trace.DashboardStatus()=="same-process-visibility-only" && !trace.State().current.verified);
        auto paused=SessionLifecycle::Snapshot{};paused.active=true;paused.phase=SessionLifecycle::Phase::Paused;paused.generation=1;
        trace.Checkpoint(paused);trace.Step("resume.hook.enter");trace.ConfirmDashboardReturn();CHECK(trace.DashboardStatus()=="same-process-resume-observed");
        ProcessDiagnostics restarted(90,"dashboard-B",200,departure,[](const std::string&,const std::string&){return true;});
        restarted.ConfirmDashboardReturn();CHECK(restarted.DashboardStatus()=="new-process-after-dashboard-request" && !restarted.State().current.verified);
        CHECK(ProcessDiagnostics::Parse("MOCO_M92_STATE_V1\n1 legacy 1 0 0 0 0 process.start -\n").pid==1);
        wchar_t folder[MAX_PATH]{},base[MAX_PATH]{};CHECK(GetTempPathW(MAX_PATH,folder) && GetTempFileNameW(folder,L"m93",0,base) && DeleteFileW(base));
        const std::wstring local=base,target=local+L"\\snapshot";CHECK(CreateDirectoryW(local.c_str(),nullptr));
        CHECK(diagnostics::WriteAtomic(local+L"\\m9-continuity.json",json) && diagnostics::WriteAtomic(local+L"\\linux-runtime.jsonl","before\n"));
        CHECK(diagnostics::WriteAtomic(local+L"\\private.pfx","excluded"));
        CHECK(diagnostics::WriteAtomic(local+L"\\m9-recovery.json","recovery") && diagnostics::WriteAtomic(local+L"\\m95-framebuffer.bgra","pixels"));
        CHECK(CollectDashboard(local,target,trace));std::string copy;
        CHECK(diagnostics::ReadBounded(target+L"\\m9-continuity.json",copy,65536) && copy==json);
        CHECK(GetFileAttributesW((target+L"\\private.pfx").c_str())==INVALID_FILE_ATTRIBUTES);
        CHECK(diagnostics::ReadBounded(target+L"\\m9-recovery.json",copy,65536) && copy=="recovery");
        CHECK(diagnostics::ReadBounded(target+L"\\m95-framebuffer.bgra",copy,65536) && copy=="pixels");
        for(const auto* name:{L"m9-continuity.json",L"linux-runtime.jsonl",L"m9-recovery.json",L"m95-framebuffer.bgra"}) {CHECK(DeleteFileW((target+L"\\"+name).c_str()));CHECK(DeleteFileW((local+L"\\"+name).c_str()));}
        CHECK(DeleteFileW((target+L"\\collection.json").c_str()) && DeleteFileW((local+L"\\private.pfx").c_str()));
        auto removeDirectory=[](const std::wstring& path) {for(unsigned i=0;i<100;++i) {if(RemoveDirectoryW(path.c_str()))return true;std::this_thread::sleep_for(std::chrono::milliseconds(10));}return false;};
        CHECK(removeDirectory(target) && removeDirectory(local));
        std::puts("PASS: M9.3 dashboard markers, visibility-only versus real resume, fresh process/PID reuse, V1 state compatibility and evidence snapshot without private files");
    }
    {
        std::string saved,json;auto store=[&](const std::string& state,const std::string& value){saved=state;json=value;return true;};
        ProcessDiagnostics trace(42,"run-A",100,"",store);trace.Correlate("nonce-A");
        auto paused=SessionLifecycle::Snapshot{};paused.active=true;paused.phase=SessionLifecycle::Phase::Paused;paused.generation=1;paused.required=paused.acknowledged=31;
        trace.Checkpoint(paused);const auto pending=saved;
        CHECK(!trace.State().current.resumeEntered && json.find("\"sameProcessResume\":false")!=std::string::npos);
        ProcessDiagnostics restarted(42,"run-B",200,pending,[](const std::string&,const std::string&){return true;});
        CHECK(restarted.State().previousOutcome=="process-restarted-before-resume" && !restarted.State().current.checkpoint);
        trace.Step("window.visibility","visible=1");CHECK(!trace.State().current.resumeEntered);
        trace.Step("resume.hook.enter");trace.Watchdog();CHECK(json.find("resume.watchdog")!=std::string::npos);
        ProcessDiagnostics interrupted(43,"run-C",300,saved,[](const std::string&,const std::string&){return true;});
        CHECK(interrupted.State().previousOutcome=="process-restarted-during-resume");
        trace.Step("scheduler.awake");trace.Step("graphics.validate.exit");trace.Step("resume.hook.exit");trace.Presented();trace.Acceptance("passed",true);
        CHECK(trace.State().current.verified && trace.State().schedulerAwake && trace.State().presentObserved);
        const auto complete=saved;ProcessDiagnostics after(44,"run-D",400,complete,[](const std::string&,const std::string&){return true;});
        CHECK(after.State().previousOutcome=="previous-session-verified" && !after.State().current.verified);
        CHECK(!ProcessDiagnostics::Parse("invalid").pid && !ProcessDiagnostics::Parse(pending+"trailing").pid);
        ProcessDiagnostics failed(45,"run-E",500,"",[](const std::string&,const std::string&){return false;});CHECK(!failed.State().storageHealthy);
        std::thread a([&]{for(unsigned i=0;i<60;++i)trace.Step("test.worker.a");});
        std::thread b([&]{for(unsigned i=0;i<60;++i)trace.Step("test.worker.b");});a.join();b.join();
        CHECK(trace.State().storageHealthy && ProcessDiagnostics::Parse(saved).verified);
        wchar_t folder[MAX_PATH]{},base[MAX_PATH]{};CHECK(GetTempPathW(MAX_PATH,folder) && GetTempFileNameW(folder,L"m92",0,base));
        const std::wstring file=base,archive=file+L".archive";std::string bytes;
        CHECK(diagnostics::WriteAtomic(file,"before") && diagnostics::Archive(file,archive));
        CHECK(diagnostics::WriteAtomic(file,"after") && diagnostics::ReadBounded(archive,bytes) && bytes=="before");
        CHECK(!diagnostics::Archive(file,archive) && diagnostics::ReadBounded(archive,bytes) && bytes=="before");
        CHECK(!diagnostics::ReadBounded(file,bytes,1));
        CHECK(DeleteFileW(file.c_str()) && DeleteFileW(archive.c_str()));
        CHECK(DeleteFileW((archive+L".tmp").c_str()));
        CHECK(diagnostics::Archive(file,archive));
        std::puts("PASS: M9.2 process identity/PID reuse, same-process resume, restart before/during resume, watchdog, storage failures, bounded concurrent events and atomic evidence archives");
    }
    {
        SessionLifecycle::Snapshot running;running.active=true;running.phase=SessionLifecycle::Phase::Running;running.registered=31;running.boots=1;
        auto paused=running;paused.phase=SessionLifecycle::Phase::Paused;paused.generation=1;paused.required=paused.acknowledged=31;paused.pauses=1;
        auto resumed=paused;resumed.phase=SessionLifecycle::Phase::Running;resumed.resumed=1;resumed.resumes=1;
        const std::array<unsigned,5> pids{{1001,1003,1004,1005,1002}};
        for(unsigned scenario=0;scenario<17;++scenario) {
            std::string json;LifecycleAcceptance acceptance("test-nonce","Windows.Xbox",false,[&](const std::string& value){json=value;return scenario!=16;});
            auto ready=running;if(scenario==1) ready.active=false;if(scenario==2) ready.registered=15;
            if(scenario!=3) acceptance.Arm(pids,ready);
            acceptance.Suspending(scenario==4?0:1,paused);
            auto checkpoint=paused;
            if(scenario==5) checkpoint.acknowledged=15;
            if(scenario==6) checkpoint.phase=SessionLifecycle::Phase::Failed;
            if(scenario==7) checkpoint.generation=2;
            if(scenario==8) checkpoint.error=-5;
            if(scenario!=9) acceptance.Checkpoint(1,checkpoint,10);
            auto returning=resumed;if(scenario==10) returning.boots=2;
            if(scenario!=11) acceptance.Resuming(returning);
            acceptance.Verify(scenario!=12,scenario!=13,scenario!=14,scenario==15?10:11,resumed);
            CHECK(acceptance.State().complete && acceptance.State().passed==(scenario==0));
            CHECK(json.find("\"hardwarePassed\":false")!=std::string::npos);
        }
        std::string json;LifecycleAcceptance interrupted("interrupted","Windows.Xbox",true,[&](const std::string& value){json=value;return true;});
        interrupted.Arm(pids,running);CHECK(!interrupted.State().complete && json.find("\"passed\":false")!=std::string::npos);
        interrupted.Resuming(running);CHECK(interrupted.State().complete && !interrupted.State().passed);
        std::puts("PASS: M9.1 controlled acceptance, 17 evidence cases, premature resume, failed report writes and script/hardware distinction");
    }
    c.Begin();CHECK(c.Register(1,10) && c.Register(2,20));const auto first=c.Request();
    CHECK(!c.Ready() && !c.AcceptInput() && !c.Wait(first,1));CHECK(!c.Ack(1,10,first+1,0));
    CHECK(c.Ack(1,10,first,0));CHECK(!c.Ready());CHECK(c.Ack(2,20,first,0) && c.Ready());
    unsigned flushes=0;std::thread worker([&]{c.Service([&]{++flushes;return 0;});});
    CHECK(c.Wait(first,1000));CHECK(c.State().phase==SessionLifecycle::Phase::Paused && c.State().acknowledged==3);
    c.Resume();worker.join();CHECK(flushes==1 && c.State().pauses==1 && c.State().resumes==1 && c.State().boots==1 && c.AcceptInput());
    CHECK(!c.Ack(1,10,first,0));c.Unregister(20);const auto failed=c.Request();CHECK(c.Ack(1,10,failed,-5));CHECK(!c.Wait(failed,1) && !c.Ready());c.Resume(failed);
    const auto io=c.Request();CHECK(c.Ack(1,10,io,0));c.Service([]{return -5;});CHECK(!c.Wait(io,1) && c.State().error==-5);c.Resume(io);
    const auto race=c.Request();CHECK(c.Ack(1,10,race,0));
    std::promise<void> entered,release;auto released=release.get_future();
    std::thread late([&]{c.Service([&]{entered.set_value();released.wait();return 0;});});
    entered.get_future().wait();c.Resume(race);release.set_value();late.join();CHECK(!c.Wait(race,0) && c.State().pauses==1);
    const auto timed=c.Request();CHECK(!c.Wait(timed,1));c.Resume(timed);CHECK(!c.Ack(1,10,timed,0));c.End();
    UserDevices devices;devices.lifecycle.Begin();CHECK(devices.lifecycle.Register(1,10));
    CHECK(devices.FeedConsole("before\n"));
    devices.PushInput({HostInput::Kind::Key,16,0,0,true});const auto token=devices.SuspendSession();
    CHECK(!devices.FeedConsole("discarded\n"));
    CHECK(!devices.PushInput({HostInput::Kind::Key,'Q',0,0,true}));HostInput event{};
    CHECK(devices.PopInput(event) && event.kind==HostInput::Kind::FocusLost && !devices.PopInput(event));
    devices.ResumeSession();CHECK(devices.lifecycle.State().resumed==token && devices.PushInput({HostInput::Kind::Key,'A',0,0,true}));
    UserMmu memory;const auto address=memory.MapAnonymous(0,4096,3);CHECK(address>0 && devices.ConsoleRead(memory,address,32)==7);
    char input[7]{};CHECK(memory.CopyIn(input,address,7) && std::string(input,7)=="before\n");devices.lifecycle.End();
    std::puts("PASS: M9 lifecycle acknowledgements, pause/resume, timeout, stale/failed checkpoints, cancellation during flush, input reset and one boot");
}
