/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
// Included by kernel_syscalls.cpp. Socket ownership follows DescriptorIdentity;
// only readiness and IP syscalls are adapted, never a second scheduler/fd table.
namespace moco { namespace uwp { namespace kernel {
inline std::int64_t KernelSyscalls::InstallNetwork(const std::shared_ptr<HostSocket>& socket,bool cloexec) {
    std::size_t slot=0;while(slot<files_->descriptors.size() && files_->descriptors[slot]!=-1)++slot;
    if(slot==files_->descriptors.size())return -24;
    auto identity=std::make_shared<DescriptorIdentity>();identity->network=socket;
    const auto fd=Call(19,0,0x800);if(fd<0)return fd;
    files_->descriptors[slot]=fd;files_->identities[slot]=std::move(identity);files_->closeOnExec[slot]=cloexec;files_->offsets[slot].reset();files_->epolls[slot].reset();
    diagnostics::Emit("network","IP socket fd="+std::to_string(slot)+"; family="+std::to_string(socket->domain)+"; type="+std::to_string(socket->type));
    return static_cast<std::int64_t>(slot);
}
inline std::int64_t KernelSyscalls::WaitNetwork(std::int32_t slot,std::int16_t events,const std::shared_ptr<HostSocket>& socket,bool dontWait) {
    if(socket->nonblocking || dontWait || !cooperative_)return -11;
    auto deadline=networkWait_?ioDeadline_:UINT64_MAX;
    if(!networkWait_) {
        const auto timeout=events==1?socket->receiveTimeout:socket->sendTimeout,now=Monotonic100ns();
        if(timeout)deadline=timeout>UINT64_MAX-now?UINT64_MAX:now+timeout;
    }
    if(Monotonic100ns()>=deadline)return -11;
    const auto error=PinIo(slot,IoDescriptor(slot));if(error)return error;
    WaitForIo(slot,events);networkWait_=true;ioDeadline_=deadline;return -11;
}
inline bool KernelSyscalls::Network(const X64SyscallFrame& frame,UserAddressSpace& memory,std::int64_t& result) {
    if(frame.rax==41 && (static_cast<int>(frame.rdi)==2 || static_cast<int>(frame.rdi)==10)) {
        const auto type=static_cast<std::uint32_t>(frame.rsi);
        if(type&~0x8080fU){result=-22;return true;}
        auto socket=HostSocket::Create(static_cast<int>(frame.rdi),static_cast<int>(type&15),static_cast<int>(frame.rdx),result);
        if(socket){socket->nonblocking=(type&0x800)!=0;result=InstallNetwork(socket,(type&0x80000)!=0);}return true;
    }
    const auto slot=static_cast<std::int32_t>(frame.rdi);if(slot<0 || slot>=64)return false;
    const auto identity=pinnedFd_>=0 && pinnedSlot_==slot && pinnedSyscall_==frame.rax?pinnedIdentity_:files_->identities[slot];
    if(!identity || !identity->network)return false;const auto socket=identity->network;
    auto readAddress=[&](std::uint64_t address,std::uint64_t length,HostAddress& out) {
        if(length>128 || length<2)return std::int64_t(-22);out.size=static_cast<std::uint32_t>((std::min)(length,std::uint64_t(out.bytes.size())));
        if(!memory.CopyIn(out.bytes.data(),address,out.size))return std::int64_t(-14);
        std::uint16_t family=0;std::memcpy(&family,out.bytes.data(),2);
        return (family==2 && length<16) || (family==10 && length<28)?std::int64_t(-22):std::int64_t(0);
    };
    auto addressSpace=[&](std::uint64_t address,std::uint64_t lengthPointer,std::uint32_t& capacity) {
        if(!address){capacity=0;return std::int64_t(0);}
        if(!memory.CopyIn(&capacity,lengthPointer,4) || !memory.CopyOut(lengthPointer,&capacity,4))return std::int64_t(-14);
        if(static_cast<std::int32_t>(capacity)<0)return std::int64_t(-22);
        std::array<unsigned char,28> probe{};const auto n=(std::min)(std::size_t(capacity),probe.size());
        return n && (!memory.CopyIn(probe.data(),address,n) || !memory.CopyOut(address,probe.data(),n))?std::int64_t(-14):std::int64_t(0);
    };
    auto copyAddress=[&](const HostAddress& from,std::uint64_t address,std::uint64_t lengthPointer,std::uint32_t capacity) {
        if(!address)return true;const auto size=(std::min)(from.size,capacity);
        return (!size || memory.CopyOut(address,from.bytes.data(),size)) && memory.CopyOut(lengthPointer,&from.size,4);
    };
    if(frame.rax==72 && (frame.rsi==3 || frame.rsi==4)) {
        if(frame.rsi==3)result=2|(socket->nonblocking?0x800:0);
        else if(frame.rdx&~0x88803ULL)result=-95; // musl adds O_LARGEFILE.
        else {socket->nonblocking=(frame.rdx&0x800)!=0;result=0;}return true;
    }
    if(frame.rax==16 && (frame.rsi==0x541b || frame.rsi==0x5421)) {
        std::uint32_t value=0;if(!memory.CopyIn(&value,frame.rdx,4) || !memory.CopyOut(frame.rdx,&value,4)){result=-14;return true;}
        if(frame.rsi==0x5421){socket->nonblocking=value!=0;result=0;}else {result=socket->Available(value);if(!result && !memory.CopyOut(frame.rdx,&value,4))result=-14;}return true;
    }
    if(frame.rax==42 || frame.rax==49) {
        HostAddress address;result=readAddress(frame.rsi,frame.rdx,address);if(result)return true;
        if(frame.rax==49)result=socket->Bind(address);
        else {
            const bool retry=networkWait_ && pinnedSlot_==slot && pinnedSyscall_==42;
            result=socket->Connect(address,retry);
            if((result==-115 && !socket->nonblocking) || (retry && result==-11)) {result=WaitNetwork(slot,4,socket);if(!ioPending_ && result==-11)result=-115;}
        }
        return true;
    }
    if(frame.rax==50){result=socket->Listen(static_cast<std::int32_t>(frame.rsi));return true;}
    if(frame.rax==48){result=socket->Shutdown(static_cast<int>(frame.rsi));return true;}
    if(frame.rax==51 || frame.rax==52) {
        std::uint32_t capacity=0;result=addressSpace(frame.rsi,frame.rdx,capacity);if(result)return true;
        if(!frame.rsi){result=-14;return true;}HostAddress address;result=socket->Name(frame.rax==52,address);
        if(!result && !copyAddress(address,frame.rsi,frame.rdx,capacity))result=-14;return true;
    }
    if(frame.rax==43 || frame.rax==288) {
        const auto flags=frame.rax==288?static_cast<std::uint32_t>(frame.r10):0u;if(flags&~0x80800U){result=-22;return true;}
        std::uint32_t capacity=0;result=addressSpace(frame.rsi,frame.rdx,capacity);if(result)return true;
        if(std::find(files_->descriptors.begin(),files_->descriptors.end(),-1)==files_->descriptors.end()){result=-24;return true;}
        HostAddress address;auto accepted=socket->Accept(address,result);
        if(accepted) {accepted->nonblocking=(flags&0x800)!=0;result=InstallNetwork(accepted,(flags&0x80000)!=0);if(result>=0 && !copyAddress(address,frame.rsi,frame.rdx,capacity))result=-14;}
        else if(result==-11)result=WaitNetwork(slot,1,socket);
        RefreshHostEdges(identity,result==-11?1:0);return true;
    }
    if(frame.rax==54 || frame.rax==55) {
        const auto level=static_cast<int>(frame.rsi),name=static_cast<int>(frame.rdx);std::uint32_t capacity=0;
        if(frame.rax==54) {
            if(frame.r8>65536){result=-22;return true;}std::vector<unsigned char> value(static_cast<std::size_t>(frame.r8));
            if(!value.empty() && !memory.CopyIn(value.data(),frame.r10,value.size())){result=-14;return true;}result=socket->SetOption(level,name,value);
        }else {
            if(!memory.CopyIn(&capacity,frame.r8,4) || !memory.CopyOut(frame.r8,&capacity,4)){result=-14;return true;}
            if(static_cast<std::int32_t>(capacity)<0){result=-22;return true;}
            std::vector<unsigned char> probe((std::min)(std::size_t(capacity),std::size_t(16)));
            if(!probe.empty() && (!memory.CopyIn(probe.data(),frame.r10,probe.size()) || !memory.CopyOut(frame.r10,probe.data(),probe.size()))){result=-14;return true;}
            std::vector<unsigned char> value;result=socket->GetOption(level,name,value);
            if(!result) {const auto size=static_cast<std::uint32_t>((std::min)(value.size(),std::size_t(capacity)));if((size && !memory.CopyOut(frame.r10,value.data(),size)) || !memory.CopyOut(frame.r8,&size,4))result=-14;}
        }
        return true;
    }
    const bool receive=frame.rax==0 || frame.rax==19 || frame.rax==45 || frame.rax==47;
    const bool send=frame.rax==1 || frame.rax==20 || frame.rax==44 || frame.rax==46;
    if(!receive && !send)return false;
    struct Vector{std::uint64_t address,length;};
    struct Header{std::uint64_t name;std::uint32_t nameLength,pad;std::uint64_t vectors,count,control,controlLength;std::uint32_t flags,pad2;};
    static_assert(sizeof(Header)==56,"Linux x64 msghdr ABI");Header header{};std::vector<Vector> vectors;HostAddress address;
    const bool message=frame.rax==46 || frame.rax==47,vector=frame.rax==19 || frame.rax==20;
    std::uint64_t outputAddress=0,outputLength=0;std::uint32_t addressCapacity=0;int flags=0;
    if(message) {
        if(!memory.CopyIn(&header,frame.rsi,sizeof header) || (receive && !memory.CopyOut(frame.rsi,&header,sizeof header))){result=-14;return true;}
        if(header.count>1024 || header.controlLength>65536){result=-22;return true;}
        if(send && header.controlLength){result=-95;return true;}
        vectors.resize(static_cast<std::size_t>(header.count));if(!vectors.empty() && !memory.CopyIn(vectors.data(),header.vectors,vectors.size()*sizeof(Vector))){result=-14;return true;}
        flags=static_cast<int>(frame.rdx);outputAddress=header.name;addressCapacity=header.nameLength;
        if(send && header.name){result=readAddress(header.name,header.nameLength,address);if(result)return true;}
        if(receive && header.name) {std::array<unsigned char,28> probe{};const auto n=(std::min)(probe.size(),std::size_t(header.nameLength));if(n && (!memory.CopyIn(probe.data(),header.name,n) || !memory.CopyOut(header.name,probe.data(),n))){result=-14;return true;}}
    }else if(vector) {
        if(frame.rdx>1024){result=-22;return true;}vectors.resize(static_cast<std::size_t>(frame.rdx));if(!vectors.empty() && !memory.CopyIn(vectors.data(),frame.rsi,vectors.size()*sizeof(Vector))){result=-14;return true;}
    }else {
        vectors.push_back({frame.rsi,frame.rdx});flags=frame.rax==44 || frame.rax==45?static_cast<int>(frame.r10):0;
        if(frame.rax==44 && frame.r8){result=readAddress(frame.r8,frame.r9,address);if(result)return true;}
        if(frame.rax==45){outputAddress=frame.r8;outputLength=frame.r9;result=addressSpace(outputAddress,outputLength,addressCapacity);if(result)return true;}
    }
    std::size_t total=0;for(const auto& v:vectors){if(v.length>1024*1024-total){result=-90;return true;}total+=static_cast<std::size_t>(v.length);}
    if(!total && (vector || frame.rax==0 || frame.rax==1)){result=0;return true;}
    std::vector<unsigned char> bytes(total?total:1);std::size_t at=0;
    for(const auto& v:vectors) {const auto n=static_cast<std::size_t>(v.length);if(n && (!memory.CopyIn(bytes.data()+at,v.address,n) || (receive && !memory.CopyOut(v.address,bytes.data()+at,n)))){result=-14;return true;}at+=n;}
    std::uint32_t messageFlags=0;
    bool accumulated=false;
    if(receive && (flags&0x100)) {
        ReceiveShape shape;for(const auto& v:vectors)shape.targets.push_back({v.address,v.length});
        shape.name=outputAddress;shape.nameCapacity=addressCapacity;shape.lengthPointer=outputAddress?outputLength:0;
        if(message){shape.headerAddress=frame.rsi;std::memcpy(&shape.header,&header,sizeof header);}
        ReceiveMeta meta;
        auto probe=[&](unsigned char* data,std::size_t size,unsigned probeFlags,ReceiveMeta& out){
            HostAddress from;std::uint32_t outputFlags=0;
            const auto n=(probeFlags&2)?socket->PeekAll(data,size,probeFlags,from,outputFlags):socket->Receive(data,size,probeFlags,from,outputFlags);
            if(n>=0){std::copy(from.bytes.begin(),from.bytes.end(),out.name.begin());out.nameLength=from.size;out.flags=outputFlags;}return n;
        };
        accumulated=ReceiveAll(slot,IoDescriptor(slot),static_cast<unsigned>(flags),bytes.data(),total,shape,meta,probe,result);
        if(accumulated && result>=0){std::copy_n(meta.name.begin(),address.bytes.size(),address.bytes.begin());address.size=meta.nameLength;messageFlags=meta.flags;}
    }
    if(receive && !accumulated)result=socket->Receive(bytes.data(),total,flags&~0x100,address,messageFlags);
    else if(send)result=socket->Send(bytes.data(),total,flags,address.size?&address:nullptr);
    if(result==-11 && !accumulated)result=WaitNetwork(slot,receive?1:4,socket,(flags&0x40)!=0);
    if(send && result==-32 && !(flags&0x4000))process_.QueueSignal(13,process_.ProcessId(),process_.uid,0);
    RefreshHostEdges(identity,result==-11?(receive?0x41u:0x104u):0);
    if(result<0 || send)return true;
    auto left=(std::min)(total,static_cast<std::size_t>(result));at=0;
    if(!(accumulated && (flags&0x20)))for(const auto& v:vectors){const auto n=(std::min)(static_cast<std::size_t>(v.length),left);if(n && !memory.CopyOut(v.address,bytes.data()+at,n)){result=-14;return true;}at+=n;left-=n;if(!left)break;}
    if(message) {if(header.name){const auto n=(std::min)(address.size,header.nameLength);if(n && !memory.CopyOut(header.name,address.bytes.data(),n)){result=-14;return true;}header.nameLength=address.size;}header.controlLength=0;header.flags=messageFlags;if(!memory.CopyOut(frame.rsi,&header,sizeof header))result=-14;}
    else if(outputAddress && !copyAddress(address,outputAddress,outputLength,addressCapacity))result=-14;
    return true;
}
} } }
