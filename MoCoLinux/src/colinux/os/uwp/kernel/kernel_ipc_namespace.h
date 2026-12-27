/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
namespace moco { namespace uwp { namespace kernel {
inline bool KernelSyscalls::IpcNamespacePath(const X64SyscallFrame& f,UserAddressSpace& memory,std::int64_t& result){
    const bool opening=f.rax==2||f.rax==257,link=f.rax==89||f.rax==267;if(!opening&&!link)return false;
    const auto address=f.rax==2||f.rax==89?f.rdi:f.rsi;
    std::string path;for(unsigned i=0;i<128;++i){char c=0;if(address>UINT64_MAX-i||!memory.CopyIn(&c,address+i,1))return false;if(!c)break;path+=c;}
    if(path.size()<13||path.compare(0,6,"/proc/")||path.size()<7||path.compare(path.size()-7,7,"/ns/ipc"))return false;
    const auto who=path.substr(6,path.size()-13);KernelSyscalls* target=nullptr;
    if(who=="self"||who=="thread-self")target=this;
    else {std::uint64_t pid=0;bool valid=!who.empty();for(char c:who){if(c<'0'||c>'9'||pid>0x7fffffffU/10){valid=false;break;}pid=pid*10+unsigned(c-'0');}if(valid)for(auto b:nativeBackends)if(b->process_.pid==pid){target=b;break;}}
    if(!target){result=-2;return true;}
    if(link){const auto out=f.rax==89?f.rsi:f.rdx,size=f.rax==89?f.rdx:f.r10;if(!size){result=-22;return true;}const auto name="ipc:["+std::to_string(target->ipcSpace_->id)+"]";const auto bytes=static_cast<std::size_t>((std::min)(size,std::uint64_t(name.size())));result=memory.CopyOut(out,name.data(),bytes)?static_cast<std::int64_t>(bytes):-14;return true;}
    const auto flags=f.rax==2?f.rsi:f.rdx;if(flags&3){result=-13;return true;}if(flags&~(0x80000ULL|0x200000|0x8000|0x100)){result=-22;return true;}
    std::size_t slot=0;while(slot<64&&files_->descriptors[slot]!=-1)++slot;if(slot==64){result=-24;return true;}
    auto identity=std::make_shared<DescriptorIdentity>();identity->ipcNamespace=target->ipcSpace_;IpcScope scope(target->ipcSpace_);if(scope.error){result=scope.error;return true;}
    const auto fd=Call(-0x4d4f4356LL,4);if(fd<0){result=fd;return true;}
    files_->descriptors[slot]=fd;files_->identities[slot]=std::move(identity);files_->closeOnExec[slot]=(flags&0x80000)!=0;files_->epolls[slot].reset();files_->offsets[slot].reset();result=slot;return true;
}
} } }
