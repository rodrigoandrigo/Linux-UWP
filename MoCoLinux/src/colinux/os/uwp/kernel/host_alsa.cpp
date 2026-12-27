/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "host_alsa.h"
#include <algorithm>
#include <cstring>
#include <limits>
namespace moco { namespace uwp { namespace kernel {
namespace {
constexpr std::uint32_t Io(unsigned dir,unsigned type,unsigned nr,unsigned size=0){return (dir<<30)|(size<<16)|(type<<8)|nr;}
template<std::size_t N,std::size_t M> void Text(char (&out)[N],const char (&in)[M]){static_assert(M<=N,"ALSA text bounds");std::memcpy(out,in,M);}
void Info(alsa::Info& info,unsigned available,unsigned subdevice=0){info={};info.subdevice=subdevice;info.subdevices_count=capabilities::AudioStreams;info.subdevices_avail=available;Text(info.id,capabilities::AudioId);Text(info.name,capabilities::PcmName);Text(info.subname,capabilities::PcmSubname);}
}
HostPcm::Snapshot AlsaPcm::Update() {
    const auto snapshot=pcm_->Inspect();
    if(snapshot.failed)state_=8;
    else if(state_==5 && !snapshot.queued)state_=1;
    else if(state_==3 && !snapshot.queued && !snapshot.suspended && sw_.stop_threshold<=buffer_)state_=4;
    return snapshot;
}
bool AlsaPcm::Drained(){if(!pcm_)return true;Update();return state_!=5;}
std::uint32_t AlsaPcm::Poll(std::uint32_t events) {
    if(!pcm_)return 0;const auto data=Update();if(state_==8 || state_==4)return 8;
    if(state_==0 || state_==1)return 8;
    return state_!=5 && data.available/FrameBytes()>=sw_.avail_min?(events&0x104):0;
}
std::int64_t AlsaPcm::Write(const unsigned char* data,std::size_t bytes,alsa::Time now) {
    if(!pcm_)return -9;Update();if(state_==8)return -5;if(state_==4)return -32;if(state_!=2 && state_!=3)return -77;
    const auto result=pcm_->Write(data,bytes);
    if(result>0 && state_==2 && pcm_->Inspect().queued/FrameBytes()>=sw_.start_threshold) {
        int on=2;const auto error=pcm_->Control(0x40045010,&on);if(error)return error;state_=3;trigger_=now;
    }
    return result;
}
std::int64_t AlsaPcm::Refine(alsa::HwParams& p,bool commit) {
    if(p.flags&~9U)return -95;
    const auto original=p;
    const std::uint32_t masks[]={1u<<3,(1u<<1)|(1u<<2),1};
    for(unsigned i=0;i<3;++i){p.masks[i].bits[0]&=masks[i];for(unsigned j=1;j<8;++j)p.masks[i].bits[j]=0;if(!p.masks[i].bits[0])return -22;}
    bool valid=true;
    auto range=[&](unsigned index,std::uint64_t lo,std::uint64_t hi) {
        auto& v=p.intervals[index-8];if(v.flags&8){valid=false;return;}
        const auto low=std::uint64_t(v.min)+((v.flags&1)?1:0),high=std::uint64_t(v.max)-((v.flags&2) && v.max?1:0);
        lo=(std::max)(lo,low);hi=(std::min)(hi,high);
        if(lo>hi || lo>UINT32_MAX){valid=false;return;}v={static_cast<std::uint32_t>(lo),static_cast<std::uint32_t>(hi),4};
    };
    range(8,8,16);range(9,8,32);range(10,capabilities::ChannelsMin,capabilities::ChannelsMax);range(11,capabilities::RateMin,capabilities::RateMax);
    range(12,1,1024000);range(13,32,8192);range(14,32,32768);range(15,2,16);
    range(16,1,8192000);range(17,64,65536);range(18,64,262144);range(19,0,0);
    auto low=[&](unsigned i){return std::uint64_t(p.intervals[i-8].min);};auto high=[&](unsigned i){return std::uint64_t(p.intervals[i-8].max);};
    auto ceil=[](std::uint64_t a,std::uint64_t b){return (a+b-1)/b;};
    for(unsigned pass=0;pass<16 && valid;++pass) {
        std::uint32_t formats=p.masks[1].bits[0];if(low(8)>8 || high(8)<8)formats&=~(1u<<1);if(low(8)>16 || high(8)<16)formats&=~(1u<<2);
        if(!formats)return -22;p.masks[1].bits[0]=formats;range(8,(formats&(1u<<1))?8:16,(formats&(1u<<2))?16:8);
        range(9,low(8)*low(10),high(8)*high(10));range(10,ceil(low(9),high(8)),high(9)/low(8));range(8,ceil(low(9),high(10)),high(9)/low(10));
        for(const auto pair:{std::pair<unsigned,unsigned>{13,14},{17,18}}) {
            range(pair.second,ceil(low(pair.first)*low(9),8),high(pair.first)*high(9)/8);
            range(pair.first,ceil(low(pair.second)*8,high(9)),high(pair.second)*8/low(9));
        }
        range(17,low(13)*low(15),high(13)*high(15));range(13,ceil(low(17),high(15)),high(17)/low(15));range(15,ceil(low(17),high(13)),high(17)/low(13));
        for(const auto pair:{std::pair<unsigned,unsigned>{13,12},{17,16}}) {
            // Conservative rational time constraints; the final discrete frame
            // parameters are verified below instead of truncating feasible rates.
            range(pair.second,low(pair.first)*1000000/high(11),ceil(high(pair.first)*1000000,low(11)));
            range(pair.first,low(pair.second)*low(11)/1000000,ceil(high(pair.second)*high(11),1000000));
        }
    }
    if(!valid)return -22;
    p.cmask=0;for(unsigned i=0;i<3;++i)if(std::memcmp(&original.masks[i],&p.masks[i],sizeof(alsa::Mask)))p.cmask|=1u<<i;
    for(unsigned i=0;i<12;++i)if(std::memcmp(&original.intervals[i],&p.intervals[i],sizeof(alsa::Interval)))p.cmask|=1u<<(i+8);
    p.rmask=0;p.info=0x20080140;p.msbits=static_cast<std::uint32_t>(low(8));p.rate_num=static_cast<std::uint32_t>(low(11));p.rate_den=1;p.fifo_size=0;
    if(!commit)return 0;
    for(unsigned i:{8u,10u,11u,13u,15u,17u})if(low(i)!=high(i))return -22;
    const auto bits=low(8),channels=low(10),rate=low(11),period=low(13),buffer=low(17);
    if(buffer!=period*low(15) || bits*channels*buffer/8>262144)return -22;
    const auto error=pcm_->Configure(static_cast<unsigned>(rate),static_cast<unsigned>(channels),static_cast<unsigned>(bits),static_cast<unsigned>(bits*channels*buffer/8));if(error)return error;
    bits_=static_cast<unsigned>(bits);channels_=static_cast<unsigned>(channels);rate_=static_cast<unsigned>(rate);period_=static_cast<unsigned>(period);buffer_=static_cast<unsigned>(buffer);
    sw_={};sw_.avail_min=period_;sw_.start_threshold=1;sw_.stop_threshold=buffer_;sw_.boundary=buffer_;
    while(sw_.boundary<=static_cast<std::uint64_t>(INT64_MAX)/2-buffer_)sw_.boundary*=2;
    sw_.period_step=1;state_=1;return 0;
}
std::int64_t AlsaPcm::Control(std::uint32_t command,void* bytes,alsa::Time now) {
    auto& value=*static_cast<int*>(bytes);
    if(!pcm_) {
        switch(command) {
        case Io(2,'U',0,4):value=0x20008;return 0;
        case Io(2,'U',1,sizeof(alsa::CardInfo)): {auto& info=*static_cast<alsa::CardInfo*>(bytes);info={};Text(info.id,capabilities::AudioId);Text(info.driver,capabilities::AudioDriver);Text(info.name,capabilities::AudioName);Text(info.longname,capabilities::AudioLongName);return 0;}
        case Io(2,'U',0x30,4):value=value<0?0:-1;return 0;
        case Io(3,'U',0x31,sizeof(alsa::Info)): {auto& info=*static_cast<alsa::Info*>(bytes);if(info.device || info.subdevice>=capabilities::AudioStreams || info.stream)return -2;Info(info,session_?session_->Available():capabilities::AudioStreams,info.subdevice);return 0;}
        case Io(1,'U',0x32,4):return value>=-1 && value<8?0:-22;
        case Io(3,'U',0x10,80): {auto* words=static_cast<std::uint32_t*>(bytes);words[2]=words[3]=0;return 0;}
        default:return -25;
        }
    }
    switch(command) {
    case Io(2,'A',0,4):value=0x20012;return 0;
    case Io(2,'A',1,sizeof(alsa::Info)):Info(*static_cast<alsa::Info*>(bytes),session_?session_->Available():capabilities::AudioStreams);return 0;
    case Io(1,'A',4,4):return value>=0x20000 && value<=0x30000?0:-22;
    case Io(1,'A',2,4):if(value<0 || value>1)return -22;sw_.tstamp_mode=value;return 0;
    case Io(1,'A',3,4):if(value<0 || value>1)return -95;sw_.tstamp_type=static_cast<unsigned>(value);return 0;
    case Io(3,'A',0x10,sizeof(alsa::HwParams)):return Refine(*static_cast<alsa::HwParams*>(bytes),false);
    case Io(3,'A',0x11,sizeof(alsa::HwParams)):if(state_!=0 && state_!=1)return -77;return Refine(*static_cast<alsa::HwParams*>(bytes),true);
    case Io(0,'A',0x12): {int off=0;pcm_->Control(0x40045010,&off);const auto error=pcm_->Control(0x5000,&off);state_=0;return error;}
    case Io(3,'A',0x13,sizeof(alsa::SwParams)): {
        if(!state_)return -77;const auto& s=*static_cast<alsa::SwParams*>(bytes);
        if(s.tstamp_mode<0 || s.tstamp_mode>1 || s.tstamp_type>1 || s.period_step!=1 || !s.avail_min || s.avail_min>buffer_ || s.boundary<2ULL*buffer_ || s.boundary>INT64_MAX || s.boundary%buffer_ || s.silence_size || s.silence_threshold)return -22;
        sw_=s;return 0;
    }
    case Io(0,'A',0x40):case Io(0,'A',0x41): {
        if(!state_)return -77;int off=0;auto error=pcm_->Control(0x40045010,&off);if(!error)error=pcm_->Control(0x5000,&off);if(!error){state_=2;trigger_={};}return error;
    }
    case Io(0,'A',0x42): {
        Update();if(state_!=2)return -77;int on=2;const auto error=pcm_->Control(0x40045010,&on);if(!error){state_=3;trigger_=now;}return error;
    }
    case Io(0,'A',0x43): {if(!state_)return -77;int off=0;pcm_->Control(0x40045010,&off);const auto error=pcm_->Control(0x5000,&off);state_=1;return error;}
    case Io(0,'A',0x44): {
        if(state_==1)return 0;if(state_==4)return -32;if(state_!=2 && state_!=3 && state_!=5)return -77;
        state_=5;int on=2;const auto error=pcm_->Control(0x40045010,&on);if(error)return error;Update();return state_==5?-11:state_==8?-5:0;
    }
    case Io(1,'A',0x45,4): {
        Update();if(value<0 || value>1)return -22;if((value && state_!=3) || (!value && state_!=6))return -77;
        int on=value?0:2;const auto error=pcm_->Control(0x40045010,&on);if(!error)state_=value?6:3;return error;
    }
    case Io(0,'A',0x47):return state_==8?-5:-77;
    case Io(0,'A',0x22):Update();return state_==4?-32:state_==8?-5:0;
    case Io(2,'A',0x21,8): {const auto data=Update();*static_cast<std::int64_t*>(bytes)=static_cast<std::int64_t>(data.queued/FrameBytes());return state_==4?-32:state_==8?-5:0;}
    case Io(2,'A',0x20,sizeof(alsa::Status)):case Io(3,'A',0x24,sizeof(alsa::Status)): {
        const auto data=Update();auto& s=*static_cast<alsa::Status*>(bytes);s={};s.state=state_;s.trigger_tstamp=trigger_;s.tstamp=now;s.driver_tstamp=now;
        const auto boundary=sw_.boundary?sw_.boundary:UINT64_MAX;s.appl_ptr=(data.submitted/FrameBytes())%boundary;s.hw_ptr=(data.played/FrameBytes())%boundary;s.delay=static_cast<std::int64_t>(data.queued/FrameBytes());s.avail=data.available/FrameBytes();s.avail_max=s.avail;return 0;
    }
    case Io(3,'A',0x23,sizeof(alsa::Sync)): {
        auto& s=*static_cast<alsa::Sync*>(bytes);if(s.flags&~7U)return -22;const auto data=Update();const auto boundary=sw_.boundary?sw_.boundary:UINT64_MAX;
        const auto appl=(data.submitted/FrameBytes())%boundary;
        if(!(s.flags&2) && s.c.control.appl_ptr!=appl)return -95;
        if(!(s.flags&4)){if(!s.c.control.avail_min || (state_ && s.c.control.avail_min>buffer_))return -22;sw_.avail_min=s.c.control.avail_min;}
        s.s={};s.c={};s.s.status.state=state_;s.s.status.hw_ptr=(data.played/FrameBytes())%boundary;s.s.status.tstamp=now;s.c.control.appl_ptr=appl;s.c.control.avail_min=sw_.avail_min;return 0;
    }
    case Io(2,'A',0x32,24): {auto* data=static_cast<unsigned char*>(bytes);unsigned channel=0;std::memcpy(&channel,data,4);if(!state_ || channel>=channels_)return -22;std::memset(data,0,24);std::memcpy(data,&channel,4);const auto first=channel*bits_,step=channels_*bits_;std::memcpy(data+16,&first,4);std::memcpy(data+20,&step,4);return 0;}
    default:return -25;
    }
}
} } }
