/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
// Shared poll/epoll adaptation for host transports; ownership remains in FileTable.
namespace moco { namespace uwp { namespace kernel {
inline void KernelSyscalls::RefreshHostEdges(const std::shared_ptr<DescriptorIdentity>& identity,std::uint32_t clear) {
    const auto ready=identity->PollHost(0xffffffffU)&~clear;
    for(const auto& weak:EpollRegistry())if(const auto state=weak.lock())for(const auto& watch:state->watches)
        if(watch->host && watch->identity.lock()==identity)watch->observed&=ready;
}
inline std::int64_t KernelSyscalls::HostEvents(EpollState& state,unsigned char* output,std::size_t count,bool consume) {
    const auto size=state.watches.size();std::size_t found=0,next=state.hostCursor;
    for(std::size_t i=0;i<size;++i) {
        const auto index=(state.hostCursor+i)%size;auto& watch=*state.watches[index];if(!watch.host || watch.disabled)continue;
        const auto identity=watch.identity.lock();if(!identity || !identity->HostIo())continue;
        const auto ready=identity->PollHost(watch.hostEvents);watch.observed&=ready;
        const auto pending=(watch.hostEvents&0x80000000U)?ready&~watch.observed:ready;
        if(!pending)continue;if(!consume)return 1;if(found==count)break;
        std::memcpy(output+found*12,&pending,4);std::memcpy(output+found*12+4,&watch.hostData,8);++found;
        watch.observed|=ready;if(watch.hostEvents&0x40000000U)watch.disabled=true;next=(index+1)%size;
    }
    if(consume && found)state.hostCursor=next;return static_cast<std::int64_t>(found);
}
inline bool KernelSyscalls::HostEpollControl(const X64SyscallFrame& frame,UserAddressSpace& memory,const std::shared_ptr<EpollState>& state,std::int64_t& result) {
    const auto target=static_cast<std::int32_t>(frame.rdx),operation=static_cast<std::int32_t>(frame.rsi);
    if(target<0 || target>=64 || files_->descriptors[target]==-1)return false;
    if(operation!=2 && files_->epolls[target])for(const auto& watch:files_->epolls[target]->watches)if(watch->host) {result=-95;return true;}
    const auto identity=files_->identities[target];if(!identity || !identity->HostIo())return false;
    if(operation<1 || operation>3){result=-22;return true;}
    if(operation==1)for(const auto& weak:EpollRegistry())if(const auto parent=weak.lock())for(const auto& watch:parent->watches)
        if(watch->identity.lock()==files_->identities[static_cast<std::size_t>(static_cast<std::int32_t>(frame.rdi))]){result=-95;return true;}
    std::array<unsigned char,12> event{};
    if(operation!=2 && !memory.CopyIn(event.data(),frame.r10,event.size())){result=-14;return true;}
    std::uint32_t mask=0;std::uint64_t data=0;std::memcpy(&mask,event.data(),4);std::memcpy(&data,event.data()+4,8);
    if(operation!=2 && (mask&~0xe0002145U)){result=-95;return true;}
    auto& watches=state->watches;auto found=std::find_if(watches.begin(),watches.end(),[&](const std::unique_ptr<EpollWatch>& w){return w->slot==target && w->identity.lock()==identity;});
    if(operation==1) {
        if(found!=watches.end()){result=-17;return true;}
        auto watch=std::make_unique<EpollWatch>();watch->slot=target;watch->identity=identity;watch->host=true;watch->hostEvents=mask;watch->hostData=data;
        watch->anchor=Call(23,files_->descriptors[target]);if(watch->anchor<0){result=watch->anchor;return true;}
        watches.push_back(std::move(watch));
    }else {
        if(found==watches.end()){result=-2;return true;}
        if(operation==2)watches.erase(found);else {(*found)->hostEvents=mask;(*found)->hostData=data;(*found)->observed=0;(*found)->disabled=false;}
    }
    result=0;return true;
}
} } }
