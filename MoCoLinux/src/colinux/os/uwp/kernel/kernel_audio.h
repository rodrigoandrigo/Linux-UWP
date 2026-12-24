/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
// Uses the existing open description, pins, task waits and host epoll machinery.
namespace moco { namespace uwp { namespace kernel {
inline bool KernelSyscalls::Audio(const X64SyscallFrame& frame,UserAddressSpace& memory,std::int64_t& result) {
    const auto slot=static_cast<std::int32_t>(frame.rdi);if(slot<0 || slot>=64)return false;
    const auto identity=pinnedFd_>=0 && pinnedSlot_==slot && pinnedSyscall_==frame.rax?pinnedIdentity_:files_->identities[slot];
    if(!identity || !identity->audio || identity->alsa)return false;const auto audio=identity->audio;
    if(frame.rax==32 || frame.rax==33 || frame.rax==292)return false;
    if(frame.rax==5) {
        X64Stat stat{};stat.mode=0020000|0222;stat.links=1;stat.specialDevice=DeviceNumber(14,3);stat.blockSize=4096;
        result=memory.CopyOut(frame.rsi,&stat,sizeof stat)?0:-14;return true;
    }
    if(frame.rax==72) {
        if(frame.rsi!=3 && frame.rsi!=4)return false;
        if(frame.rsi==3)result=1|(audio->nonblocking?0x800:0);
        else if(frame.rdx&~0x88801ULL)result=-95;else {audio->nonblocking=(frame.rdx&0x800)!=0;result=0;}return true;
    }
    auto wait=[&](bool drain) {
        if(audio->nonblocking || !cooperative_)return std::int64_t(-11);
        const auto error=PinIo(slot,IoDescriptor(slot));if(error)return error;
        WaitForIo(slot,drain?0x2000:4);return std::int64_t(-11);
    };
    if(frame.rax==3) {
        // Release the fd number before waiting, while the existing I/O pin
        // retains the voice. A retry must never close a reused table slot.
        if(pinnedFd_>=0 && pinnedSlot_==slot && pinnedSyscall_==3) {
            int unused=0;result=audio->Control(0x5001,&unused);if(result==-11)result=wait(true);return true;
        }
        if(identity.use_count()!=2 || audio->nonblocking || !cooperative_)return false;
        int unused=0;const auto drained=audio->Control(0x5001,&unused);if(drained!=-11)return false;
        result=PinIo(slot,IoDescriptor(slot));if(result)return true;
        result=Call(57,files_->descriptors[slot]);if(result)return true;
        files_->descriptors[slot]=-1;files_->closeOnExec[slot]=false;files_->identities[slot].reset();files_->offsets[slot].reset();files_->epolls[slot].reset();
        WaitForIo(slot,0x2000);result=-11;return true;
    }
    if(frame.rax==16) {
        const auto command=static_cast<std::uint32_t>(frame.rsi);
        if(command==0x5421) {
            int value=0;if(!memory.CopyIn(&value,frame.rdx,sizeof value))result=-14;
            else {audio->nonblocking=value!=0;result=0;}return true;
        }
        std::array<int,4> value{};
        const auto direction=(command>>30)&3U,size=(command>>16)&0x3fffU;
        if(size>sizeof(value)){result=-25;return true;}
        if((direction&1) && size && !memory.CopyIn(value.data(),frame.rdx,size)){result=-14;return true;}
        // Probe outputs before changing device state or consuming counters.
        if((direction&2) && size && (!memory.CopyIn(value.data(),frame.rdx,size) || !memory.CopyOut(frame.rdx,value.data(),size))){result=-14;return true;}
        result=audio->Control(command,value.data());
        if(result==-11 && command==0x5001)result=wait(true);
        if(!result && (direction&2) && size && !memory.CopyOut(frame.rdx,value.data(),size))result=-14;
        RefreshHostEdges(identity);return true;
    }
    if(frame.rax==1 || frame.rax==20) {
        struct Vector{std::uint64_t address,length;};std::vector<Vector> vectors;
        if(frame.rax==20) {
            if(frame.rdx>1024){result=-22;return true;}vectors.resize(static_cast<std::size_t>(frame.rdx));
            if(!vectors.empty() && !memory.CopyIn(vectors.data(),frame.rsi,vectors.size()*sizeof(Vector))){result=-14;return true;}
        }else vectors.push_back({frame.rsi,frame.rdx});
        std::size_t total=0;for(const auto& v:vectors){if(v.length>1024*1024-total){result=-22;return true;}total+=static_cast<std::size_t>(v.length);}
        std::vector<unsigned char> bytes(total);std::size_t at=0;
        for(const auto& v:vectors){if(v.length && !memory.CopyIn(bytes.data()+at,v.address,static_cast<std::size_t>(v.length))){result=-14;return true;}at+=static_cast<std::size_t>(v.length);}
        result=audio->Write(bytes.data(),bytes.size());if(result==-11)result=wait(false);RefreshHostEdges(identity);return true;
    }
    // Let fd-independent operations (including poll/epoll) reach their handlers.
    if(frame.rax==7 || frame.rax==232 || frame.rax==233 || frame.rax==271 || frame.rax==281)return false;
    if(frame.rax==0 || frame.rax==19){result=-9;return true;}
    if(frame.rax==8){result=-29;return true;}
    if(frame.rax==74 || frame.rax==75){result=-22;return true;}
    // Only intercept operations whose first argument is an fd. Other syscalls
    // can coincidentally have the same integer as the playback descriptor.
    if(frame.rax==77 || frame.rax==17 || frame.rax==18 || frame.rax==295 || frame.rax==296 || frame.rax==217){result=-95;return true;}
    return false;
}
} } }
