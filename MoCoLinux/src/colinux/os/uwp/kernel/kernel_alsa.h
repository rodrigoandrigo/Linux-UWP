/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
namespace moco { namespace uwp { namespace kernel {
inline bool KernelSyscalls::Alsa(const X64SyscallFrame& frame,UserAddressSpace& memory,std::int64_t& result) {
    const auto slot=static_cast<std::int32_t>(frame.rdi);if(slot<0 || slot>=64)return false;
    const auto identity=pinnedFd_>=0 && pinnedSlot_==slot && pinnedSyscall_==frame.rax?pinnedIdentity_:files_->identities[slot];
    if(!identity || !identity->alsa)return false;const auto alsa=identity->alsa;
    if(frame.rax==5) {X64Stat stat{};stat.mode=0020666;stat.links=1;stat.specialDevice=DeviceNumber(116,alsa->IsControl()?0:16);stat.blockSize=4096;result=memory.CopyOut(frame.rsi,&stat,sizeof stat)?0:-14;return true;}
    if(frame.rax==72 && (frame.rsi==3 || frame.rsi==4)) {
        if(frame.rsi==3)result=2|(alsa->nonblocking?0x800:0);
        else if(frame.rdx&~0x88803ULL)result=-95;else {alsa->nonblocking=(frame.rdx&0x800)!=0;result=0;}return true;
    }
    auto wait=[&](bool drain) {
        if(alsa->nonblocking || !cooperative_)return std::int64_t(-11);
        const auto error=PinIo(slot,IoDescriptor(slot));if(error)return error;
        WaitForIo(slot,drain?0x2000:4);return std::int64_t(-11);
    };
    if(frame.rax==16) {
        const auto command=static_cast<std::uint32_t>(frame.rsi);
        if(command==0x5421){int value=0;if(!memory.CopyIn(&value,frame.rdx,4))result=-14;else {alsa->nonblocking=value!=0;result=0;}return true;}
        std::array<std::uint64_t,76> storage{};const auto direction=command>>30,size=(command>>16)&0x3fffU;
        if(size>sizeof(storage)){result=-25;return true;}
        const bool transfer=command==0x40184150;
        const bool pause=command==0x40044145;
        if(pause){if(frame.rdx>1){result=-22;return true;}storage[0]=frame.rdx;}
        else if((direction || size) && size && !memory.CopyIn(storage.data(),frame.rdx,size)){result=-14;return true;}
        if(!pause && ((direction&2) || transfer) && size && !memory.CopyOut(frame.rdx,storage.data(),size)){result=-14;return true;}
        if(transfer) {
            auto& x=*reinterpret_cast<alsa::Transfer*>(storage.data());
            if(alsa->IsControl()){result=-25;return true;}
            if(x.frames>262144/alsa->FrameBytes()){result=-22;return true;}
            std::vector<unsigned char> bytes(static_cast<std::size_t>(x.frames*alsa->FrameBytes()));
            if(!bytes.empty() && !memory.CopyIn(bytes.data(),x.buffer,bytes.size())){result=-14;return true;}
            alsa::Time now{};ReadClock(alsa->Clock(),now.seconds,now.nanoseconds);result=alsa->Write(bytes.data(),bytes.size(),now);if(result==-11)result=wait(false);
            if(result>=0){x.result=result/alsa->FrameBytes();result=memory.CopyOut(frame.rdx,&x,sizeof x)?0:-14;}
        }else {
            alsa::Time now{};ReadClock(alsa->Clock(),now.seconds,now.nanoseconds);
            result=alsa->Control(command,storage.data(),now);
            if(result==-11 && command==0x4144)result=wait(true);
            if(!result && (direction&2) && size && !memory.CopyOut(frame.rdx,storage.data(),size))result=-14;
        }
        RefreshHostEdges(identity);return true;
    }
    if(frame.rax==1 || frame.rax==20) {
        if(alsa->IsControl()){result=-9;return true;}
        struct Vector{std::uint64_t address,length;};std::vector<Vector> vectors;
        if(frame.rax==20){if(frame.rdx>1024){result=-22;return true;}vectors.resize(static_cast<std::size_t>(frame.rdx));if(!vectors.empty() && !memory.CopyIn(vectors.data(),frame.rsi,vectors.size()*sizeof(Vector))){result=-14;return true;}}
        else vectors.push_back({frame.rsi,frame.rdx});
        std::size_t total=0;for(const auto& v:vectors){if(v.length>262144-total){result=-22;return true;}total+=static_cast<std::size_t>(v.length);}
        std::vector<unsigned char> bytes(total);std::size_t at=0;for(const auto& v:vectors){if(v.length && !memory.CopyIn(bytes.data()+at,v.address,static_cast<std::size_t>(v.length))){result=-14;return true;}at+=static_cast<std::size_t>(v.length);}
        alsa::Time now{};ReadClock(alsa->Clock(),now.seconds,now.nanoseconds);result=alsa->Write(bytes.data(),total,now);if(result==-11)result=wait(false);RefreshHostEdges(identity);return true;
    }
    if(frame.rax==0 || frame.rax==19){result=-9;return true;}
    if(frame.rax==8){result=-29;return true;}
    if(frame.rax==17 || frame.rax==18 || frame.rax==74 || frame.rax==75 || frame.rax==77 || frame.rax==217){result=-95;return true;}
    return false;
}
} } }
