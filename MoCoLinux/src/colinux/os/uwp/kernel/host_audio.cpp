/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "host_audio.h"
#include "../user/diagnostic_log.h"
#include <Windows.h>
#include <xaudio2.h>
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <future>
#include <thread>
#include <vector>
#pragma comment(lib,"xaudio2.lib")
namespace moco { namespace uwp { namespace kernel {
struct HostPcm::Impl final : IXAudio2VoiceCallback, IXAudio2EngineCallback {
    struct Packet {std::vector<unsigned char> bytes;std::atomic<bool> done{false};};
    std::deque<std::unique_ptr<Packet>> packets;
    std::vector<unsigned char> pending;
    std::mutex mutex;std::condition_variable wake;
    std::deque<std::function<void()>> commands;
    bool quit=false;std::thread worker;
    IXAudio2* engine=nullptr;IXAudio2MasteringVoice* master=nullptr;IXAudio2SourceVoice* voice=nullptr;
    std::atomic<HRESULT> failure{S_OK};
    unsigned rate=8000,channels=1,bits=8,fragment=4096,fragments=8;
    std::uint64_t submitted=0,lastBlocks=0;
    bool trigger=true,paused=false;
    HRESULT initialized=E_FAIL;
    Impl() {
        worker=std::thread([this] {
            const auto com=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
            initialized=FAILED(com)?com:XAudio2Create(&engine);
            if(SUCCEEDED(initialized))initialized=engine->RegisterForCallbacks(this);
            if(SUCCEEDED(initialized))initialized=engine->CreateMasteringVoice(&master);
            if(SUCCEEDED(initialized))initialized=Format();
            for(;;) {
                std::function<void()> command;
                {std::unique_lock<std::mutex> lock(mutex);wake.wait(lock,[&]{return quit || !commands.empty();});
                 if(quit && commands.empty())break;command=std::move(commands.front());commands.pop_front();}
                command();Reap();
            }
            if(voice)voice->DestroyVoice();packets.clear();
            if(master)master->DestroyVoice();
            if(engine){engine->UnregisterForCallbacks(this);engine->Release();}
            if(SUCCEEDED(com))CoUninitialize();
        });
    }
    ~Impl() {{std::lock_guard<std::mutex> lock(mutex);quit=true;}wake.notify_one();worker.join();}
    std::int64_t Run(std::function<std::int64_t()> action) {
        auto task=std::make_shared<std::packaged_task<std::int64_t()>>(std::move(action));auto result=task->get_future();
        {std::lock_guard<std::mutex> lock(mutex);commands.emplace_back([task]{(*task)();});}wake.notify_one();return result.get();
    }
    unsigned Align()const{return channels*bits/8;}
    std::uint64_t Played() {XAUDIO2_VOICE_STATE state{};if(voice)voice->GetState(&state);return state.SamplesPlayed*Align();}
    std::uint64_t Queued(){return submitted-(std::min)(submitted,Played());}
    void Reap(){for(auto it=packets.begin();it!=packets.end();)if((*it)->done.load(std::memory_order_acquire))it=packets.erase(it);else ++it;}
    bool Failed()const{return FAILED(initialized) || FAILED(failure.load());}
    HRESULT Start() {
        // PREPARED ALSA streams may receive thousands of one-frame writes
        // before their start threshold. Coalesce these bytes before exposing
        // immutable storage to XAudio2, whose queue is limited to 64 buffers.
        if(!pending.empty()) {
            auto packet=std::make_unique<Packet>();packet->bytes=std::move(pending);
            XAUDIO2_BUFFER buffer{};buffer.AudioBytes=static_cast<UINT32>(packet->bytes.size());buffer.pAudioData=packet->bytes.data();buffer.pContext=packet.get();
            const auto status=voice->SubmitSourceBuffer(&buffer);if(FAILED(status)){pending=std::move(packet->bytes);return status;}
            packets.push_back(std::move(packet));
        }
        return voice->Start();
    }
    HRESULT Format() {
        if(voice){voice->DestroyVoice();voice=nullptr;}packets.clear();pending.clear();submitted=lastBlocks=0;
        WAVEFORMATEX format{};format.wFormatTag=WAVE_FORMAT_PCM;format.nChannels=static_cast<WORD>(channels);
        format.nSamplesPerSec=rate;format.wBitsPerSample=static_cast<WORD>(bits);format.nBlockAlign=static_cast<WORD>(Align());format.nAvgBytesPerSec=rate*Align();
        auto status=engine->CreateSourceVoice(&voice,&format,0,2.0f,this);
        if(SUCCEEDED(status) && trigger)status=voice->Start();return status;
    }
    void STDMETHODCALLTYPE OnVoiceProcessingPassStart(UINT32) override {}
    void STDMETHODCALLTYPE OnVoiceProcessingPassEnd() override {}
    void STDMETHODCALLTYPE OnStreamEnd() override {}
    void STDMETHODCALLTYPE OnBufferStart(void*) override {}
    void STDMETHODCALLTYPE OnBufferEnd(void* context) override {static_cast<Packet*>(context)->done.store(true,std::memory_order_release);}
    void STDMETHODCALLTYPE OnLoopEnd(void*) override {}
    void STDMETHODCALLTYPE OnVoiceError(void*,HRESULT error) override {failure.store(error);}
    void STDMETHODCALLTYPE OnProcessingPassStart() override {}
    void STDMETHODCALLTYPE OnProcessingPassEnd() override {}
    void STDMETHODCALLTYPE OnCriticalError(HRESULT error) override {failure.store(error);}
};
HostPcm::HostPcm():impl_(new Impl){}
HostPcm::~HostPcm() {
    const auto played=impl_->Run([&]()->std::int64_t{return static_cast<std::int64_t>(impl_->Played());});
    diagnostics::Emit("audio","PCM playback closed; consumed="+std::to_string(played)+"; queued buffers dropped on last close");
}
HostPcm::Snapshot HostPcm::Inspect() {
    Snapshot result;impl_->Run([&]()->std::int64_t{auto& p=*impl_;p.Reap();result.submitted=p.submitted;result.played=(std::min)(p.submitted,p.Played());result.queued=p.submitted-result.played;
        result.available=p.packets.size()>=64?0:p.fragment*p.fragments-result.queued;result.failed=p.Failed();result.suspended=p.paused;return 0;});return result;
}
std::int64_t HostPcm::Configure(unsigned rate,unsigned channels,unsigned bits,unsigned capacity) {
    if(rate<capabilities::RateMin || rate>capabilities::RateMax || channels<capabilities::ChannelsMin || channels>capabilities::ChannelsMax || (bits!=8 && bits!=16) || capacity<64 || capacity>262144 || capacity%(channels*bits/8))return -22;
    return impl_->Run([&]()->std::int64_t{auto& p=*impl_;if(p.Failed())return -5;
        p.rate=rate;p.channels=channels;p.bits=bits;p.fragment=capacity;p.fragments=1;p.trigger=false;
        const auto status=p.Format();if(FAILED(status)){p.failure.store(status);return -5;}return 0;});
}
std::shared_ptr<HostPcm> HostPcm::Create(const std::shared_ptr<AudioSession>& session,std::int64_t& error) {
    auto stream=std::shared_ptr<HostPcm>(new HostPcm);
    const auto status=stream->impl_->Run([&]()->std::int64_t{return stream->impl_->initialized;});
    diagnostics::Emit("audio","XAudio2 initialize; HRESULT="+std::to_string(status));
    if(FAILED(static_cast<HRESULT>(status))){error=-19;return {};}
    if(!session->Attach(stream)){error=-16;return {};}error=0;return stream;
}
void HostPcm::Suspend(bool paused) {
    impl_->Run([&]()->std::int64_t{auto& p=*impl_;if(p.paused==paused)return 0;p.paused=paused;
        if(p.engine){if(paused)p.engine->StopEngine();else {const auto status=p.engine->StartEngine();if(FAILED(status))p.failure.store(status);}}return 0;});
}
bool HostPcm::Drained(){return impl_->Run([&]()->std::int64_t{return impl_->Failed() || impl_->Queued()==0;})!=0;}
std::uint32_t HostPcm::Poll(std::uint32_t events) {
    return static_cast<std::uint32_t>(impl_->Run([&]()->std::int64_t{auto& p=*impl_;p.Reap();if(p.Failed())return 8;
        return p.Queued()<p.fragment*p.fragments && p.packets.size()<64?(events&0x104):0;}));
}
std::int64_t HostPcm::Write(const unsigned char* bytes,std::size_t size) {
    return impl_->Run([&]()->std::int64_t {auto& p=*impl_;if(p.Failed())return -5;if(!size)return 0;if(size%p.Align())return -22;p.Reap();
        const auto available=p.fragment*p.fragments-p.Queued();const auto count=(std::min)(std::uint64_t(size),available)/p.Align()*p.Align();
        if(!count || p.packets.size()>=64)return -11;
        if(!p.trigger && p.packets.empty()){p.pending.insert(p.pending.end(),bytes,bytes+static_cast<std::size_t>(count));p.submitted+=count;return static_cast<std::int64_t>(count);}
        auto packet=std::make_unique<Impl::Packet>();packet->bytes.assign(bytes,bytes+static_cast<std::size_t>(count));
        XAUDIO2_BUFFER buffer{};buffer.AudioBytes=static_cast<UINT32>(count);buffer.pAudioData=packet->bytes.data();buffer.pContext=packet.get();
        const auto status=p.voice->SubmitSourceBuffer(&buffer);if(FAILED(status)){p.failure.store(status);return -5;}
        p.submitted+=count;p.packets.push_back(std::move(packet));return static_cast<std::int64_t>(count);
    });
}
std::int64_t HostPcm::Control(std::uint32_t command,void* output) {
    return impl_->Run([&]()->std::int64_t {auto& p=*impl_;if(p.Failed())return -5;p.Reap();
        auto& value=*static_cast<int*>(output);
        switch(command) {
        case 0x5000: {const auto status=p.Format();if(FAILED(status)){p.failure.store(status);return -5;}return 0;}
        case 0x5001:case 0x5008:
            if(!p.trigger){if(FAILED(p.Start()))return -5;p.trigger=true;}
            return command==0x5001 && p.Queued()?-11:0;
        case 0xc0045002:case 0xc0045003:case 0xc0045005:case 0xc0045006: {
            auto rate=p.rate,channels=p.channels,bits=p.bits;
            if(command==0xc0045002 && value){if(value<static_cast<int>(capabilities::RateMin) || value>static_cast<int>(capabilities::RateMax))return -22;rate=static_cast<unsigned>(value);}
            if(command==0xc0045003){if(value<0 || value>1)return -22;channels=static_cast<unsigned>(value+1);}
            if(command==0xc0045006 && value){if(value<1 || value>2)return -22;channels=static_cast<unsigned>(value);}
            if(command==0xc0045005 && value){if(value!=8 && value!=16)return -22;bits=value==16?16:8;}
            if(rate!=p.rate || channels!=p.channels || bits!=p.bits) {
                if(p.Queued())return -16;p.rate=rate;p.channels=channels;p.bits=bits;
                const auto status=p.Format();if(FAILED(status)){p.failure.store(status);return -5;}
            }
            value=command==0xc0045002?static_cast<int>(p.rate):command==0xc0045003?static_cast<int>(p.channels-1):command==0xc0045006?static_cast<int>(p.channels):p.bits==16?16:8;return 0;
        }
        case 0xc0045004:value=static_cast<int>(p.fragment);return 0;
        case 0x80045002:value=static_cast<int>(p.rate);return 0;
        case 0x80045005:value=static_cast<int>(p.bits);return 0;
        case 0x80045006:value=static_cast<int>(p.channels);return 0;
        case 0xc004500a: {
            if(p.Queued())return -16;const auto shift=static_cast<unsigned>(value)&0xffffU,count=static_cast<unsigned>(value)>>16;
            if(shift<6 || shift>14 || count<2 || count>16)return -22;p.fragment=1u<<shift;p.fragments=count;p.lastBlocks=p.Played()/p.fragment;return 0;
        }
        case 0x8004500b:value=8|16;return 0;
        case 0x8010500c: {auto* info=static_cast<int*>(output);const auto free=p.packets.size()>=64?0:static_cast<int>(p.fragment*p.fragments-p.Queued());info[0]=free/static_cast<int>(p.fragment);info[1]=static_cast<int>(p.fragments);info[2]=static_cast<int>(p.fragment);info[3]=free;return 0;}
        case 0x500e:nonblocking=true;return 0;
        case 0x8004500f:value=0x1000|0x4000;return 0; // trigger + independent streams, no mmap/capture
        case 0x80045010:value=p.trigger?2:0;return 0;
        case 0x40045010:if(value&~2)return -22;if(value&2){if(FAILED(p.Start()))return -5;}else if(FAILED(p.voice->Stop()))return -5;p.trigger=(value&2)!=0;return 0;
        case 0x800c5012: {auto* info=static_cast<int*>(output);const auto played=p.Played();info[0]=static_cast<int>(static_cast<std::uint32_t>(played));info[1]=static_cast<int>(played/p.fragment-p.lastBlocks);info[2]=static_cast<int>(played%(p.fragment*p.fragments));p.lastBlocks=played/p.fragment;return 0;}
        case 0x80045017:value=static_cast<int>(p.Queued());return 0;
        case 0x80044d76:value=0x030802;return 0;
        default:return -25;
        }
    });
}
} } }
