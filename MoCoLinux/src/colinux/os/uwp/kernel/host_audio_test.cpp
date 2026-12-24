/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "host_audio.h"
#include <chrono>
#include <cstdio>
#include <thread>
#include <vector>
#include <cstdlib>
using namespace moco::uwp;using namespace moco::uwp::kernel;
#define CHECK(x) do{if(!(x)){std::printf("audio FAIL line=%d: %s\n",__LINE__,#x);std::exit(90);}}while(0)
int main() {
    auto session=std::make_shared<AudioSession>();std::int64_t error=0;
    auto pcm=HostPcm::Create(session,error);if(!pcm){std::printf("audio renderer unavailable error=%lld\n",static_cast<long long>(error));return 4;}
    int value=16;CHECK(pcm->Control(0xc0045005,&value)==0 && value==16);
    value=48000;CHECK(pcm->Control(0xc0045002,&value)==0 && value==48000);
    value=2;CHECK(pcm->Control(0xc0045006,&value)==0 && value==2);
    value=0;CHECK(pcm->Control(0x40045010,&value)==0);
    // Every sample is signed PCM zero (silence). No volume/mute APIs are used.
    std::vector<unsigned char> silence(32768);
    CHECK(pcm->Write(silence.data(),silence.size())==32768);
    CHECK(!(pcm->Poll(4)&4));CHECK(pcm->Write(silence.data(),4)==-11);
    int info[4]{};CHECK(pcm->Control(0x8010500c,info)==0 && info[3]==0 && info[1]==8);
    session->Suspend(true);value=2;CHECK(pcm->Control(0x40045010,&value)==0);
    std::this_thread::sleep_for(std::chrono::milliseconds(100));value=0;CHECK(pcm->Control(0x80045017,&value)==0 && value==32768);
    session->Suspend(false);
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(5);
    while(!pcm->Drained() && std::chrono::steady_clock::now()<deadline)std::this_thread::sleep_for(std::chrono::milliseconds(5));
    CHECK(pcm->Drained());CHECK(pcm->Control(0x800c5012,info)==0 && info[0]==32768);
    CHECK(pcm->Poll(4)&4);std::printf("audio host suspend/resume consumed=%d PCM-bytes OK\n",info[0]);
    session->Suspend(true);auto second=HostPcm::Create(session,error);CHECK(second);
    value=16;CHECK(second->Control(0xc0045005,&value)==0);CHECK(second->Write(silence.data(),1024)==1024);
    std::this_thread::sleep_for(std::chrono::milliseconds(50));CHECK(second->Control(0x80045017,&value)==0 && value==1024);
    CHECK(second->Control(0x5000,&value)==0 && second->Drained());second.reset();session->Suspend(false);
    CHECK(pcm->Control(0x5000,&value)==0);value=0;CHECK(pcm->Control(0x800c5012,info)==0 && info[0]==0);
    std::vector<std::shared_ptr<HostPcm>> streams{pcm};
    for(unsigned i=1;i<8;++i){auto stream=HostPcm::Create(session,error);CHECK(stream);streams.push_back(stream);}
    CHECK(!HostPcm::Create(session,error) && error==-16);streams.clear();pcm.reset();
    CHECK(HostPcm::Create(session,error));std::puts("audio host bounded streams/reset/cleanup OK");return 0;
}
