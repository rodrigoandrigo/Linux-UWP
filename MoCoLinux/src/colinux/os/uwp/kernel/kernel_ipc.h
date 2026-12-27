/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
// Included after kernel_syscalls.cpp: objects remain owned by LKL. Only native
// addresses, task identities and waits cross this bridge.
namespace moco { namespace uwp { namespace kernel {
inline KernelSyscalls::IpcState& KernelSyscalls::Ipc(){return ipcSpace_->state;}
inline KernelSyscalls::IpcNamespace::~IpcNamespace(){if(handle)MappingCall(-0x4d4f4356LL,3,handle);}
inline std::shared_ptr<KernelSyscalls::IpcNamespace> KernelSyscalls::IpcNamespace::Root(){static std::weak_ptr<IpcNamespace> root;auto ns=root.lock();if(!ns){ns=std::make_shared<IpcNamespace>();ns->handle=MappingCall(-0x4d4f4356LL,0);if(ns->handle<0){ns->handle=0;throw std::bad_alloc();}ns->id=MappingCall(-0x4d4f4356LL,5,ns->handle);root=ns;}return ns;}
inline std::shared_ptr<KernelSyscalls::IpcNamespace> KernelSyscalls::IpcNamespace::Create(std::int64_t& error){auto ns=std::make_shared<IpcNamespace>();const auto handle=MappingCall(-0x4d4f4356LL,1);if(handle<0){error=handle;return nullptr;}ns->handle=handle;ns->id=MappingCall(-0x4d4f4356LL,5,handle);error=0;return ns;}
inline KernelSyscalls::IpcScope::IpcScope(const std::shared_ptr<IpcNamespace>& ns):target(ns){previous=MappingCall(-0x4d4f4356LL,0);if(previous<0){error=previous;previous=0;}else error=MappingCall(-0x4d4f4356LL,2,ns->handle);}
inline KernelSyscalls::IpcScope::~IpcScope(){if(previous){MappingCall(-0x4d4f4356LL,2,previous);MappingCall(-0x4d4f4356LL,3,previous);}}
inline KernelSyscalls::ThreadNotification::~ThreadNotification(){Deliver(2);}
inline void KernelSyscalls::ThreadNotification::Deliver(int code){if(token){MappingCall(-0x4d4f4357LL,code,token);token=0;}}
inline KernelSyscalls::IpcVm::~IpcVm(){for(const auto& a:attachments){IpcScope scope(a.space);a.space->state.shmPids[a.id].second=pid;MappingCall(-0x4d4f4355LL,a.id,0,1);std::array<unsigned char,112> stat{};if(MappingCall(195,a.id,2,reinterpret_cast<std::int64_t>(stat.data()))<0)a.space->state.shmPids.erase(a.id);++a.space->state.epoch;}}
inline KernelSyscalls::IpcUndo::~IpcUndo(){
    if(!space)return;IpcScope scope(space);auto& state=space->state;
    struct Op{std::uint16_t number;std::int16_t change,flags;};
    for(const auto& v:values){if(!v.second)continue;const auto current=MappingCall(191,v.first.first,v.first.second,12);if(current<0)continue;const auto next=(std::max)(0LL,(std::min)(32767LL,static_cast<long long>(current)+v.second));Op op{static_cast<std::uint16_t>(v.first.second),static_cast<std::int16_t>(next-current),04000};if(!op.change||!MappingCall(193,v.first.first,reinterpret_cast<std::int64_t>(&op),1))state.semPids[v.first]=pid;}
    ++state.epoch;
}
inline std::int64_t KernelSyscalls::EnterIpc(const std::shared_ptr<IpcNamespace>& ns){auto undo=std::make_shared<IpcUndo>();undo->pid=process_.ProcessId();undo->space=ns;ipcUndo_=std::move(undo);ipcSpace_=ns;return 0;}
inline void KernelSyscalls::WaitIpc(unsigned kind,int id,unsigned sem){ipcWaiting_=true;ipcWaitKind_=kind;ipcWaitId_=id;ipcWaitSem_=sem;ipcEpoch_=Ipc().epoch;ioPending_=true;ioPoll_=ioTimer_=false;interestCount_=0;}
inline void KernelSyscalls::CloseMqueue(const std::shared_ptr<MqueueState>& q){if(q&&q->owner==process_.ProcessId()){q->owner=0;q->thread.reset();}}
inline std::int64_t KernelSyscalls::CloneIpc(KernelSyscalls& child,std::uint64_t flags){
    child.ipcSpace_=ipcSpace_;
    if(flags&0x08000000){IpcScope scope(ipcSpace_);std::int64_t error=0;auto space=IpcNamespace::Create(error);if(!space)return error;child.ipcSpace_=std::move(space);}
    child.ipcVm_->pid=child.process_.ProcessId();child.ipcUndo_->pid=child.process_.ProcessId();child.ipcUndo_->space=child.ipcSpace_;
    if(flags&0x40000)child.ipcUndo_=ipcUndo_;
    if(flags&0x10000){child.ipcVm_=ipcVm_;return 0;}
    child.ipcVm_->attachments.reserve(ipcVm_->attachments.size());
    for(const auto& a:ipcVm_->attachments){IpcScope scope(a.space);const auto fd=Call(-0x4d4f4355LL,a.id,a.readonly?010000:0,0);if(fd<0)return fd;Call(57,fd);child.ipcVm_->attachments.push_back(a);}
    return 0;
}
inline bool KernelSyscalls::IpcCall(const X64SyscallFrame& f,UserAddressSpace& memory,std::int64_t& result){
    const auto n=f.rax;const int id=static_cast<int>(f.rdi);
    if(n!=29&&n!=30&&n!=31&&!(n>=64&&n<=71)&&n!=220&&!(n>=240&&n<=245)&&n!=272&&n!=308)return false;
    IpcScope scope(ipcSpace_);if(scope.error){result=scope.error;return true;}
    if(n==272){if(!f.rdi){result=0;return true;}if(f.rdi!=0x08000000){result=-22;return true;}std::int64_t error=0;auto next=IpcNamespace::Create(error);result=next?EnterIpc(next):error;return true;}
    if(n==308){const auto slot=static_cast<int>(f.rdi);if(f.rsi&&f.rsi!=0x08000000){result=-22;return true;}if(slot<0||slot>=64||files_->descriptors[slot]<0){result=-9;return true;}const auto identity=files_->identities[slot];result=identity&&identity->ipcNamespace?EnterIpc(identity->ipcNamespace):-22;return true;}
    auto ptr=[](const void* p){return reinterpret_cast<std::int64_t>(p);};
    auto out=[&](std::uint64_t a,const void* p,std::size_t size){return memory.CopyOut(a,p,size)?0LL:-14LL;};
    auto writable=[&](std::uint64_t a,std::size_t size){std::vector<unsigned char> b(size);return memory.CopyIn(b.data(),a,size)&&memory.CopyOut(a,b.data(),size);};
    auto string=[&](std::uint64_t a,std::string& s){for(unsigned i=0;i<256;++i){char c=0;if(a>UINT64_MAX-i||!memory.CopyIn(&c,a+i,1))return -14;if(!c)return 0;s+=c;}return -36;};
    auto finish=[&](std::int64_t r){result=(ipcWaiting_&&r==-22&&(n==65||n==220||n==69||n==70))?-43:r;if(!ioPending_){ipcWaiting_=ipcMqWaiting_=false;ipcDeadline_=UINT64_MAX;}return true;};
    if(n==29||n==64||n==68){
        if(n==29&&(f.rsi>64*1024*1024||f.rdx&~07777ULL))return finish(-22);
        result=n==29?Call(194,id,f.rsi,f.rdx):n==64?Call(190,id,static_cast<int>(f.rsi),f.rdx):Call(186,id,f.rsi);
        if(result>=0){if(n==29){auto& p=Ipc().shmPids[static_cast<int>(result)];if(!p.first)p.first=process_.ProcessId();}++Ipc().epoch;}
        return finish(result);
    }
    if(n==30){
        // SHM_RND can round a hint, but mappings still obey the existing host
        // allocation granularity. No destructive SHM_REMAP or executable SHM.
        if(f.rdx&~030000ULL)return finish(-95);
        auto address=f.rsi;if(address%4096){if(f.rdx&020000)address&=~4095ULL;else return finish(-22);}
        if(address&&address%65536)return finish(-95);
        std::array<unsigned char,112> stat{};result=Call(195,id,2,ptr(stat.data()));if(result)return finish(result);
        std::uint64_t size=0;std::memcpy(&size,stat.data()+48,8);if(!size||size>64*1024*1024)return finish(-12);
        if(ipcVm_->attachments.size()>=128)return finish(-24);ipcVm_->attachments.reserve(ipcVm_->attachments.size()+1);
        const bool ro=(f.rdx&010000)!=0;const auto fd=Call(-0x4d4f4355LL,id,ro?010000:0,0);if(fd<0)return finish(fd);
        const auto anchor=Call(-0x4d4f4350LL,fd);Call(57,fd);if(anchor<0){Call(-0x4d4f4355LL,id,0,1);return finish(anchor);}
        std::shared_ptr<LklMappedFile> file;try{file=std::make_shared<LklMappedFile>(anchor);}catch(...){Call(57,anchor);Call(-0x4d4f4355LL,id,0,1);throw;}
        file->writable=!ro;result=memory.MapFile(address,size,ro?1:3,true,0,file,!ro,address!=0);
        if(result<0){Call(-0x4d4f4355LL,id,0,1);return finish(result);}
        ipcVm_->attachments.push_back({id,static_cast<std::uint64_t>(result),size,ro,ipcSpace_});Ipc().shmPids[id].second=process_.ProcessId();++Ipc().epoch;return finish(result);
    }
    if(n==67){
        for(auto a=ipcVm_->attachments.begin();a!=ipcVm_->attachments.end();++a)if(a->address==f.rdi){IpcScope attached(a->space);auto& attachedState=a->space->state;result=memory.Unmap(a->address,a->size);if(!result){Call(-0x4d4f4355LL,a->id,0,1);attachedState.shmPids[a->id].second=process_.ProcessId();std::array<unsigned char,112> stat{};if(Call(195,a->id,2,ptr(stat.data()))<0)attachedState.shmPids.erase(a->id);ipcVm_->attachments.erase(a);++attachedState.epoch;}return finish(result);}return finish(-22);
    }
    if(n==31||n==71){
        const int cmd=static_cast<int>(f.rsi)&~0x100;const auto size=n==31?112u:120u;
        if(cmd==0){result=Call(n==31?195:187,id,0,0);if(!result){if(n==71)Ipc().msgPids.erase(id);else {std::array<unsigned char,112> stat{};if(Call(195,id,2,ptr(stat.data()))<0)Ipc().shmPids.erase(id);}++Ipc().epoch;}return finish(result);}
        if(cmd!=1&&cmd!=2)return finish(-95);
        std::vector<unsigned char> data(size);if((cmd==1&&!memory.CopyIn(data.data(),f.rdx,size))||(cmd==2&&!writable(f.rdx,size)))return finish(-14);
        result=Call(n==31?195:187,id,cmd,ptr(data.data()));
        if(!result&&cmd==2){const auto p=n==31?Ipc().shmPids[id]:Ipc().msgPids[id];if(n==31){std::memcpy(data.data()+80,&p.first,4);std::memcpy(data.data()+84,&p.second,4);}else{std::memcpy(data.data()+96,&p.first,4);std::memcpy(data.data()+100,&p.second,4);}result=out(f.rdx,data.data(),size);}if(!result&&cmd==1)++Ipc().epoch;return finish(result);
    }
    if(n==66){
        const int cmd=static_cast<int>(f.rdx)&~0x100;std::array<unsigned char,88> stat{};
        if(cmd==2||cmd==1){std::array<unsigned char,104> abi{};if((cmd==1&&!memory.CopyIn(abi.data(),f.r10,abi.size()))||(cmd==2&&!writable(f.r10,abi.size())))return finish(-14);if(cmd==1)std::memcpy(stat.data(),abi.data(),48);result=Call(191,id,f.rsi,cmd,ptr(stat.data()));if(!result&&cmd==2){std::memcpy(abi.data(),stat.data(),56);std::memcpy(abi.data()+64,stat.data()+56,8);std::memcpy(abi.data()+80,stat.data()+64,8);result=out(f.r10,abi.data(),abi.size());}return finish(result);}
        if(cmd==13||cmd==17){result=Call(191,id,0,2,ptr(stat.data()));if(result)return finish(result);std::uint64_t count=0;std::memcpy(&count,stat.data()+64,8);if(count>32768)return finish(-7);std::vector<std::uint16_t> values(static_cast<std::size_t>(count));if((cmd==17&&!memory.CopyIn(values.data(),f.r10,values.size()*2))||(cmd==13&&!writable(f.r10,values.size()*2)))return finish(-14);result=Call(191,id,f.rsi,cmd,ptr(values.data()));if(!result&&cmd==13)result=out(f.r10,values.data(),values.size()*2);if(!result&&cmd==17){for(auto b:nativeBackends)if(b->ipcUndo_->space==ipcSpace_)for(auto i=b->ipcUndo_->values.begin();i!=b->ipcUndo_->values.end();)if(i->first.first==id)i=b->ipcUndo_->values.erase(i);else ++i;for(unsigned i=0;i<count;++i)Ipc().semPids[{id,i}]=process_.ProcessId();++Ipc().epoch;}return finish(result);}
        if(cmd==11||cmd==14||cmd==15){result=Call(191,id,f.rsi,12);if(result<0)return finish(result);if(cmd==11)return finish(Ipc().semPids[{id,static_cast<unsigned>(f.rsi)}]);result=0;for(auto b:nativeBackends)if(b->ipcSpace_==ipcSpace_&&b->ipcWaiting_&&b->ipcWaitId_==id&&b->ipcWaitSem_==f.rsi&&b->ipcWaitKind_==static_cast<unsigned>(cmd==14?1:2))++result;return finish(result);}
        if(cmd!=0&&cmd!=12&&cmd!=16)return finish(-95);result=Call(191,id,f.rsi,cmd,f.r10);if(result>=0&&cmd!=12){for(auto b:nativeBackends)if(b->ipcUndo_->space==ipcSpace_)for(auto i=b->ipcUndo_->values.begin();i!=b->ipcUndo_->values.end();)if(i->first.first==id&&(cmd==0||i->first.second==f.rsi))i=b->ipcUndo_->values.erase(i);else ++i;if(cmd==16)Ipc().semPids[{id,static_cast<unsigned>(f.rsi)}]=process_.ProcessId();else for(auto i=Ipc().semPids.begin();i!=Ipc().semPids.end();)if(i->first.first==id)i=Ipc().semPids.erase(i);else ++i;++Ipc().epoch;}return finish(result);
    }
    if(n==65||n==220){
        struct Op{std::uint16_t number;std::int16_t change,flags;};static_assert(sizeof(Op)==6,"sembuf ABI");
        if(!f.rdx)return finish(-22);if(f.rdx>500)return finish(-7);std::vector<Op> ops(static_cast<std::size_t>(f.rdx));if(!memory.CopyIn(ops.data(),f.rsi,ops.size()*6))return finish(-14);
        if(!ipcWaiting_){ipcDeadline_=UINT64_MAX;if(n==220&&f.r10){std::array<std::int64_t,2> time{};if(!memory.CopyIn(time.data(),f.r10,16))return finish(-14);if(time[0]<0||time[1]<0||time[1]>=1000000000)return finish(-22);const auto now=Monotonic100ns(),part=std::uint64_t((time[1]+99)/100),seconds=std::uint64_t(time[0]);const auto duration=seconds>(UINT64_MAX-part)/10000000?UINT64_MAX:seconds*10000000+part;ipcDeadline_=duration>UINT64_MAX-now?UINT64_MAX:now+duration;}}
        auto undo=ipcUndo_->values;auto kernel=ops;for(std::size_t i=0;i<ops.size();++i){auto& op=ops[i];if(op.flags&~014000)return finish(-22);if(op.flags&010000){const auto key=std::make_pair(id,static_cast<unsigned>(op.number));const auto adjustment=undo[key]-op.change;if(adjustment>32767||adjustment< -32767)return finish(-34);undo[key]=adjustment;}kernel[i].flags=04000;}
        result=Call(193,id,ptr(kernel.data()),kernel.size());
        if(!result){ipcUndo_->values=std::move(undo);for(const auto& op:ops)Ipc().semPids[{id,op.number}]=process_.ProcessId();++Ipc().epoch;return finish(0);}
        if(result!=-11)return finish(result);
        std::map<unsigned,std::int64_t> simulated;for(const auto& op:ops){if(!simulated.count(op.number)){const auto value=Call(191,id,op.number,12);if(value<0)return finish(value);simulated[op.number]=value;}auto& value=simulated[op.number];if((op.change<0&&value+op.change<0)||(!op.change&&value)){if((op.flags&04000)||Monotonic100ns()>=ipcDeadline_)return finish(-11);WaitIpc(op.change?1:2,id,op.number);return finish(-11);}value+=op.change;}
        WaitIpc(1,id);return finish(-11);
    }
    if(n==69||n==70){
        if(f.rdx>8192)return finish(-22);const bool send=n==69;const auto flags=send?f.r10:f.r8;
        if(flags&~(send?04000ULL:074000ULL))return finish(-22);if(flags&040000)return finish(-95);
        std::vector<unsigned char> bytes(static_cast<std::size_t>(f.rdx)+8);if(send?!memory.CopyIn(bytes.data(),f.rsi,bytes.size()):!writable(f.rsi,bytes.size()))return finish(-14);
        result=send?Call(189,id,ptr(bytes.data()),f.rdx,flags|04000):Call(188,id,ptr(bytes.data()),f.rdx,f.r10,flags|04000);
        if(result>=0){auto& p=Ipc().msgPids[id];if(send)p.first=process_.ProcessId();else{p.second=process_.ProcessId();const auto error=out(f.rsi,bytes.data(),static_cast<std::size_t>(result)+8);if(error)return finish(error);}++Ipc().epoch;}
        else if((result==-11||result==-42)&&!(flags&04000)){WaitIpc(send?3:4,id);return finish(-11);}return finish(result);
    }
    if(n==240||n==241){
        std::string name;result=string(f.rdi,name);if(result)return finish(result);
        if(n==241){result=Call(181,ptr(name.c_str()));if(!result)++Ipc().epoch;return finish(result);}
        if(f.rsi&~(3ULL|0x40|0x80|0x800|0x80000))return finish(-22);
        std::array<std::int64_t,8> attr{};if((f.rsi&0x40)&&f.r10&&!memory.CopyIn(attr.data(),f.r10,sizeof attr))return finish(-14);
        std::size_t slot=0;while(slot<64&&files_->descriptors[slot]!=-1)++slot;if(slot==64)return finish(-24);
        auto identity=std::make_shared<DescriptorIdentity>();result=Call(180,ptr(name.c_str()),f.rsi,f.rdx,f.r10?ptr(attr.data()):0);if(result<0)return finish(result);const auto fd=result;
        Statx stat{};const char empty[]="";result=Call(291,fd,ptr(empty),0x1000,0x7ff,ptr(&stat));if(result){Call(57,fd);return finish(result);}
        for(auto i=Ipc().queues.begin();i!=Ipc().queues.end();)if(i->second.expired())i=Ipc().queues.erase(i);else ++i;
        auto& weak=Ipc().queues[{DeviceNumber(stat.filesystemMajor,stat.filesystemMinor),stat.inode}];identity->mqueue=weak.lock();if(!identity->mqueue){identity->mqueue=std::make_shared<MqueueState>();weak=identity->mqueue;}
        files_->descriptors[slot]=fd;files_->identities[slot]=std::move(identity);files_->closeOnExec[slot]=true;files_->epolls[slot].reset();files_->offsets[slot].reset();++Ipc().epoch;return finish(slot);
    }
    if(n<242||n>245)return false;
    const auto slot=static_cast<int>(f.rdi);if(slot<0||slot>=64)return finish(-9);const auto fd=IoDescriptor(slot);const auto identity=pinnedFd_>=0&&pinnedSlot_==slot&&pinnedSyscall_==n?pinnedIdentity_:files_->identities[slot];if(fd<0||!identity||!identity->mqueue)return finish(-9);const auto q=identity->mqueue;
    if(n==245){std::array<std::int64_t,8> old{},next{};if(f.rsi&&!memory.CopyIn(next.data(),f.rsi,64))return finish(-14);if(f.rdx&&!writable(f.rdx,64))return finish(-14);result=Call(185,fd,f.rsi?ptr(next.data()):0,ptr(old.data()));if(!result&&f.rdx)result=out(f.rdx,old.data(),64);if(!result)++Ipc().epoch;return finish(result);}
    if(n==244){if(!f.rsi){if(q->owner==process_.ProcessId()){q->owner=0;q->thread.reset();}return finish(0);}std::array<unsigned char,64> event{};if(!memory.CopyIn(event.data(),f.rsi,64))return finish(-14);int signal=0,notify=0;std::uint64_t value=0;std::memcpy(&value,event.data(),8);std::memcpy(&signal,event.data()+8,4);std::memcpy(&notify,event.data()+12,4);if(notify<0||notify>2)return finish(-22);if(notify==0&&(signal<=0||signal>64))return finish(-22);if(q->owner)return finish(-16);if(notify==2){const auto s=signal;if(s<0||s>=64||files_->descriptors[s]<0||!files_->identities[s]||!files_->identities[s]->netlink)return finish(-9);std::array<unsigned char,32> cookie{};if(!memory.CopyIn(cookie.data(),value,32))return finish(-14);auto thread=std::make_shared<ThreadNotification>();const auto token=Call(-0x4d4f4357LL,0,files_->descriptors[s],ptr(cookie.data()));if(token<0)return finish(token);thread->token=token;q->thread=std::move(thread);}q->owner=process_.ProcessId();q->notify=notify;q->signal=signal;q->value=value;return finish(0);}
    const bool send=n==242;std::array<std::int64_t,8> attr{};result=Call(185,fd,0,ptr(attr.data()));if(result)return finish(result);
    if(f.rdx>1024*1024)return finish(-90);if(!send&&f.r10&&!writable(f.r10,4))return finish(-14);
    std::vector<unsigned char> bytes(static_cast<std::size_t>(f.rdx));if(send?!memory.CopyIn(bytes.data(),f.rsi,bytes.size()):!writable(f.rsi,bytes.size()))return finish(-14);
    std::array<std::int64_t,2> deadline{};if(f.r8){if(!memory.CopyIn(deadline.data(),f.r8,16))return finish(-14);if(deadline[0]<0||deadline[1]<0||deadline[1]>=1000000000)return finish(-22);}
    const bool blocking=!(attr[0]&0x800);auto nonblock=attr;nonblock[0]|=0x800;if(blocking){result=Call(185,fd,ptr(nonblock.data()),0);if(result)return finish(result);}
    std::uint32_t priority=0;result=send?Call(182,fd,ptr(bytes.data()),f.rdx,f.r10,0):Call(183,fd,ptr(bytes.data()),f.rdx,ptr(&priority),0);
    if(blocking){const auto restored=Call(185,fd,ptr(attr.data()),0);if(restored)return finish(restored);}
    if(result>=0){if(!send){const auto error=out(f.rsi,bytes.data(),static_cast<std::size_t>(result));if(error)return finish(error);if(f.r10){const auto e=out(f.r10,&priority,4);if(e)return finish(e);}}else if(attr[3]==0&&q->owner){bool waiter=false;for(auto b:nativeBackends)if(b->ipcMqWaiting_&&b->activeSyscall_==243&&b->pinnedIdentity_&&b->pinnedIdentity_->mqueue==q)waiter=true;if(!waiter){if(q->notify==0){for(auto b:nativeBackends)if(b->process_.ProcessId()==q->owner){NativeSignalInfo info;info.pid=process_.ProcessId();info.uid=process_.uid;info.code=-3;info.value=q->value;b->process_.QueueInfo(q->signal,info,true);break;}}else if(q->notify==2&&q->thread)q->thread->Deliver(1);q->owner=0;q->thread.reset();}}++Ipc().epoch;return finish(result);}
    if(result!=-11||!blocking)return finish(result);
    if(f.r8){std::int64_t sec=0,ns=0;const auto error=ReadClock(0,sec,ns);if(error)return finish(error);if(sec>deadline[0]||(sec==deadline[0]&&ns>=deadline[1]))return finish(-110);}
    const auto error=PinIo(slot,fd);if(error)return finish(error);WaitForIo(slot,send?4:1);ipcMqWaiting_=true;ipcMqTarget_=f.r8?deadline:std::array<std::int64_t,2>{INT64_MAX,0};return finish(-11);
}
} } }
