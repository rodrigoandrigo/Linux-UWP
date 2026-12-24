/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "../user/session_lifecycle.h"
#include "../user/user_devices.h"
#include <cstdio>
#include <cstdlib>
#include <thread>
#include <future>
#define CHECK(x) do {if(!(x)){std::fprintf(stderr,"FAIL lifecycle line %d: %s\n",__LINE__,#x);std::exit(1);}}while(0)
void TestLifecycle() {
    using namespace moco::uwp;SessionLifecycle c;CHECK(c.Request()==0 && c.Wait(0,0));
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
