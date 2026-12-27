/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include "host_audio.h"
#include "alsa_abi.h"
namespace moco { namespace uwp { namespace kernel {
class AlsaPcm final {
public:
    explicit AlsaPcm(std::shared_ptr<HostPcm> pcm,std::shared_ptr<AudioSession> session={}):pcm_(std::move(pcm)),session_(std::move(session)){}
    bool IsControl()const{return !pcm_;}
    unsigned FrameBytes()const{return channels_*bits_/8;}
    std::int64_t Write(const unsigned char*,std::size_t,alsa::Time);
    std::int64_t Control(std::uint32_t,void*,alsa::Time);
    std::uint32_t Poll(std::uint32_t);
    bool Drained();
    bool nonblocking=false;
    int Clock()const{return sw_.tstamp_type?1:0;}
private:
    std::shared_ptr<HostPcm> pcm_;
    std::shared_ptr<AudioSession> session_;
    int state_=0;
    unsigned channels_=2,bits_=16,rate_=48000,period_=1024,buffer_=8192;
    alsa::SwParams sw_{};
    alsa::Time trigger_{};
    HostPcm::Snapshot Update();
    std::int64_t Refine(alsa::HwParams&,bool);
};
} } }
