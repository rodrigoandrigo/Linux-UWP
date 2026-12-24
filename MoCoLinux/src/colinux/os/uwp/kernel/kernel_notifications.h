/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
// Included once by kernel_syscalls.cpp. Reuses its descriptor ownership, pins,
// cooperative waits, kernel poll/epoll and native pending-signal state.
namespace moco { namespace uwp { namespace kernel {
inline KernelSyscalls::SignalDescription::~SignalDescription() {
    if(anchor>=0) {std::int64_t args[]={anchor,0,0,0,0,0};lkl_syscall(57,args);}
}
inline std::vector<std::weak_ptr<KernelSyscalls::SignalDescription>>& KernelSyscalls::SignalRegistry() {
    static std::vector<std::weak_ptr<SignalDescription>> registry;return registry;
}
inline std::int64_t KernelSyscalls::SyncSignalFiles() {
    auto& registry=SignalRegistry();
    for(auto i=registry.begin();i!=registry.end();) {
        const auto state=i->lock();if(!state) {i=registry.erase(i);continue;}++i;
        const bool ready=(process_.AllPending()&state->mask)!=0;
        if(ready==state->asserted)continue;
        std::uint64_t value=1;
        const auto result=ContextCall(ready?64:63,state->anchor,reinterpret_cast<std::int64_t>(&value),8);
        if(result!=8)return result<0?result:-5;
        state->asserted=ready;
    }
    return 0;
}
inline bool KernelSyscalls::Notifications(const X64SyscallFrame& frame,UserAddressSpace& memory,std::int64_t& result) {
    auto pointer=[](const void* value){return reinterpret_cast<std::int64_t>(value);};
    if(frame.rax==253 || frame.rax==294 || frame.rax==282 || frame.rax==289) {
        const bool signal=frame.rax==282 || frame.rax==289;
        const auto flags=static_cast<std::uint32_t>(signal?(frame.rax==289?frame.r10:0):(frame.rax==294?frame.rdi:0));
        if(flags&~0x80800U) {result=-22;return true;}
        std::uint64_t mask=0;
        if(signal) {
            if(frame.rdx!=8) {result=-22;return true;}
            if(!memory.CopyIn(&mask,frame.rsi,8)) {result=-14;return true;}
            mask=NativeProcessState::Blockable(mask);
            const auto slot=static_cast<std::int32_t>(frame.rdi);
            if(slot!=-1) {
                if(slot<0 || slot>=64 || files_->descriptors[slot]==-1) {result=-9;return true;}
                const auto identity=files_->identities[slot];
                if(!identity || !identity->signal) {result=-22;return true;}
                identity->signal->mask=mask;result=SyncSignalFiles();if(!result)result=slot;return true;
            }
        }
        std::size_t slot=0;while(slot<files_->descriptors.size() && files_->descriptors[slot]!=-1)++slot;
        if(slot==files_->descriptors.size()) {result=-24;return true;}
        auto identity=std::make_shared<DescriptorIdentity>();
        std::shared_ptr<SignalDescription> state;
        if(signal) {state=std::make_shared<SignalDescription>();state->mask=mask;SignalRegistry().reserve(SignalRegistry().size()+1);}
        // eventfd only transports readiness; native signal data are never read
        // from LKL's unrelated host-task signal table or from this counter.
        const auto fd=signal?Call(19,0,flags&0x800):Call(26,flags);
        if(fd<0) {result=fd;return true;}
        if(signal) {
            state->anchor=Call(23,fd);
            if(state->anchor<0) {result=state->anchor;Call(57,fd);return true;}
            identity->signal=state;SignalRegistry().push_back(state);
        }else identity->inotify=true;
        files_->descriptors[slot]=fd;files_->identities[slot]=std::move(identity);
        files_->epolls[slot].reset();files_->offsets[slot].reset();files_->closeOnExec[slot]=(flags&0x80000)!=0;
        result=SyncSignalFiles();
        if(!result) {result=slot;diagnostics::Emit("notifications",std::string(signal?"signalfd":"inotify")+" created; fd="+std::to_string(slot));}
        return true;
    }
    if(frame.rax==254 || frame.rax==255) {
        const auto slot=static_cast<std::int32_t>(frame.rdi);
        if(slot<0 || slot>=64 || files_->descriptors[slot]==-1) {result=-9;return true;}
        if(!files_->identities[slot] || !files_->identities[slot]->inotify) {result=-22;return true;}
        if(frame.rax==255) {result=Call(28,files_->descriptors[slot],static_cast<std::int32_t>(frame.rsi));return true;}
        std::string path;
        for(std::uint64_t i=0;i<4096;++i) {
            char c=0;if(i>UINT64_MAX-frame.rsi || !memory.CopyIn(&c,frame.rsi+i,1)) {result=-14;return true;}
            if(!c) {result=Call(27,files_->descriptors[slot],pointer(path.c_str()),static_cast<std::uint32_t>(frame.rdx));return true;}
            path+=c;
        }
        result=-36;return true;
    }
    const bool reading=frame.rax==0 || frame.rax==19,writing=frame.rax==1 || frame.rax==20;
    if(!reading && !writing && frame.rax!=16)return false;
    const auto slot=static_cast<std::int32_t>(frame.rdi);
    if(slot<0 || slot>=64)return false;
    const auto identity=pinnedFd_>=0 && pinnedSlot_==slot && pinnedSyscall_==frame.rax?pinnedIdentity_:files_->identities[slot];
    if(!identity)return false;
    if(!identity->signal)return false;
    if(writing) {result=-9;return true;} // signalfd is opened O_RDONLY.
    if(!reading)return false;
    struct Vector {std::uint64_t address,length;};
    std::vector<Vector> vectors;
    if(frame.rax==19) {
        if(frame.rdx>1024) {result=-22;return true;}
        vectors.resize(static_cast<std::size_t>(frame.rdx));
        if(!vectors.empty() && !memory.CopyIn(vectors.data(),frame.rsi,vectors.size()*sizeof(Vector))) {result=-14;return true;}
    }else vectors.push_back({frame.rsi,frame.rdx});
    std::size_t capacity=0;
    for(const auto& v:vectors) {if(v.length>1024*1024-capacity) {result=-22;return true;}capacity+=static_cast<std::size_t>(v.length);}
    if(frame.rax==19 && !capacity) {result=0;return true;}
    if(capacity<128) {result=-22;return true;}
    std::vector<unsigned char> probe;
    for(const auto& v:vectors)if(v.length) {
        probe.resize(static_cast<std::size_t>(v.length));
        if(!memory.CopyIn(probe.data(),v.address,probe.size()) || !memory.CopyOut(v.address,probe.data(),probe.size())) {result=-14;return true;}
    }
    std::vector<std::array<unsigned char,128>> records;
    std::vector<unsigned> consumed;
    auto pending=process_.pending&identity->signal->mask;
    auto group=process_.groupPending?*process_.groupPending&identity->signal->mask:0;
    while((pending || group) && records.size()<capacity/128) {
        const bool directed=pending!=0;auto& queue=directed?pending:group;unsigned signal=1;
        while(!(queue&NativeProcessState::Bit(signal)))++signal;
        queue&=~NativeProcessState::Bit(signal);
        const auto info=directed || !process_.groupSignalInfo?process_.signalInfo[signal-1]:(*process_.groupSignalInfo)[signal-1];
        std::array<unsigned char,128> record{};
        std::memcpy(record.data(),&signal,4);std::memcpy(record.data()+8,&info.code,4);
        std::memcpy(record.data()+12,&info.pid,4);std::memcpy(record.data()+16,&info.uid,4);std::memcpy(record.data()+40,&info.status,4);
        records.push_back(record);consumed.push_back(signal);
    }
    if(records.empty()) {
        result=ContextCall(25,IoDescriptor(slot),3);
        if(result<0)return true;
        if(!(result&0x800) && cooperative_) {result=PinIo(slot,IoDescriptor(slot));if(result)return true;WaitForIo(slot,1);}
        result=-11;return true;
    }
    const auto data=reinterpret_cast<const unsigned char*>(records.data());const auto size=records.size()*128;
    std::size_t copied=0;
    for(const auto& v:vectors) {const auto n=(std::min)(static_cast<std::size_t>(v.length),size-copied);if(n && !memory.CopyOut(v.address,data+copied,n)) {result=-14;return true;}copied+=n;if(copied==size)break;}
    for(const auto signal:consumed)process_.ConsumeSignal(NativeProcessState::Bit(signal));
    result=SyncSignalFiles();if(!result)result=static_cast<std::int64_t>(size);return true;
}
} } }
