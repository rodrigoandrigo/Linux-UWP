/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
namespace moco { namespace uwp { namespace kernel {
inline bool KernelSyscalls::Drm(const X64SyscallFrame& frame,UserAddressSpace& memory,std::int64_t& result){
    const auto slot=static_cast<std::int32_t>(frame.rax==9?frame.r8:frame.rdi);if(slot<0 || slot>=64)return false;
    const auto identity=pinnedFd_>=0 && pinnedSlot_==slot && pinnedSyscall_==frame.rax?pinnedIdentity_:files_->identities[slot];
    if(!identity || !identity->drm)return false;const auto drm=identity->drm;
    if(frame.rax==16){result=drm->Control(static_cast<std::uint32_t>(frame.rsi),frame.rdx,memory);RefreshHostEdges(identity);return true;}
    if(frame.rax==9){
        const auto flags=frame.r10&~0x100000ULL;
        if(flags!=1 || !frame.rsi || frame.r9%4096 || (frame.rdx&~3ULL)){result=-22;return true;}
        const auto buffer=drm->Mapping(frame.r9,frame.rsi);if(!buffer){result=-22;return true;}
        result=memory.MapFile(frame.rdi,frame.rsi,static_cast<unsigned>(frame.rdx),true,0,buffer,true,(frame.r10&0x100000)!=0);return true;
    }
    if(frame.rax==5){X64Stat stat{};stat.mode=0020660;stat.links=1;stat.specialDevice=DeviceNumber(226,0);stat.blockSize=4096;result=memory.CopyOut(frame.rsi,&stat,sizeof stat)?0:-14;return true;}
    if(frame.rax==72 && (frame.rsi==3 || frame.rsi==4)){
        if(frame.rsi==3)result=2|(drm->nonblocking?0x800:0);
        else if(frame.rdx&~0x88802ULL)result=-95;else{drm->nonblocking=(frame.rdx&0x800)!=0;result=0;}return true;
    }
    if(frame.rax==0){
        if(!frame.rdx){result=0;return true;}result=drm->Read(frame.rsi,static_cast<std::size_t>(frame.rdx),memory);
        if(result==-11 && !drm->nonblocking && cooperative_){const auto error=PinIo(slot,IoDescriptor(slot));if(error)result=error;else WaitForIo(slot,1);}
        RefreshHostEdges(identity);return true;
    }
    if(frame.rax==1 || frame.rax==20 || frame.rax==17 || frame.rax==18 || frame.rax==77 || frame.rax==74 || frame.rax==75){result=-22;return true;}
    if(frame.rax==8){result=-29;return true;}
    return false;
}
} } }
