/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "kernel_syscalls.h"
#include "mount_options.h"
#include "../user/d3d12_bridge.h"
#include "lkl_host_ops.h"
#include "stat_abi.h"
#include "lkl_disk.h"
#include "lkl_host_api.h"
#include "../user/diagnostic_log.h"
#include "../user/process_diagnostics.h"
#include "../user/user_devices.h"
#include "../user/native_host.h"
#include <algorithm>
#include <cstring>
#include <new>
#include <string>
#include <vector>
#include <map>
extern "C" int64_t lkl_syscall(int64_t, int64_t*);
#include "kernel_notifications.h"
#include "kernel_host_io.h"
#include "kernel_network.h"
#include "kernel_alsa.h"
#include "kernel_audio.h"
#include "kernel_drm.h"
namespace moco { namespace uwp { namespace kernel {
namespace {
std::size_t backendCount=0;
std::vector<KernelSyscalls*> nativeBackends;
std::map<std::uint64_t,std::weak_ptr<NativeProcessState::Terminal>> nativeTerminals;
std::int64_t MappingCall(std::int64_t number,std::int64_t a=0,std::int64_t b=0,std::int64_t c=0,std::int64_t d=0,std::int64_t e=0) {
    std::int64_t args[]={a,b,c,d,e,0}; return lkl_syscall(number,args);
}
std::string ProcPath(std::int64_t fd,std::array<std::uint64_t,4>* details=nullptr) {
    char path[4096]{};std::array<std::uint64_t,4> info{};
    if(MappingCall(-0x4d4f4354LL,fd,reinterpret_cast<std::int64_t>(path),sizeof path,reinterpret_cast<std::int64_t>(info.data())))return {};
    if(details)*details=info;return path;
}
class LklMappedFile final : public UserMappedFile {
    std::int64_t fd_;
public:
    explicit LklMappedFile(std::int64_t fd):fd_(fd) {Statx stat{};const char empty[]="";if(!MappingCall(291,fd_,reinterpret_cast<std::int64_t>(empty),0x1000,0x7ff,reinterpret_cast<std::int64_t>(&stat))){inode=stat.inode;device=DeviceNumber(stat.filesystemMajor,stat.filesystemMinor);}}
    ~LklMappedFile() override { MappingCall(57,fd_); }
    std::string ProcPath() override {return kernel::ProcPath(fd_);}
    std::int64_t Size(std::uint64_t& size) override {
        Statx data{}; const char empty[]="";
        const auto error=MappingCall(291,fd_,reinterpret_cast<std::int64_t>(empty),0x1000,0x7ff,reinterpret_cast<std::int64_t>(&data));
        if(!error) size=data.size;
        return error;
    }
    std::int64_t Read(std::uint64_t offset,void* data,std::size_t bytes) override { return MappingCall(67,fd_,reinterpret_cast<std::int64_t>(data),bytes,offset); }
    std::int64_t Write(std::uint64_t offset,const void* data,std::size_t bytes) override { return MappingCall(68,fd_,reinterpret_cast<std::int64_t>(data),bytes,offset); }
    std::int64_t Flush() override { return MappingCall(82,fd_); }
};
}
std::shared_ptr<UserMappedFile> KernelSyscalls::PinProcFile(const std::string& path) {
    NativeServicesLock servicesLock(NativeServicesMutex());
    if(path.empty() || path[0]!='/')return nullptr;
    const auto fd=Call(56,-100,reinterpret_cast<std::int64_t>(path.c_str()),0x80000);if(fd<0)return nullptr;
    std::shared_ptr<LklMappedFile> file;try{file=std::make_shared<LklMappedFile>(fd);}catch(...){Call(57,fd);throw;}Statx stat{};const char empty[]="";
    if(!Call(291,fd,reinterpret_cast<std::int64_t>(empty),0x1000,0x7ff,reinterpret_cast<std::int64_t>(&stat))){file->inode=stat.inode;file->device=DeviceNumber(stat.filesystemMajor,stat.filesystemMinor);}return file;
}
std::shared_ptr<const NativeProcFiles> KernelSyscalls::ProcFiles(bool refresh) {
    NativeServicesLock servicesLock(NativeServicesMutex());
    if(!refresh)return procFiles_;
    auto view=std::make_shared<NativeProcFiles>();view->cwd=kernel::ProcPath(fs_->directory);
    for(unsigned slot=0;slot<64;++slot){const auto fd=files_->descriptors[slot];if(fd==-1)continue;
        NativeProcFd item;item.number=slot;const auto identity=files_->identities[slot];std::array<std::uint64_t,4> info{};
        if(fd>=0){item.target=kernel::ProcPath(fd,&info);item.flags=info[0]&~0x80000ULL;item.position=info[1];item.inode=info[2];}
        else {item.target=fd==-2?"/dev/fb0":fd==-3?"/dev/input/event0":fd==-4?"anon_inode:[moco-console-in]":"anon_inode:[moco-console-out]";item.flags=fd==-2||fd==-5?1:fd==-3?0x800:input_->consoleReadNonblocking?0x800:0;}
        if(identity){
            if(identity->ipcNamespace)item.target="ipc:["+std::to_string(identity->ipcNamespace->id)+"]";
            if(identity->signal){item.target="anon_inode:[signalfd]";item.flags&=~3ULL;}
            if(identity->network){item.target="anon_inode:[moco-network]";item.flags=2|(identity->network->nonblocking?0x800:0);}
            else if(identity->drm){item.target="/dev/dri/card0";item.flags=2|(identity->drm->nonblocking?0x800:0);}
            else if(identity->alsa){item.target=identity->alsa->IsControl()?"/dev/snd/controlC0":"/dev/snd/pcmC0D0p";item.flags=2|(identity->alsa->nonblocking?0x800:0);}
            else if(identity->audio){item.target="/dev/dsp";item.flags=1|(identity->audio->nonblocking?0x800:0);}
        }
        if(identity&&(identity->drm||identity->alsa||identity->audio))item.inode=0;
        if(files_->closeOnExec[slot])item.flags|=0x80000;if(files_->offsets[slot])item.position=*files_->offsets[slot];view->files.push_back(std::move(item));
    }
    procFiles_=view;return view;
}
std::uint32_t KernelSyscalls::ProcRequest(const X64SyscallFrame& f,UserAddressSpace& memory,std::string* resolved) {
    std::uint64_t address=0;std::int64_t dir=-100;
    switch(f.rax){case 2:case 4:case 6:case 80:case 89:address=f.rdi;break;case 257:case 262:case 267:case 332:address=f.rsi;dir=static_cast<std::int32_t>(f.rdi);break;
    case 0:case 5:case 17:case 19:case 78:case 217:{const auto slot=static_cast<std::int32_t>(f.rdi);return slot>=0&&slot<64&&files_->identities[slot]?files_->identities[slot]->procPid:0;}default:return 0;}
    std::string path;for(unsigned i=0;i<4096;++i){char c=0;if(address>UINT64_MAX-i||!memory.CopyIn(&c,address+i,1))return 0;if(!c)break;path+=c;}
    if(path.empty()){if(dir>=0&&dir<64&&files_->identities[dir])return files_->identities[dir]->procPid;return 0;}
    if(path[0]!='/'){std::int64_t anchor=fs_->directory;if(dir!=-100){if(dir<0||dir>=64)return 0;anchor=files_->descriptors[dir];if(anchor<0)return 0;}const auto base=kernel::ProcPath(anchor);if(base.empty())return 0;path=base+(base=="/"?"":"/")+path;}
    if(resolved)*resolved=path;
    if(path.compare(0,6,"/proc/"))return 0;
    const auto at=path.find('/',6);if(at==std::string::npos)return 0;const auto name=path.substr(6,at-6);const auto leaf=path.substr(at+1);
    if(leaf!="fd"&&leaf!="fdinfo"&&leaf!="cwd"&&leaf!="root"&&leaf!="maps"&&leaf.find("/fd")==std::string::npos&&leaf.find("/maps")==std::string::npos&&leaf.find("/cwd")==std::string::npos&&leaf.find("/root")==std::string::npos&&leaf.compare(0,3,"fd/")&&leaf.compare(0,7,"fdinfo/"))return 0;
    if(name=="self")return process_.ProcessId();if(name=="thread-self")return process_.pid;
    std::uint64_t pid=0;for(auto c:name){if(c<'0'||c>'9'||pid>214748364)return 0;pid=pid*10+c-'0';}return static_cast<std::uint32_t>(pid);
}
bool KernelSyscalls::ProcMagic(const X64SyscallFrame& frame,UserAddressSpace& memory,std::int64_t& result){
    if(frame.rax!=2&&frame.rax!=257&&frame.rax!=4&&frame.rax!=262&&frame.rax!=80)return false;
    if(frame.rax==262&&(frame.r10&0x100))return false;
    std::string path;ProcRequest(frame,memory,&path);if(path.compare(0,6,"/proc/"))return false;
    std::vector<std::string> parts;std::size_t start=1;while(start<path.size()){const auto end=path.find('/',start);parts.push_back(path.substr(start,end==std::string::npos?end:end-start));if(end==std::string::npos)break;start=end+1;}
    if(parts.size()<3)return false;
    auto number=[](const std::string& text,std::uint32_t& value){value=0;if(text.empty())return false;for(auto c:text){if(c<'0'||c>'9'||value>214748364)return false;value=value*10+c-'0';}return value<=INT32_MAX;};
    std::uint32_t pid=0;if(parts[1]=="self")pid=process_.ProcessId();else if(parts[1]=="thread-self")pid=process_.pid;else if(!number(parts[1],pid))return false;
    std::size_t leaf=2;std::uint32_t group=0;
    if(parts[2]=="task"){if(parts.size()<5||!number(parts[3],group))return false;std::swap(pid,group);leaf=4;}
    const bool descriptor=parts[leaf]=="fd",cwd=parts[leaf]=="cwd",root=parts[leaf]=="root";
    if((!descriptor&&!cwd&&!root)||parts.size()!=leaf+(descriptor?2:1))return false;
    KernelSyscalls* target=nullptr;for(auto backend:nativeBackends)if(backend->process_.pid==pid&&(!group||backend->process_.ProcessId()==group)){target=backend;break;}
    if(!target){result=-2;return true;}
    std::uint32_t slot=0;if(descriptor&&(!number(parts[leaf+1],slot)||slot>=64||target->files_->descriptors[slot]==-1)){result=-2;return true;}
    auto actual=root?Call(56,-100,reinterpret_cast<std::int64_t>("/"),0x290000):cwd?target->fs_->directory:target->files_->descriptors[slot];
    struct Anchor {std::int64_t fd;bool close;~Anchor(){if(close&&fd>=0)MappingCall(57,fd);}} anchor{actual,root};
    if(frame.rax==4||frame.rax==262){const auto output=frame.rax==4?frame.rsi:frame.rdx;
        if(descriptor){X64SyscallFrame f;f.rax=5;f.rdi=slot;f.rsi=output;const auto caller=devices_?devices_->proc->caller.load():0;target->Invoke(f,memory,result);if(devices_)devices_->proc->caller.store(caller);}
        else {Statx value{};const char empty[]="";result=Call(291,actual,reinterpret_cast<std::int64_t>(empty),0x1000,0x7ff,reinterpret_cast<std::int64_t>(&value));if(!result){const auto stat=LegacyStat(value);result=memory.CopyOut(output,&stat,sizeof stat)?0:-14;}}
        return true;
    }
    if(frame.rax==80){if(actual<0){result=-20;return true;}const auto copy=Call(23,actual);if(copy<0){result=copy;return true;}result=Call(50,copy);if(result){Call(57,copy);return true;}if(fs_->directory>=0)Call(57,fs_->directory);fs_->directory=copy;return true;}
    const auto flags=frame.rax==2?frame.rsi:frame.rdx;if(flags&0x20000)return false;
    if(actual<0||(descriptor&&target->files_->identities[slot]&&(target->files_->identities[slot]->HostIo()||target->files_->identities[slot]->signal))){result=-6;return true;}
    if(flags>UINT32_MAX){result=-22;return true;}
    if(flags&0x10000){Statx stat{};const char empty[]="";result=Call(291,actual,reinterpret_cast<std::int64_t>(empty),0x1000,0x7ff,reinterpret_cast<std::int64_t>(&stat));if(result)return true;if((stat.mode&0170000)!=0040000){result=-20;return true;}}
    auto identity=descriptor&&target->files_->identities[slot]&&target->files_->identities[slot]->memfd?target->files_->identities[slot]:std::make_shared<DescriptorIdentity>();
    unsigned destination=0;while(destination<64&&files_->descriptors[destination]!=-1)++destination;if(destination==64){result=-24;return true;}
    result=Call(-0x4d4f4354LL,actual,0,0,0,static_cast<std::int64_t>(flags+1));if(result<0)return true;
    files_->descriptors[destination]=result;files_->closeOnExec[destination]=(flags&0x80000)!=0;files_->offsets[destination].reset();files_->epolls[destination].reset();
    files_->identities[destination]=std::move(identity);result=destination;return true;
}
KernelSyscalls::FsContext::~FsContext() {
    if (directory>=0) { std::int64_t args[]={directory,0,0,0,0,0}; lkl_syscall(57,args); }
}
KernelSyscalls::FileTable::~FileTable() {
    for (auto fd : descriptors) if (fd>=0) { std::int64_t args[]={fd,0,0,0,0,0}; lkl_syscall(57,args); }
}
std::shared_ptr<KernelSyscalls::FileTable> KernelSyscalls::CopyFiles(std::int64_t& error) {
    auto next=std::make_shared<FileTable>();
    next->identities=files_->identities; next->epolls=files_->epolls;
    next->offsets=files_->offsets; next->closeOnExec=files_->closeOnExec;
    for (std::size_t i=0;i<files_->descriptors.size();++i) {
        const auto source=files_->descriptors[i];
        const auto duplicate=source<0 ? source : Call(23,source);
        if (source>=0 && duplicate<0) { error=duplicate; return nullptr; }
        next->descriptors[i]=duplicate;
    }
    error=0; return next;
}
KernelSyscalls::TransferFile::~TransferFile() {
    if (anchor>=0) { std::int64_t args[]={anchor,0,0,0,0,0}; lkl_syscall(57,args); }
}
std::vector<std::unique_ptr<KernelSyscalls::TransferFile>>& KernelSyscalls::Transfers() {
    static std::vector<std::unique_ptr<TransferFile>> files; return files;
}
void KernelSyscalls::CleanTransfers() {
    auto& files=Transfers();
    for (auto i=files.begin();i!=files.end();) {
        auto& file=**i; std::int64_t info[2]{}, args[]={file.anchor,reinterpret_cast<std::int64_t>(info),0,0,0,0};
        std::int64_t hidden=1+(file.epoll ? 1 : 0);
        for (const auto& state : EpollRegistry()) if (const auto live=state.lock())
            for (const auto& watch : live->watches) if (watch->identity.lock()==file.identity) ++hidden;
        const auto error=lkl_syscall(-0x4d4f434fLL,args);
        if (error==-9 || (!error && info[1]<=hidden)) i=files.erase(i); else ++i;
    }
}
std::int64_t KernelSyscalls::TrackTransfer(std::int32_t slot) {
    if (slot<0 || slot>=64 || files_->descriptors[slot]==-1) return -9;
    if (files_->descriptors[slot]<0) return -95;
    std::int64_t info[2]{};
    const auto error=ContextCall(-0x4d4f434fLL,files_->descriptors[slot],reinterpret_cast<std::int64_t>(info));
    if (error) return error;
    auto& files=Transfers();
    for (const auto& file : files) if (file->key==info[0]) return 0;
    if (files.size()>=256) return -23;
    auto file=std::make_unique<TransferFile>(); files.reserve(files.size()+1);
    file->key=info[0]; file->identity=files_->identities[slot]; file->epoll=files_->epolls[slot]; file->offset=files_->offsets[slot];
    file->anchor=Call(23,files_->descriptors[slot]); if (file->anchor<0) return file->anchor;
    files.push_back(std::move(file)); return 0;
}
KernelSyscalls::EpollWatch::~EpollWatch() {
    if (anchor>=0) { std::int64_t args[]={anchor,0,0,0,0,0}; lkl_syscall(57,args); }
}
KernelSyscalls::EpollState::~EpollState() {
    if (control>=0) { std::int64_t args[]={control,0,0,0,0,0}; lkl_syscall(57,args); }
}
std::vector<std::weak_ptr<KernelSyscalls::EpollState>>& KernelSyscalls::EpollRegistry() {
    static std::vector<std::weak_ptr<EpollState>> states; return states;
}
void KernelSyscalls::CleanEpoll() {
    // The native scheduler serializes backend operations. Weak registration
    // avoids retaining an instance beyond its last guest descriptor. Prune all
    // instances before kernel I/O, including watches owned by another process:
    // hidden registration anchors must not delay pipe EOF after last close.
    auto& states=EpollRegistry();
    for (auto state=states.begin();state!=states.end();) {
        const auto live=state->lock();
        if (!live) { state=states.erase(state); continue; }
        auto& watches=live->watches;
        for (auto i=watches.begin();i!=watches.end();) {
            if ((*i)->identity.expired()) {
                std::int64_t args[]={live->control,2,(*i)->anchor,0,0,0}; lkl_syscall(21,args);
                i=watches.erase(i);
            } else ++i;
        }
        ++state;
    }
}
void KernelSyscalls::PumpTerminalSignals(){
    unsigned pty=0,signal=0;
    while(TakeKernelTtySignal(pty,signal)){
        const auto found=nativeTerminals.find(DeviceNumber(136+pty/256,pty%256));
        const auto tty=found==nativeTerminals.end()?nullptr:found->second.lock();
        if(!tty || !tty->session || !tty->foreground)continue;
        std::array<std::uint32_t,64> sent{};std::size_t count=0;
        for(auto backend:nativeBackends){auto& process=backend->process_;
            if(process.sessionId!=tty->session || process.groupId!=tty->foreground || std::find(sent.begin(),sent.begin()+count,process.ProcessId())!=sent.begin()+count)continue;
            if(signal==18 || process.Actions()[signal-1].handler!=1)process.QueueSignal(signal,0,0,128,true);
            sent[count++]=process.ProcessId();
        }
    }
}
KernelSyscalls::KernelSyscalls(UserDevices* devices) : devices_(devices) {
    NativeServicesLock servicesLock(NativeServicesMutex());
    if(!backendCount)ResetKernelTtySignals();
    files_->descriptors.fill(-1);
    files_->descriptors[0] = -4; // console input open description
    files_->descriptors[1] = files_->descriptors[2] = -5; // console output open description
    for (unsigned i=0;i<3;++i) files_->identities[i]=std::make_shared<DescriptorIdentity>();
    const char current[] = ".";
    fs_->directory = ContextCall(56, -100, reinterpret_cast<std::int64_t>(current), 0x290000); // O_PATH|O_DIRECTORY|O_CLOEXEC
    const auto mask=ContextCall(166,0);
    if (mask>=0) { fs_->mask=static_cast<std::uint32_t>(mask); ContextCall(166,mask); }
    const auto uid=ContextCall(174);if(uid>=0)process_.uid=static_cast<std::uint32_t>(uid);
    ipcSpace_=IpcNamespace::Root();ipcUndo_->space=ipcSpace_;
    ipcVm_->pid=ipcUndo_->pid=process_.ProcessId();
    nativeBackends.push_back(this);
    ++backendCount;
}
KernelSyscalls::~KernelSyscalls() {
    NativeServicesLock servicesLock(NativeServicesMutex());
    nativeBackends.erase(std::remove(nativeBackends.begin(),nativeBackends.end(),this),nativeBackends.end());
    if(process_.sessionLeader && process_.controllingTerminal && process_.controllingTerminal->session==process_.ProcessId())process_.controllingTerminal->session=process_.controllingTerminal->foreground=0;
    if(devices_) devices_->lifecycle.Unregister(process_.pid);
    ReleaseIoPin();
    for(const auto& identity:files_->identities)if(identity&&identity->mqueue){bool peer=false;for(auto b:nativeBackends)if(b->process_.ProcessId()==process_.ProcessId())peer=true;if(!peer)CloseMqueue(identity->mqueue);}
    ipcVm_.reset();ipcUndo_.reset();
    fs_.reset();
    files_.reset();
    if (!--backendCount) {Transfers().clear();} else CleanTransfers();
    CleanEpoll();
}
void KernelSyscalls::AdoptExec(UserSyscallBackend& source) noexcept {
    NativeServicesLock servicesLock(NativeServicesMutex());
    auto& caller=static_cast<KernelSyscalls&>(source);
    CancelIo();caller.CancelIo();
    using std::swap;swap(files_,caller.files_);swap(fs_,caller.fs_);swap(process_,caller.process_);
    swap(input_,caller.input_);swap(ipcSpace_,caller.ipcSpace_);swap(ipcVm_,caller.ipcVm_);swap(ipcUndo_,caller.ipcUndo_);
    swap(pending_,caller.pending_);procFiles_.reset();caller.procFiles_.reset();calls_+=caller.calls_;caller.calls_=0;
    // The replaced leader no longer owns the controlling terminal lifetime.
    caller.process_.sessionLeader=false;
}
std::int64_t KernelSyscalls::CommitExec()
{
    NativeServicesLock servicesLock(NativeServicesMutex());
    // Linux exec separates a CLONE_FILES table before applying FD_CLOEXEC.
    // Duplicate transactionally: any allocation/dup failure preserves sharing.
    if (files_.use_count()>1) {
        try {
            std::int64_t error=0; auto copy=CopyFiles(error);
            if (!copy) return error;
            files_=std::move(copy);
        } catch (const std::bad_alloc&) { return -12; }
    }
    ipcVm_=std::make_shared<IpcVm>();ipcVm_->pid=process_.ProcessId();
    for (std::size_t slot=0;slot<files_->descriptors.size();++slot) if (files_->closeOnExec[slot]) {
        if(files_->identities[slot])CloseMqueue(files_->identities[slot]->mqueue);
        if (files_->descriptors[slot]>=0) Call(57,files_->descriptors[slot]);
        files_->descriptors[slot]=-1; files_->closeOnExec[slot]=false; files_->offsets[slot].reset();
        files_->identities[slot].reset(); files_->epolls[slot].reset();
    }
    return 0;
}
void KernelSyscalls::WaitForIo(std::int32_t slot, std::int16_t events)
{
    interests_[0]={slot,events}; interestCount_=1; ioPoll_=false;
    ioTimer_=false;
    ioDeadline_=UINT64_MAX; ioPending_=true;
}
std::int64_t KernelSyscalls::CheckTtyAccess(std::int64_t fd,std::int32_t slot,bool reading,bool force){
    const auto tty=process_.controllingTerminal;
    if(!cooperative_ || !tty || tty->session!=process_.sessionId || !tty->foreground || tty->foreground==process_.groupId)return 0;
    Statx info{};const char empty[]="";
    if(Call(291,fd,reinterpret_cast<std::int64_t>(empty),0x1000,0x7ff,reinterpret_cast<std::int64_t>(&info)) || DeviceNumber(info.deviceMajor,info.deviceMinor)!=tty->device)return 0;
    std::array<unsigned char,36> termios{};const auto status=Call(29,fd,0x5401,reinterpret_cast<std::int64_t>(termios.data()));if(status)return status;
    std::uint32_t local=0;std::memcpy(&local,termios.data()+12,4);if(!reading && !force && !(local&0x100))return 0;
    const unsigned signal=reading?21:22;
    if(process_.Actions()[signal-1].handler==1 || (process_.mask&NativeProcessState::Bit(signal)))return reading?-5:0;
    bool parentInSession=false;
    for(auto child:nativeBackends)if(child->process_.groupId==process_.groupId && child->process_.sessionId==process_.sessionId)
        for(auto parent:nativeBackends)if(parent->process_.ProcessId()==child->process_.parentPid && parent->process_.sessionId==process_.sessionId && parent->process_.groupId!=process_.groupId)parentInSession=true;
    if(!parentInSession)return -5;
    for(auto peer:nativeBackends)if(peer->process_.sessionId==process_.sessionId && peer->process_.groupId==process_.groupId)peer->process_.QueueSignal(signal,0,0,128,true);
    const auto error=PinIo(slot,fd);if(error)return error;WaitForIo(slot,reading?1:4);return -11;
}
std::int64_t KernelSyscalls::IoCall(std::int64_t number, std::int64_t fd,
    std::int64_t buffer, std::int64_t count, std::int32_t slot, std::int16_t events,
    std::int64_t d, std::int64_t e, std::int64_t f)
{
    if(number==63 || number==64 || number==65 || number==66){const auto access=CheckTtyAccess(fd,slot,number==63 || number==65,false);if(access)return access;}
    if (!cooperative_) return Call(number,fd,buffer,count,d,e,f);
    const auto flags=ContextCall(25,fd,3);
    if (flags<0) return flags;
    const bool changed=(flags&0x800)==0;
    if (changed) { const auto error=ContextCall(25,fd,4,flags|0x800); if (error) return error; }
    if(networkWait_ && Monotonic100ns()>=ioDeadline_) {
        if(changed){const auto error=ContextCall(25,fd,4,flags);if(error)return error;}
        return -11;
    }
    const auto result=Call(number,fd,buffer,count,d,e,f);
    PumpTerminalSignals();
    if (changed) { const auto error=ContextCall(25,fd,4,flags); if (error) return error; }
    if (changed && result==-11) {
        const auto error=PinIo(slot,fd); if (error) return error;
        auto deadline=networkWait_?ioDeadline_:UINT64_MAX;
        if(!networkWait_ && (number==63 || number==65 || number==207 || number==212)) {
            std::array<std::int64_t,2> timeout{};std::uint32_t length=sizeof timeout;
            if(!Call(209,fd,1,20,reinterpret_cast<std::int64_t>(timeout.data()),reinterpret_cast<std::int64_t>(&length)) && (timeout[0] || timeout[1])) {
                const auto now=Monotonic100ns(),fraction=static_cast<std::uint64_t>(timeout[1])*10;
                const auto seconds=static_cast<std::uint64_t>(timeout[0]);
                const auto ticks=seconds>(UINT64_MAX-fraction)/10000000?UINT64_MAX:seconds*10000000+fraction;
                deadline=ticks>UINT64_MAX-now?UINT64_MAX:now+ticks;
            }
        }
        WaitForIo(slot,events);if(deadline!=UINT64_MAX){networkWait_=true;ioDeadline_=deadline;}
    }
    return result;
}
std::int64_t KernelSyscalls::IoDescriptor(std::int32_t slot) const {
    return pinnedFd_>=0 && slot==pinnedSlot_ && activeSyscall_==pinnedSyscall_ ? pinnedFd_ : files_->descriptors[slot];
}
std::int64_t KernelSyscalls::PinIo(std::int32_t slot,std::int64_t fd) {
    if (pinnedFd_>=0) return 0;
    const auto duplicate=ContextCall(23,fd); if (duplicate<0) return duplicate;
    pinnedFd_=duplicate; pinnedSlot_=slot; pinnedSyscall_=activeSyscall_;
    pinnedIdentity_=files_->identities[slot]; pinnedEpoll_=files_->epolls[slot]; return 0;
}
// MSG_WAITALL is a task wait, never a blocking call on the shared LKL host.
// Ancillary/record boundaries complete immediately so no received fd lives in
// a suspended translation buffer. Datagram and nonblocking paths stay atomic.
bool KernelSyscalls::ReceiveAll(std::int32_t slot,std::int64_t fd,unsigned flags,unsigned char* output,std::size_t capacity,
    const ReceiveShape& shape,ReceiveMeta& meta,
    const std::function<std::int64_t(unsigned char*,std::size_t,unsigned,ReceiveMeta&)>& probe,std::int64_t& result) {
    if(!(flags&0x100) || (flags&(1u|0x2000u)) || !cooperative_)return false;
    const auto identity=pinnedFd_>=0?pinnedIdentity_:files_->identities[slot];
    const auto host=identity?identity->network:nullptr;
    const auto fileFlags=host?(host->nonblocking?0x800:0):ContextCall(25,fd,3);
    if((flags&0x40) || fileFlags<0 || (fileFlags&0x800)) {
        if(!receiveAll_ || !receiveAll_->used)return false;
        if(receiveAll_->used>capacity){result=-22;return true;}
        std::memcpy(output,receiveAll_->bytes.data(),receiveAll_->used);meta=receiveAll_->meta;result=receiveAll_->used;return true;
    }
    if(!receiveAll_) {
        int type=host?host->type:0;std::uint32_t length=4;
        if(!host && Call(209,fd,1,3,reinterpret_cast<std::int64_t>(&type),reinterpret_cast<std::int64_t>(&length)))return false;
        if(type!=1)return false;
        if(!capacity){result=0;return true;}
        auto state=std::make_unique<ReceiveState>();state->shape=shape;state->bytes.resize(capacity);state->peek=(flags&2)!=0;state->discard=(flags&0x20)!=0;
        std::uint64_t timeout=host?host->receiveTimeout:0;
        if(!host) {
            std::array<std::int64_t,2> value{};length=sizeof value;
            if(!Call(209,fd,1,20,reinterpret_cast<std::int64_t>(value.data()),reinterpret_cast<std::int64_t>(&length)) && value[0]>=0 && value[1]>=0)
            {
                const auto fraction=static_cast<std::uint64_t>(value[1])*10,seconds=static_cast<std::uint64_t>(value[0]);
                timeout=seconds>(UINT64_MAX-fraction)/10000000?UINT64_MAX:seconds*10000000+fraction;
            }
        }
        const auto now=Monotonic100ns();if(timeout)state->deadline=timeout>UINT64_MAX-now?UINT64_MAX:now+timeout;
        const auto error=PinIo(slot,fd);if(error){result=error;return true;}receiveAll_=std::move(state);
    }
    auto& state=*receiveAll_;
    if(capacity!=state.bytes.size()){result=-22;return true;}
    auto finish=[&](std::int64_t error){meta=state.meta;if(state.used)std::memcpy(output,state.bytes.data(),state.used);result=state.used?static_cast<std::int64_t>(state.used):error;return true;};
    if(!state.peek && Monotonic100ns()>=state.deadline)return finish(-11);
    ReceiveMeta next=state.meta;
    const auto offset=state.peek?0:state.used;
    const auto got=probe(state.bytes.data()+offset,state.bytes.size()-offset,(flags&~0x100u)|0x40u,next);
    if(got>=0) {
        if(static_cast<std::uint64_t>(got)>state.bytes.size()-offset)return finish(-5);
        state.used=offset+static_cast<std::size_t>(got);state.meta=next;
    }
    if(state.peek && got==-11)state.used=0;
    if(got==0 || Monotonic100ns()>=state.deadline || (got<0 && got!=-11) || state.used==state.bytes.size() || (got>=0 && next.boundary))return finish(got);
    if(state.peek && state.used) {
        struct PollFd {std::int32_t fd;std::int16_t events,revents;} poll{static_cast<std::int32_t>(fd),0x2000,0};
        bool closed=false;
        if(host)closed=(host->Poll(0x2000)&0x2038)!=0;
        else {std::array<std::int64_t,2> zero{};ContextCall(73,reinterpret_cast<std::int64_t>(&poll),1,reinterpret_cast<std::int64_t>(zero.data()));closed=(poll.revents&0x2038)!=0;}
        if(closed)return finish(state.used);
    }
    WaitForIo(slot,1);ioDeadline_=state.deadline;result=-11;return true;
}
std::int64_t KernelSyscalls::CompleteReceive(UserAddressSpace& memory) {
    const auto& state=*receiveAll_;std::size_t offset=0;
    if(!state.discard)for(const auto& target:state.shape.targets){const auto n=(std::min)(static_cast<std::size_t>(target.length),state.used-offset);if(n && !memory.CopyOut(target.address,state.bytes.data()+offset,n))return offset?static_cast<std::int64_t>(offset):-14;offset+=n;if(offset==state.used)break;}
    const auto& shape=state.shape;const auto& meta=state.meta;
    const auto n=(std::min)(shape.nameCapacity,meta.nameLength);
    if(shape.name && n && !memory.CopyOut(shape.name,meta.name.data(),n))return -14;
    if(shape.lengthPointer && !memory.CopyOut(shape.lengthPointer,&meta.nameLength,4))return -14;
    if(shape.headerAddress){auto header=shape.header;header.nameLength=shape.name?meta.nameLength:0;header.flags=meta.flags;header.controlLength=0;if(!memory.CopyOut(shape.headerAddress,&header,sizeof header))return -14;}
    return static_cast<std::int64_t>(state.discard?state.used:offset);
}
// N_TTY owns canonical editing and packet framing. Only noncanonical blocking
// reads need frontend state: a blocking LKL call would stall every native task.
std::int64_t KernelSyscalls::CompleteTerminalRead(UserAddressSpace& memory) {
    std::size_t offset=0;
    for(const auto& target:ttyRead_->targets) {
        const auto size=(std::min)(static_cast<std::size_t>(target.length),ttyRead_->used-offset);
        if(size && !memory.CopyOut(target.address,ttyRead_->bytes.data()+offset,size))return offset?static_cast<std::int64_t>(offset):-14;
        offset+=size;if(offset==ttyRead_->used)break;
    }
    return static_cast<std::int64_t>(offset);
}
bool KernelSyscalls::TerminalRead(std::int64_t fd,std::int32_t slot,const std::vector<ReadTarget>& targets,UserAddressSpace& memory,std::int64_t& result) {
    if(!cooperative_)return false;
    std::array<unsigned char,36> mode{};
    const auto status=ContextCall(29,fd,0x5401,reinterpret_cast<std::int64_t>(mode.data()));
    std::uint32_t local=0;std::memcpy(&local,mode.data()+12,4);
    int packet=0;ContextCall(29,fd,0x80045438,reinterpret_cast<std::int64_t>(&packet));
    const auto flags=ContextCall(25,fd,3);
    if(status || (local&2) || packet || flags<0 || (flags&0x800)) {
        if(ttyRead_ && ttyRead_->used){result=CompleteTerminalRead(memory);return true;}
        ttyRead_.reset();return false;
    }
    const auto access=CheckTtyAccess(fd,slot,true,false);if(access){result=access;return true;}
    if(!ttyRead_) {
        auto state=std::make_unique<TtyReadState>();state->targets=targets;
        std::size_t capacity=0;for(const auto& target:targets)capacity+=static_cast<std::size_t>(target.length);
        if(!capacity){result=0;return true;}
        state->bytes.resize(capacity);
        // Import and validate the output shape once, like the kernel's iov_iter.
        for(const auto& target:targets)if(target.length && (!memory.CopyIn(state->bytes.data(),target.address,static_cast<std::size_t>(target.length)) ||
            !memory.CopyOut(target.address,state->bytes.data(),static_cast<std::size_t>(target.length)))){result=-14;return true;}
        const auto error=PinIo(slot,fd);if(error){result=error;return true;}ttyRead_=std::move(state);
        ttyRead_->mode[22]=static_cast<unsigned char>(~mode[22]); // initialize timer below
    }
    auto& state=*ttyRead_;
    if(state.mode[22]!=mode[22] || state.mode[23]!=mode[23]) {
        state.minimum=(std::min)(static_cast<std::size_t>(mode[23]),state.bytes.size());
        state.interval=static_cast<std::uint64_t>(mode[22])*1000000; // deciseconds -> 100 ns
        state.deadline=state.interval && (!state.minimum || state.used)?Monotonic100ns()+state.interval:UINT64_MAX;
    }
    state.mode=mode;
    if(state.used && state.used>=state.minimum){result=CompleteTerminalRead(memory);return true;}
    const auto changed=ContextCall(25,fd,4,flags|0x800);if(changed){result=state.used?CompleteTerminalRead(memory):changed;return true;}
    const auto got=Call(63,fd,reinterpret_cast<std::int64_t>(state.bytes.data()+state.used),state.bytes.size()-state.used);
    const auto restored=ContextCall(25,fd,4,flags);PumpTerminalSignals();
    if(got>0) {
        state.used+=static_cast<std::size_t>(got);
        if(state.interval && state.minimum)state.deadline=Monotonic100ns()+state.interval;
    }
    if(restored || (got<=0 && got!=-11) || (state.used>=state.minimum && (state.used || !state.interval)) || Monotonic100ns()>=state.deadline) {
        result=state.used?CompleteTerminalRead(memory):restored?restored:got==-11?0:got;return true;
    }
    WaitForIo(slot,1);ioDeadline_=state.deadline;result=-11;return true;
}
void KernelSyscalls::ReleaseIoPin() {
    if (pinnedFd_>=0) ContextCall(57,pinnedFd_);
    pinnedFd_=-1; pinnedSlot_=-1; pinnedSyscall_=0; pinnedIdentity_.reset(); pinnedEpoll_.reset();networkWait_=false;ttyRead_.reset();receiveAll_.reset();
}
std::int64_t KernelSyscalls::InterruptIo(const X64SyscallFrame& frame,UserAddressSpace& memory,bool& restartable)
{
    NativeServicesLock servicesLock(NativeServicesMutex());
    const auto n=frame.rax;
    if(receiveAll_ && receiveAll_->used){restartable=false;const auto result=CompleteReceive(memory);CancelIo();return result;}
    if(receiveAll_ && receiveAll_->deadline!=UINT64_MAX){restartable=false;CancelIo();return -4;}
    if(ttyRead_ && ttyRead_->used){restartable=false;const auto result=CompleteTerminalRead(memory);CancelIo();return result;}
    restartable=!ioTimer_ && !ioPoll_ && (n==0 || n==1 || n==19 || n==20 || (n>=42 && n<=47) || n==288 || (n==16 && frame.rsi==0x40184150 && pinnedIdentity_ && pinnedIdentity_->alsa));
    if(n==242||n==243)restartable=true;
    if(networkWait_ && ioDeadline_!=UINT64_MAX)restartable=false;
    std::uint64_t output=0;
    if (ioTimer_ && timerClock_<0) output=n==35 ? frame.rsi : (n==230 ? frame.r10 : 0);
    if (ioPoll_ && n==271 && ioDeadline_!=UINT64_MAX) output=frame.rdx;
    std::int64_t error=-4;
    if (output) {
        const auto now=Monotonic100ns(),left=now<ioDeadline_ ? ioDeadline_-now : 0;
        const std::array<std::int64_t,2> remaining{static_cast<std::int64_t>(left/10000000),static_cast<std::int64_t>((left%10000000)*100)};
        if (!memory.CopyOut(output,remaining.data(),sizeof(remaining))) error=-14;
    }
    CancelIo(); return error;
}
std::int64_t KernelSyscalls::ReadClock(std::int32_t clock,std::int64_t& seconds,std::int64_t& nanoseconds)
{
    NativeServicesLock servicesLock(NativeServicesMutex());
    std::array<std::int64_t,2> value{};
    const auto error=ContextCall(113,clock,reinterpret_cast<std::int64_t>(value.data()));
    if (!error) { seconds=value[0]; nanoseconds=value[1]; }
    return error;
}
bool KernelSyscalls::TimerReady()
{
    timerError_=0;
    if (timerClock_<0) return Monotonic100ns()>=ioDeadline_;
    std::array<std::int64_t,2> now{};
    timerError_=ContextCall(113,timerClock_,reinterpret_cast<std::int64_t>(now.data()));
    return timerError_<0 || now[0]>timerTarget_[0] || (now[0]==timerTarget_[0] && now[1]>=timerTarget_[1]);
}
bool KernelSyscalls::IoReady()
{
    NativeServicesLock servicesLock(NativeServicesMutex());
    if(SyncSignalFiles())return true;
    CleanTransfers();
    CleanEpoll();
    if (!ioPending_) return true;
    if(ipcWaiting_)return Ipc().epoch!=ipcEpoch_||Monotonic100ns()>=ipcDeadline_;
    if(ipcMqWaiting_){std::int64_t sec=0,ns=0;if(ReadClock(0,sec,ns)||sec>ipcMqTarget_[0]||(sec==ipcMqTarget_[0]&&ns>=ipcMqTarget_[1]))return true;}
    if (ioTimer_) return TimerReady();
    if(receiveAll_ && Monotonic100ns()>=receiveAll_->deadline)return true;
    if(ttyRead_ && Monotonic100ns()>=ttyRead_->deadline)return true;
    if(networkWait_ && Monotonic100ns()>=ioDeadline_)return true;
    if (ioPoll_ && Monotonic100ns()>=ioDeadline_) return true;
    struct PollFd { std::int32_t fd; std::int16_t events,revents; };
    std::array<PollFd,64> kernel{};
    bool any=false;
    for (std::size_t i=0;i<interestCount_;++i) {
        const auto slot=interests_[i].slot;
        kernel[i]={-1,interests_[i].events,0};
        if (slot<0) continue;
        if (slot>=static_cast<std::int32_t>(files_->descriptors.size()) || IoDescriptor(slot)==-1) return true;
        const auto fd=IoDescriptor(slot);
        const auto identity=pinnedFd_>=0 && pinnedSlot_==slot?pinnedIdentity_:files_->identities[slot];
        if(receiveAll_ && receiveAll_->peek && receiveAll_->used && fd==pinnedFd_) {
            std::uint32_t available=0;
            if(identity && identity->network) {
                if(identity->network->nonblocking || identity->network->Available(available) || available>receiveAll_->used || identity->network->Poll(0x2000))return true;
                continue;
            }
            if(ContextCall(29,fd,0x541b,reinterpret_cast<std::int64_t>(&available)) || available>receiveAll_->used || (ContextCall(25,fd,3)&0x800))return true;
            kernel[i].events=0x2000;kernel[i].fd=static_cast<std::int32_t>(fd);any=true;continue;
        }
        if(identity && identity->HostIo()) {
            if((identity->audio || identity->alsa) && interests_[i].events==0x2000) {if(identity->alsa?identity->alsa->Drained():identity->audio->Drained())return true;continue;}
            if((!ioPoll_ && (identity->alsa?identity->alsa->nonblocking:identity->network?identity->network->nonblocking:identity->audio->nonblocking)) || identity->PollHost(static_cast<std::uint16_t>(interests_[i].events)))return true;continue;
        }
        const auto epoll=pinnedFd_>=0 && pinnedSlot_==slot?pinnedEpoll_:files_->epolls[slot];
        if(epoll && HostEvents(*epoll,nullptr,0,false))return true;
        if (fd>=0) {
            if (!ioPoll_ && (ContextCall(25,fd,3)&0x800)) return true;
            if(ttyRead_ && fd==pinnedFd_) {
                int available=0;std::array<unsigned char,36> mode{};
                if(ContextCall(29,fd,0x541b,reinterpret_cast<std::int64_t>(&available)) || available>0)return true;
                if(ContextCall(29,fd,0x5401,reinterpret_cast<std::int64_t>(mode.data())) || mode[22]!=ttyRead_->mode[22] || mode[23]!=ttyRead_->mode[23] || ((mode[12]^ttyRead_->mode[12])&2))return true;
                kernel[i].events=0; // partial queues below VMIN are handled above; still observe HUP/ERR
            }
            kernel[i].fd=static_cast<std::int32_t>(fd); any=true; continue;
        }
        std::uint16_t available=0;
        if (fd==-3) { PumpInput(); if (!input_->events.empty()) available=0x41; }
        else if (fd==-2) { if (*files_->offsets[slot]<UserDevices::Width*4*UserDevices::Height) available=0x104; }
        else if (devices_) {
            if (!ioPoll_ && fd==-4 && input_->consoleReadNonblocking) return true;
            available=devices_->ConsolePoll(fd==-5);
        }
        if (available & (static_cast<std::uint16_t>(interests_[i].events)|0x38)) return true;
    }
    if (any) {
        std::array<std::int64_t,2> immediate{};
        const auto result=ContextCall(73,reinterpret_cast<std::int64_t>(kernel.data()),interestCount_,reinterpret_cast<std::int64_t>(immediate.data()));
        if (result!=0) return true;
    }
    return false;
}
std::int64_t KernelSyscalls::ContextCall(std::int64_t number, std::int64_t a, std::int64_t b,
    std::int64_t c, std::int64_t d)
{
    // Scheduler bookkeeping is separate from Calls(), which counts guest service calls.
    std::int64_t args[] = {a,b,c,d,0,0}; return lkl_syscall(number,args);
}
std::unique_ptr<KernelSyscalls> KernelSyscalls::CloneForFork(std::uint32_t pid, std::int64_t& error, std::uint64_t flags)
{
    NativeServicesLock servicesLock(NativeServicesMutex());
    error = -22;
    if (!pid || pid > 0x7fffffffu || pid == process_.pid || pending_) return nullptr;
    if (flags&~0x8050600ULL) { error=-95; return nullptr; }
    if (fs_->directory < 0) { error = fs_->directory; return nullptr; }
    try {
        auto child = std::make_unique<KernelSyscalls>(devices_);
        if (flags&0x200) child->fs_=fs_;
        else {
            const auto directory = ContextCall(23, fs_->directory);
            if (directory < 0) { error = directory; return nullptr; }
            if (child->fs_->directory >= 0) child->ContextCall(57, child->fs_->directory);
            child->fs_->directory = directory; child->fs_->mask=fs_->mask;
        }
        child->input_ = input_;
        if (flags&0x400) child->files_=files_;
        else {
            auto copy=CopyFiles(error); if (!copy) return nullptr;
            child->files_=std::move(copy);
        }
        child->process_ = process_;
        child->process_.parentPid = process_.ProcessId();
        child->process_.pid = pid;
        child->process_.sessionLeader=false; child->process_.execed=false;
        child->process_.pending = child->process_.clearTid = 0;
        if (flags&0x10000) {
            if (!process_.sharedActions) process_.sharedActions=std::make_shared<std::array<NativeProcessState::Action,64>>(process_.Actions());
            child->process_.sharedActions=process_.sharedActions;
            if (!process_.groupPending) process_.groupPending=std::make_shared<std::uint64_t>(0);
            child->process_.groupPending=process_.groupPending;
            if(!process_.groupSignalInfo)process_.groupSignalInfo=std::make_shared<std::array<NativeProcessState::SignalInfo,64>>();
            child->process_.groupSignalInfo=process_.groupSignalInfo;
            child->process_.tgid=process_.ProcessId();
            child->process_.parentPid=process_.parentPid;
        } else {
            child->process_.job=std::make_shared<NativeProcessState::Job>();
            child->process_.membarrierRegistered=std::make_shared<bool>(false);
            child->process_.actions=process_.Actions(); child->process_.sharedActions.reset(); child->process_.groupPending.reset(); child->process_.groupSignalInfo.reset(); child->process_.tgid=0;
        }
        child->process_.ResetSignals((flags&0x10000)!=0);
        error=CloneIpc(*child,flags);if(error)return nullptr;
        error = 0; return child;
    } catch (const std::bad_alloc&) { error = -12; return nullptr; }
}
void KernelSyscalls::PumpInput()
{
    HostInput input;
    while (devices_ && input_->events.empty() && devices_->PopInput(input)) {
        const auto ticks = Monotonic100ns();
        auto push = [&](std::uint16_t type, std::uint16_t code, std::int32_t value) {
            input_->events.push_back({static_cast<int64_t>(ticks / 10000000),
                static_cast<int64_t>((ticks % 10000000) / 10), type, code, value});
        };
        if (input.kind == HostInput::Kind::Key) {
            // UWP VirtualKey -> Linux input-event keycode. US physical layout.
            static const std::uint16_t letters[]={30,48,46,32,18,33,34,35,23,36,37,38,50,49,24,25,16,19,31,20,22,47,17,45,21,44};
            unsigned key=0;
            if(input.code>='A' && input.code<='Z') key=letters[input.code-'A'];
            else if(input.code>='1' && input.code<='9') key=input.code-'1'+2;
            else if(input.code>=112 && input.code<=121) key=input.code-112+59;
            else switch(input.code) {
            case 48:key=11;break; case 8:key=14;break; case 9:key=15;break; case 13:key=28;break;
            case 16: case 160:key=42;break; case 161:key=54;break; case 17:case 162:key=29;break; case 163:key=97;break;
            case 18:case 164:key=56;break; case 165:key=100;break; case 20:key=58;break; case 27:key=1;break; case 32:key=57;break;
            case 33:key=104;break; case 34:key=109;break; case 35:key=107;break; case 36:key=102;break;
            case 37:key=105;break; case 38:key=103;break; case 39:key=106;break; case 40:key=108;break;
            case 45:key=110;break; case 46:key=111;break; case 91:key=125;break; case 92:key=126;break;
            case 122:key=87;break; case 123:key=88;break; case 186:key=39;break; case 187:key=13;break;
            case 188:key=51;break; case 189:key=12;break; case 190:key=52;break; case 191:key=53;break;
            case 192:key=41;break; case 219:key=26;break; case 220:key=43;break; case 221:key=27;break; case 222:key=40;break;
            }
            if(key) push(1,static_cast<std::uint16_t>(key),input.pressed?1:0);
        } else if(input.kind==HostInput::Kind::FocusLost) {
            push(0,3,0); // SYN_DROPPED: frontend releases every pressed key/button.
        } else {
            if(input.kind!=HostInput::Kind::Wheel) { push(3, 0, input.x); push(3, 1, input.y); }
            if(input.kind==HostInput::Kind::Wheel) push(2,8,static_cast<std::int32_t>(input.code));
            if (input.kind == HostInput::Kind::PointerButton) {
                const auto code = input.code == 3 || input.code == 4 ? 273 :
                    (input.code == 5 || input.code == 6 ? 274 : 272);
                push(1, static_cast<std::uint16_t>(code), input.pressed ? 1 : 0);
            }
        }
        if (!input_->events.empty()) push(0, 0, 0);
    }
}
std::int64_t KernelSyscalls::Call(std::int64_t number, std::int64_t a, std::int64_t b, std::int64_t c, std::int64_t d, std::int64_t e, std::int64_t f)
{
    ++calls_;
    int64_t args[] = {a, b, c, d, e, f};
    return lkl_syscall(number, args);
}
std::int64_t KernelSyscalls::Message(const X64SyscallFrame& frame,UserAddressSpace& memory)
{
    struct Header {
        std::uint64_t name; std::uint32_t nameLength,pad;
        std::uint64_t vectors,count,control,controlLength; std::uint32_t flags,pad2;
    };
    struct Vector { std::uint64_t address,length; };
    static_assert(sizeof(Header)==56 && sizeof(Vector)==16,"Linux x64 msghdr/iovec ABI");
    const bool receive=frame.rax==47;
    const auto slot=static_cast<std::int32_t>(frame.rdi);
    if (slot<0 || slot>=64 || IoDescriptor(slot)==-1) return -9;
    if (IoDescriptor(slot)<0) return -88;
    const auto flags=static_cast<std::uint32_t>(frame.rdx);
    Header guest{};
    if (!memory.CopyIn(&guest,frame.rsi,sizeof(guest))) return -14;
    if (receive && !memory.CopyOut(frame.rsi,&guest,sizeof(guest))) return -14;
    if (guest.count>1024 || guest.nameLength>128 || guest.controlLength>65536) return -22;
    std::vector<Vector> vectors(static_cast<std::size_t>(guest.count)),actual(vectors.size());
    if (!vectors.empty() && !memory.CopyIn(vectors.data(),guest.vectors,vectors.size()*sizeof(Vector))) return -14;
    std::size_t total=0;
    for (const auto& vector : vectors) {
        if (vector.length>1024*1024-total) return -90;
        total+=static_cast<std::size_t>(vector.length);
    }
    std::vector<unsigned char> bytes(total),control(static_cast<std::size_t>(guest.controlLength));
    std::size_t offset=0;
    for (std::size_t i=0;i<vectors.size();++i) {
        const auto count=static_cast<std::size_t>(vectors[i].length);
        auto data=count ? bytes.data()+offset : nullptr;
        if (count && (!memory.CopyIn(data,vectors[i].address,count) || (receive && !memory.CopyOut(vectors[i].address,data,count)))) return -14;
        actual[i]={reinterpret_cast<std::uint64_t>(data),count}; offset+=count;
    }
    std::array<unsigned char,128> name{};
    if (guest.name && guest.nameLength && (!memory.CopyIn(name.data(),guest.name,guest.nameLength) ||
        (receive && !memory.CopyOut(guest.name,name.data(),guest.nameLength)))) return -14;
    if (guest.controlLength && (!memory.CopyIn(control.data(),guest.control,control.size()) ||
        (receive && !memory.CopyOut(guest.control,control.data(),control.size())))) return -14;
    std::array<std::int32_t,64> freeSlots{}; std::size_t freeCount=0;
    std::array<std::shared_ptr<DescriptorIdentity>,64> fresh{};
    if (receive) {
        const auto budget=guest.controlLength>=20 ? (std::min)(std::uint64_t(64),(guest.controlLength-16)/4) : 0;
        for (std::int32_t i=0;i<64 && freeCount<budget;++i) if (files_->descriptors[i]==-1) {
            freeSlots[freeCount]=i; fresh[freeCount]=std::make_shared<DescriptorIdentity>(); ++freeCount;
        }
    } else {
        for (std::size_t at=0;at<control.size();) {
            if (control.size()-at<16) { if (!at) return -22; break; }
            std::uint64_t size; std::int32_t level,type;
            std::memcpy(&size,control.data()+at,8); std::memcpy(&level,control.data()+at+8,4); std::memcpy(&type,control.data()+at+12,4);
            if (size<16 || size>control.size()-at) return -22;
            if (level!=1 || type!=1) return -95; // only SOL_SOCKET/SCM_RIGHTS
            if ((size-16)%4) return -22;
            for (std::size_t i=at+16;i<at+size;i+=4) {
                std::int32_t descriptor; std::memcpy(&descriptor,control.data()+i,4);
                const auto error=TrackTransfer(descriptor); if (error) return error;
                const auto real=static_cast<std::int32_t>(files_->descriptors[descriptor]); std::memcpy(control.data()+i,&real,4);
            }
            const auto step=(static_cast<std::size_t>(size)+7)&~std::size_t(7);
            if (step>control.size()-at) break;
            at+=step;
        }
    }
    auto kernel=guest;
    kernel.name=guest.name ? reinterpret_cast<std::uint64_t>(name.data()) : 0;
    kernel.vectors=reinterpret_cast<std::uint64_t>(actual.data());
    kernel.control=reinterpret_cast<std::uint64_t>(control.data());
    if (receive) kernel.controlLength=(std::min)(guest.controlLength,freeCount ? std::uint64_t(16+4*freeCount) : 0);
    kernel.flags=0;
    const auto fd=IoDescriptor(slot), address=reinterpret_cast<std::int64_t>(&kernel);
    std::int64_t result=0;ReceiveMeta meta;ReceiveShape shape;
    for(const auto& v:vectors)shape.targets.push_back({v.address,v.length});
    shape.headerAddress=frame.rsi;std::memcpy(&shape.header,&guest,sizeof guest);shape.name=guest.name;shape.nameCapacity=guest.nameLength;
    auto probe=[&](unsigned char* data,std::size_t size,unsigned probeFlags,ReceiveMeta& out){
        Vector flat{reinterpret_cast<std::uint64_t>(data),size};kernel.vectors=reinterpret_cast<std::uint64_t>(&flat);kernel.count=1;
        kernel.nameLength=guest.nameLength;kernel.controlLength=(std::min)(guest.controlLength,freeCount?std::uint64_t(16+4*freeCount):0);kernel.flags=0;
        const auto n=Call(212,fd,address,probeFlags);
        if(n>=0){out.nameLength=kernel.nameLength;out.name=name;out.flags=kernel.flags;out.boundary=kernel.controlLength || (kernel.flags&(8|0x20|0x80));}return n;
    };
    const bool accumulated=receive && ReceiveAll(slot,fd,flags,bytes.data(),total,shape,meta,probe,result);
    if(!accumulated)result=(flags&0x40)?Call(receive?212:211,fd,address,flags):IoCall(receive?212:211,fd,address,flags,slot,receive?1:4);
    else if(result>=0){name=meta.name;kernel.nameLength=meta.nameLength;kernel.flags=meta.flags;if(!meta.boundary)kernel.controlLength=0;}

    if (result<0 || !receive) return result;
    // Kernel control output contains newly installed real descriptors. All
    // allocations above precede consumption; translate/install without allocation.
    std::size_t installed=0;
    if (kernel.controlLength>control.size()) return -5;
    for (std::size_t at=0;at+16<=kernel.controlLength;) {
        std::uint64_t size; std::int32_t level,type;
        std::memcpy(&size,control.data()+at,8); std::memcpy(&level,control.data()+at+8,4); std::memcpy(&type,control.data()+at+12,4);
        if (size<16 || size>kernel.controlLength-at) return -5;
        if (level==1 && type==1) for (std::size_t i=at+16;i+4<=at+size;i+=4) {
            std::int32_t real; std::memcpy(&real,control.data()+i,4);
            if (installed>=freeCount) { Call(57,real); kernel.flags|=8; continue; }
            const auto target=freeSlots[installed];
            std::int64_t info[2]{}; const auto error=ContextCall(-0x4d4f434fLL,real,reinterpret_cast<std::int64_t>(info));
            files_->identities[target]=std::move(fresh[installed]); files_->epolls[target].reset(); files_->offsets[target].reset();
            if (!error) for (const auto& file : Transfers()) if (file->key==info[0]) {
                files_->identities[target]=file->identity; files_->epolls[target]=file->epoll; files_->offsets[target]=file->offset; break;
            }
            files_->descriptors[target]=real; files_->closeOnExec[target]=(flags&0x40000000)!=0;
            std::memcpy(control.data()+i,&target,4); ++installed;
        }
        const auto step=(static_cast<std::size_t>(size)+7)&~std::size_t(7);
        if (step>kernel.controlLength-at) break;
        at+=step;
    }
    offset=0; auto left=(std::min)(static_cast<std::uint64_t>(result),static_cast<std::uint64_t>(bytes.size()));
    if(!(accumulated && (flags&0x20)))for (const auto& vector : vectors) {
        const auto count=static_cast<std::size_t>((std::min)(vector.length,left));
        if (count && !memory.CopyOut(vector.address,bytes.data()+offset,count)) return -14;
        offset+=static_cast<std::size_t>(vector.length); left-=count;
    }
    const auto nameBytes=(std::min)(guest.nameLength,kernel.nameLength);
    if ((guest.name && nameBytes && !memory.CopyOut(guest.name,name.data(),nameBytes)) ||
        (kernel.controlLength && !memory.CopyOut(guest.control,control.data(),static_cast<std::size_t>(kernel.controlLength)))) return -14;
    guest.nameLength=kernel.nameLength; guest.controlLength=kernel.controlLength; guest.flags=kernel.flags;
    return memory.CopyOut(frame.rsi,&guest,sizeof(guest)) ? result : -14;
}
bool KernelSyscalls::LifecycleReady() const {return devices_ && devices_->lifecycle.Ready();}
std::int64_t KernelSyscalls::FlushExternalStorage() {
    if(!devices_ || !devices_->GetExternalStorage())return 0;
    const char path[]="/mnt/usb";const auto pointer=reinterpret_cast<std::int64_t>(path);std::array<std::int64_t,15> info{};
    const auto status=ContextCall(43,pointer,reinterpret_cast<std::int64_t>(info.data()));
    if(status==-2 || (!status && info[0]!=0x65735546))return 0;if(status)return status;
    const auto fd=ContextCall(56,-100,pointer,0x10000);if(fd<0)return fd;
    const auto error=ContextCall(82,fd);ContextCall(57,fd);
    diagnostics::Emit("usb","external stream checkpoint; status="+std::to_string(error));return error;
}
void KernelSyscalls::ServiceLifecycle(UserAddressSpace& memory) {
    NativeServicesLock servicesLock(NativeServicesMutex());
    PumpTerminalSignals();
    if(!devices_ || !devices_->lifecycle.Ready()) return;
    const auto before=devices_->lifecycle.State();
    TraceProcess("scheduler.checkpoint.enter","generation="+std::to_string(before.generation));
    devices_->lifecycle.Service([&]()->std::int64_t {
        auto error=memory.FlushFileMappings();if(!error) error=ContextCall(81);
        if(!error)error=FlushExternalStorage();
        if(!error && KernelDiskPresent() && !FlushKernelDisk()) error=-5;
        diagnostics::Emit("lifecycle","M9 disk checkpoint; status="+std::to_string(error));diagnostics::Flush();return error;
    });
    const auto after=devices_->lifecycle.State();
    TraceProcess(after.resumes>before.resumes?"scheduler.awake":"scheduler.checkpoint.return","generation="+std::to_string(after.generation)+"; resumes="+std::to_string(after.resumes));
}
bool KernelSyscalls::Invoke(const X64SyscallFrame& frame, UserAddressSpace& memory, std::int64_t& result)
{
    NativeServicesLock servicesLock(NativeServicesMutex());
    PumpTerminalSignals();
    if(devices_){
        devices_->proc->caller.store(process_.pid);devices_->proc->detailsPid=ProcRequest(frame,memory);
        switch(frame.rax){case 0:case 2:case 4:case 5:case 6:case 17:case 19:case 78:case 89:case 217:case 257:case 262:case 267:case 332:devices_->proc->Refresh(process_.pid);break;default:break;}
    }
    if(IpcNamespacePath(frame,memory,result))return true;
    if(ProcMagic(frame,memory,result))return true;
    if(frame.rax==LifecycleCall) {
        if(!devices_) {result=-95;return true;}
        const auto role=static_cast<unsigned>(frame.rsi);auto& lifecycle=devices_->lifecycle;
        switch(frame.rdi) {
        case 0:result=lifecycle.Register(role,process_.pid)?0:-22;break;
        case 1:result=static_cast<std::int64_t>(lifecycle.Poll(role,process_.pid));break;
        case 2:result=lifecycle.Ack(role,process_.pid,frame.rdx,static_cast<std::int64_t>(frame.r10))?0:-22;break;
        case 3:result=static_cast<std::int64_t>(lifecycle.Resumed());break;
        default:result=-22;break;
        }
        return true;
    }

    result=memory.FlushFileMappings();
    if(result) return true;
    if(frame.rax==102 || frame.rax==104 || frame.rax==107 || frame.rax==108) {
        const auto query=frame.rax==102?174:frame.rax==107?175:frame.rax==104?176:177;
        result=Call(query);return true; // Read the same credentials as Unix SO_PEERCRED.
    }
    // Only VFS mutations reload file data; descriptor identity/position is unchanged.
    const bool mutating=frame.rax==1 || frame.rax==18 || frame.rax==20 || frame.rax==76 || frame.rax==77 || frame.rax==85 ||
        (frame.rax==257 && (frame.rdx&0x200)) || (frame.rax==2 && (frame.rsi&0x200));
    struct MappingRefresh {
        UserAddressSpace& memory; std::int64_t& result; bool refresh;
        ~MappingRefresh() { if(refresh && result>=0) { const auto e=memory.RefreshFileMappings(); if(e) result=e; } }
    } mappingRefresh{memory,result,mutating};
    activeSyscall_=frame.rax;
    struct PinScope { KernelSyscalls& owner; ~PinScope() { if (!owner.ioPending_) owner.ReleaseIoPin(); } } pinScope{*this};
    const bool polling=frame.rax==7 || frame.rax==271 || frame.rax==232 || frame.rax==281 || frame.rax==441;
    const bool retryPoll=polling && retryPoll_;
    if (polling) retryPoll_=false;
    const bool retryTimer=(frame.rax==35 || frame.rax==230) && retryTimer_ && timerSyscall_==frame.rax;
    if (frame.rax==35 || frame.rax==230) retryTimer_=false;
    ioPending_=false;
    result=SyncSignalFiles();if(result)return true;
    CleanTransfers();
    CleanEpoll();
    // LKL exposes one host task's fs context here. Reactivate the frontend
    // process directory before every service, even after external kernel calls.
    result = fs_->directory < 0 ? fs_->directory : ContextCall(50, fs_->directory);
    if (result) return true;
    const auto previousMask=ContextCall(166,fs_->mask);
    if (previousMask<0) { result=previousMask; return true; }
    if(IpcCall(frame,memory,result))return true;
    if(Notifications(frame,memory,result))return true;
    if(Drm(frame,memory,result))return true;
    if(Alsa(frame,memory,result))return true;
    if(Audio(frame,memory,result))return true;
    if(Network(frame,memory,result))return true;
    if(frame.rax==9 && !(frame.r10&0x20)) {
        constexpr std::uint64_t noReplace=0x100000;
        const auto flags=frame.r10&~(noReplace|0x4000000ULL); // MAP_UNINITIALIZED is an optional hint; mappings remain zeroed.
        if(flags!=1 && flags!=2) { result=-95; return true; }
        if(frame.rdx&~7ULL || !frame.rsi || frame.r9%4096 || static_cast<std::int64_t>(frame.r9)<0) { result=-22; return true; }
        if(frame.rdx&4) { result=-95; return true; }
        const auto slot=static_cast<std::int32_t>(frame.r8);
        if(slot<0 || slot>=64 || files_->descriptors[slot]==-1) { result=-9; return true; }
        const auto fd=files_->descriptors[slot]; if(fd<0) { result=-19; return true; }
        const auto openFlags=Call(25,fd,3);
        if(openFlags<0) { result=openFlags; return true; }
        if(openFlags&0x200000) { result=-9; return true; }
        if((openFlags&3)==1 || (flags==1 && (frame.rdx&2) && (openFlags&3)!=2)) { result=-13; return true; }
        Statx data{}; const char empty[]=""; unsigned char probe=0;
        result=Call(291,fd,reinterpret_cast<std::int64_t>(empty),0x1000,0x7ff,reinterpret_cast<std::int64_t>(&data));
        if(result) return true;
        if((data.mode&0170000)!=0100000 || Call(67,fd,reinterpret_cast<std::int64_t>(&probe),0,0)<0) { result=-19; return true; }
        const auto anchor=ContextCall(-0x4d4f4350LL,fd);
        if(anchor<0) { result=anchor; return true; }
        std::shared_ptr<LklMappedFile> file;
        try { file=std::make_shared<LklMappedFile>(anchor); }
        catch(...) { Call(57,anchor); throw; }
        file->device=DeviceNumber(data.filesystemMajor,data.filesystemMinor); file->inode=data.inode; file->writable=(openFlags&3)==2;
        result=memory.MapFile(frame.rdi,frame.rsi,static_cast<unsigned>(frame.rdx),flags==1,frame.r9,file,flags==2 || file->writable,(frame.r10&noReplace)!=0);
        return true;
    }
    if(frame.rax==319) {
        if(frame.rsi&~3ULL) { result=-22; return true; }
        std::string name;
        for(std::size_t i=0;i<=249;++i) {
            char c=0;
            if(frame.rdi>UINT64_MAX-i || !memory.CopyIn(&c,frame.rdi+i,1)) { result=-14; return true; }
            if(!c) {
                std::size_t slot=0; while(slot<64 && files_->descriptors[slot]!=-1) ++slot;
                if(slot==64) { result=-24; return true; }
                auto identity=std::make_shared<DescriptorIdentity>();
                identity->memfd=true; identity->seals=(frame.rsi&2)?0u:1u;
                const auto fd=Call(279,reinterpret_cast<std::int64_t>(name.c_str()),frame.rsi&1);
                if(fd<0) { result=fd; return true; }
                files_->descriptors[slot]=fd; files_->identities[slot]=std::move(identity); files_->offsets[slot].reset(); files_->epolls[slot].reset();
                files_->closeOnExec[slot]=(frame.rsi&1)!=0; result=slot; return true;
            }
            name.push_back(c);
        }
        result=-36; return true;
    }
    if (frame.rax==95) {
        const auto mask=static_cast<std::uint32_t>(frame.rdi)&0777;
        result=Call(166,mask);
        if (result>=0) fs_->mask=mask;
        return true;
    }
    auto pointer = [](const void* value) { return reinterpret_cast<int64_t>(value); };
    auto pathAt = [&memory](std::uint64_t address, std::string& path) {
        for (std::uint64_t i = 0; i < 4096; ++i) {
            char ch;
            if (i > UINT64_MAX - address || !memory.CopyIn(&ch, address + i, 1)) return -14;
            if (!ch) return 0;
            path.push_back(ch);
        }
        return -36;
    };
    if(frame.rax==137 || frame.rax==138) { // Linux x64 statfs / fstatfs (LP64 LKL layout)
        std::array<std::int64_t,15> stat{};static_assert(sizeof(stat)==120,"Linux x64 statfs ABI");
        if(!memory.CopyIn(stat.data(),frame.rsi,sizeof stat) || !memory.CopyOut(frame.rsi,stat.data(),sizeof stat)){result=-14;return true;}
        if(frame.rax==137){std::string path;result=pathAt(frame.rdi,path);if(!result)result=Call(43,pointer(path.c_str()),pointer(stat.data()));}
        else {const auto slot=static_cast<std::int32_t>(frame.rdi);result=slot<0 || slot>=64 || files_->descriptors[slot]<0?-9:Call(44,files_->descriptors[slot],pointer(stat.data()));}
        if(!result && !memory.CopyOut(frame.rsi,stat.data(),sizeof stat))result=-14;return true;
    }
    if(frame.rax==162 || frame.rax==306) {
        result=memory.FlushFileMappings();if(result)return true;
        if(frame.rax==162)result=ContextCall(81);
        else {const auto slot=static_cast<std::int32_t>(frame.rdi);result=slot<0 || slot>=64 || files_->descriptors[slot]<0?-9:ContextCall(267,files_->descriptors[slot]);}
        if(!result)result=FlushExternalStorage();
        if(!result && (KernelDiskPresent() || KernelDataDiskPresent()) && !FlushKernelDisk())result=-5;return true;
    }
    if(frame.rax==165 || frame.rax==166) {
        std::string source,target,type,options;
        if(frame.rax==166){result=pathAt(frame.rdi,target);if(!result)result=ContextCall(39,pointer(target.c_str()),frame.rsi);return true;}
        result=pathAt(frame.rsi,target);if(!result && frame.rdi)result=pathAt(frame.rdi,source);
        if(!result && frame.rdx)result=pathAt(frame.rdx,type);if(!result && frame.r8)result=pathAt(frame.r8,options);
        if(result)return true;
        if(!type.empty() && type!="minix" && type!="vfat" && type!="msdos" && type!="ntfs3" && type!="tmpfs"){result=-19;return true;}
        MountOptionsPage data{};if(frame.r8 && !CopyMountOptions(data,options.c_str())){result=-7;return true;}
        result=Call(40,frame.rdi?pointer(source.c_str()):0,pointer(target.c_str()),frame.rdx?pointer(type.c_str()):0,frame.r10,frame.r8?pointer(data.data()):0);return true;
    }
    if(frame.rax==MapProfiledModuleCall) {
        try {
            std::string path; result=pathAt(frame.rdi,path); if(result) return true;
            const auto slot=static_cast<std::int32_t>(frame.rdx);
            if(slot<0 || slot>=64 || files_->descriptors[slot]<0) { result=-9; return true; }
            ModuleMapInfo info{};
            if(!memory.CopyIn(&info,frame.rsi,sizeof(info)) || !memory.CopyOut(frame.rsi,&info,sizeof(info))) { result=-14; return true; }
            ExecImage image; result=LoadMappedModule(path,files_->descriptors[slot],image); if(result) return true;
            ModuleLayout module; result=InspectProfiledModule(image,module); if(result) return true;
            // A private native copy still pins the VFS inode like a file mmap.
            // Otherwise unlink/recreate can recycle musl's cached dev/inode key.
            const auto anchor=Call(23,files_->descriptors[slot]); if(anchor<0) { result=anchor; return true; }
            try { module.fileAnchor=std::make_shared<LklMappedFile>(anchor); }
            catch(...) { Call(57,anchor); throw; }
            result=memory.MapExecutableModule(module,info);
            if(!result && !memory.CopyOut(frame.rsi,&info,sizeof(info))) { memory.Unmap(info.map,info.length); result=-14; }
            return true;
        } catch(const std::bad_alloc&) { result=-12; return true; }
    }
    auto directory = [&](std::uint64_t fd, const std::string& path, std::int64_t& actual) {
        const auto slot = static_cast<int32_t>(fd);
        if ((!path.empty() && path[0] == '/') || slot == -100) { actual = -100; return true; }
        if (slot < 0 || slot >= static_cast<int32_t>(files_->descriptors.size()) || files_->descriptors[slot] < 0) return false;
        actual = files_->descriptors[slot]; return true;
    };
    if (frame.rax==16 && (frame.rsi==0x541b || frame.rsi==0x5421)) { // FIONREAD/FIONBIO
        const auto slot=static_cast<std::int32_t>(frame.rdi);
        if (slot<0 || slot>=64 || files_->descriptors[slot]==-1) { result=-9; return true; }
        if (files_->descriptors[slot]<0) return false;
        std::int32_t value=0;
        if (!memory.CopyIn(&value,frame.rdx,4) || (frame.rsi==0x541b && !memory.CopyOut(frame.rdx,&value,4))) { result=-14; return true; }
        result=Call(29,files_->descriptors[slot],frame.rsi,pointer(&value));
        if (!result && frame.rsi==0x541b && !memory.CopyOut(frame.rdx,&value,4)) result=-14;
        return true;
    }
    if(frame.rax==73) { // flock; blocking acquisition must use cooperative retry.
        const auto slot=static_cast<std::int32_t>(frame.rdi);
        if(slot<0 || slot>=64 || files_->descriptors[slot]<0) { result=-9; return true; }
        const auto operation=static_cast<std::uint32_t>(frame.rsi);
        if(operation!=8 && !(operation&4)) { result=-95; return true; }
        result=Call(32,files_->descriptors[slot],operation); return true;
    }
    if(frame.rax==16 && (frame.rsi==0x4d430020u||frame.rsi==0x4d430021u||frame.rsi==0x4d430022u||frame.rsi==0x4d430023u||frame.rsi==0x4d430024u)){
        const auto slot=static_cast<std::int32_t>(frame.rdi);if(!devices_||slot<0||slot>=64||files_->descriptors[slot]!=-2){result=-9;return true;}
        if(frame.rsi==0x4d430024u){const auto found=devices_->d12.find(process_.ProcessId());if(found==devices_->d12.end()){result=-2;return true;}D12Layout layout{};if(!memory.CopyIn(&layout,frame.rdx,sizeof layout)){result=-14;return true;}if(layout.count>16){result=-22;return true;}try{std::vector<D12Element> elements(layout.count);if(layout.count&&!memory.CopyIn(elements.data(),layout.elements,elements.size()*sizeof(D12Element))){result=-14;return true;}result=found->second->Layout(layout,std::move(elements));}catch(const std::bad_alloc&){result=-12;}return true;}
        if(frame.rsi==0x4d430022u||frame.rsi==0x4d430023u){const auto found=devices_->d12.find(process_.ProcessId());if(found==devices_->d12.end()){result=-2;return true;}
            try{if(frame.rsi==0x4d430022u){D12BufferRequest request{};if(!memory.CopyIn(&request,frame.rdx,sizeof request)){result=-14;return true;}if(request.size>16*1024*1024){result=-22;return true;}std::vector<unsigned char> bytes(static_cast<std::size_t>(request.size));if(request.size&&!memory.CopyIn(bytes.data(),request.data,bytes.size())){result=-14;return true;}result=found->second->Buffer(request,std::move(bytes));}
            else{D12Work request{};if(!memory.CopyIn(&request,frame.rdx,sizeof request)||!memory.CopyOut(frame.rdx,&request,sizeof request)){result=-14;return true;}result=found->second->Execute(request,*devices_);if(!result&&!memory.CopyOut(frame.rdx,&request,sizeof request))result=-14;}}
            catch(const std::bad_alloc&){result=-12;}return true;}
        if(frame.rsi==0x4d430021u){struct Shader{std::uint32_t version,stage;std::uint64_t data,size;} shader{};if(!memory.CopyIn(&shader,frame.rdx,sizeof shader)){result=-14;return true;}if(shader.version!=1||shader.stage>2||shader.size<32||shader.size>1024*1024){result=-22;return true;}
            const auto found=devices_->d12.find(process_.ProcessId());if(found==devices_->d12.end()){result=-2;return true;}
            try{std::vector<unsigned char> bytes(static_cast<std::size_t>(shader.size));if(!memory.CopyIn(bytes.data(),shader.data,bytes.size())){result=-14;return true;}result=found->second->Upload(shader.stage,std::move(bytes));}catch(const std::bad_alloc&){result=-12;}return true;}
        D12Request request{};if(!memory.CopyIn(&request,frame.rdx,sizeof request)||!memory.CopyOut(frame.rdx,&request,sizeof request)){result=-14;return true;}
        try{const auto owner=process_.ProcessId();auto found=devices_->d12.find(owner);if(found==devices_->d12.end()){if(devices_->d12.size()>=8){result=-12;return true;}found=devices_->d12.emplace(owner,std::make_shared<D12Bridge>()).first;}
        result=found->second->Run(request,*devices_);if(!result&&!memory.CopyOut(frame.rdx,&request,sizeof request))result=-14;
        }catch(const std::bad_alloc&){result=-12;}return true;
    }
    if(frame.rax==16 && (frame.rsi==MOCO_GPU_QUERY || frame.rsi==MOCO_GPU_PRESENT || frame.rsi==MOCO_GPU_STATS || frame.rsi==MOCO_GPU_READBACK)) {
        const auto slot=static_cast<std::int32_t>(frame.rdi);
        if(!devices_ || slot<0 || slot>=64 || files_->descriptors[slot]!=-2){result=-9;return true;}
        if(frame.rsi==MOCO_GPU_QUERY) {
            moco_gpu_caps caps{1,0,0,MOCO_GPU_MAX_SURFACES,MOCO_GPU_MAX_DRAWS,0};
            if(!memory.CopyOut(frame.rdx,&caps,sizeof caps)){result=-14;return true;}
            bool cpu=false;
#ifdef MOCO_LKL_CONSOLE_PROBE
            wchar_t backend[16]{};GetEnvironmentVariableW(L"MOCO_GRAPHICS_BACKEND",backend,16);cpu=std::wstring(backend)==L"cpu";
#endif
            caps.available=!cpu && devices_->Graphics().Available();caps.hardware=devices_->Graphics().Statistics().hardware;
            result=memory.CopyOut(frame.rdx,&caps,sizeof caps)?0:-14;return true;
        }
        if(frame.rsi==MOCO_GPU_STATS){const auto stats=devices_->Graphics().Statistics();result=memory.CopyOut(frame.rdx,&stats,sizeof stats)?0:-14;return true;}
        if(frame.rsi==MOCO_GPU_READBACK) {
            moco_gpu_readback request{};if(!memory.CopyIn(&request,frame.rdx,sizeof request)){result=-14;return true;}
            if(request.version!=1 || request.reserved || !request.width || !request.height || request.x>=1280 || request.y>=720 || request.width>1280-request.x || request.height>720-request.y || request.pitch!=request.width*4){result=-22;return true;}
            try {
            const auto size=std::size_t(request.width)*request.height*4;std::vector<unsigned char> probe(size);
            if(!memory.CopyOut(request.pixels,probe.data(),size)){result=-14;return true;}
            std::uint64_t generation=0;std::vector<std::uint32_t> pixels;if(!devices_->Snapshot(generation,pixels)){result=-11;return true;}
            for(unsigned y=0;y<request.height;++y)if(!memory.CopyOut(request.pixels+std::uint64_t(y)*request.pitch,pixels.data()+std::size_t(request.y+y)*1280+request.x,request.pitch)){result=-14;return true;}
            result=0;
            }catch(const std::bad_alloc&){result=-12;}
            return true;
        }
        moco_gpu_frame header{};if(!memory.CopyIn(&header,frame.rdx,sizeof header)){result=-14;return true;}
        if(header.version!=1 || header.reserved || header.width!=1280 || header.height!=720 || header.surface_count>MOCO_GPU_MAX_SURFACES || header.draw_count>MOCO_GPU_MAX_DRAWS || !header.serial){result=-22;return true;}
        try {
            GpuScene scene;scene.owner=process_.ProcessId();scene.serial=header.serial;
            std::vector<moco_gpu_surface> surfaces(header.surface_count);scene.draws.resize(header.draw_count);
            if((!surfaces.empty() && !memory.CopyIn(surfaces.data(),header.surfaces,surfaces.size()*sizeof(moco_gpu_surface))) || (!scene.draws.empty() && !memory.CopyIn(scene.draws.data(),header.draws,scene.draws.size()*sizeof(moco_gpu_draw)))){result=-14;return true;}
            std::size_t total=0;
            for(const auto& surface:surfaces) {
                if(!surface.width || !surface.height || surface.width>4096 || surface.height>4096 || (surface.flags&~3U)){result=-22;return true;}
                GpuSurfaceUpdate update;update.info=surface;
                if(!(surface.flags&MOCO_GPU_SOLID)) {
                    const auto count=std::size_t(surface.width)*surface.height,row=std::size_t(surface.width)*4;
                    if(count>16*1024*1024-total || surface.pitch<row || surface.pitch>65536){result=-22;return true;}total+=count;
                    if(surface.pixels) {
                        const auto span=std::uint64_t(surface.height-1)*surface.pitch+row;
                        if(surface.pixels>UINT64_MAX-span){result=-14;return true;}
                        auto pixels=std::make_shared<std::vector<std::uint32_t>>(count);
                        for(unsigned y=0;y<surface.height;++y)if(!memory.CopyIn(pixels->data()+std::size_t(y)*surface.width,surface.pixels+std::uint64_t(y)*surface.pitch,row)){result=-14;return true;}
                        update.pixels=std::move(pixels);
                    }
                }else if(surface.pixels){result=-22;return true;}
                scene.surfaces.push_back(std::move(update));
            }
            result=devices_->SubmitScene(scene)?0:-22;
        }catch(const std::bad_alloc&){result=-12;}
        return true;
    }
    if (frame.rax==16 && frame.rsi==0x4d430001u) { // Atomic compositor frame.
        const auto slot=static_cast<std::int32_t>(frame.rdi);
        if(slot<0 || slot>=64 || files_->descriptors[slot]!=-2) { result=-9; return true; }
        struct Frame { std::uint32_t version,width,height,reserved; std::uint64_t pixels,pitch; } value{};
        if(!memory.CopyIn(&value,frame.rdx,sizeof(value))) { result=-14; return true; }
        if(value.version!=1 || value.reserved || value.width!=UserDevices::Width || value.height!=UserDevices::Height || value.pitch!=UserDevices::Width*4) { result=-22; return true; }
        try {
            std::vector<std::uint32_t> pixels(UserDevices::Width*UserDevices::Height);
            if(!memory.CopyIn(pixels.data(),value.pixels,pixels.size()*4)) { result=-14; return true; }
            result=devices_ && devices_->WritePixels(0,0,value.width,value.height,pixels.data(),pixels.size()*4,value.pitch)?0:-5;
        } catch(const std::bad_alloc&) { result=-12; }
        return true;
    }
    if (frame.rax==16) { // Fixed-layout Linux tty/PTMX requests only.
        const auto slot=static_cast<std::int32_t>(frame.rdi);
        if (slot<0 || slot>=64 || files_->descriptors[slot]==-1) { result=-9; return true; }
        if (files_->descriptors[slot]<0) return false;
        const auto request=static_cast<std::uint32_t>(frame.rsi);
        if(request==0x5410 || (request>=0x5402 && request<=0x5404) || request==0x402c542b){const auto access=CheckTtyAccess(files_->descriptors[slot],slot,false,true);if(access){result=access;return true;}}
        if(request==0x540e || request==0x540f || request==0x5410 || request==0x5422 || request==0x5429){
            std::array<unsigned char,36> termios{};result=Call(29,files_->descriptors[slot],0x5401,pointer(termios.data()));if(result)return true;
            Statx info{};const char empty[]="";result=Call(291,files_->descriptors[slot],pointer(empty),0x1000,0x7ff,pointer(&info));if(result)return true;
            if(info.deviceMajor==5 && info.deviceMinor==2 && (request==0x540f || request==0x5429)){
                std::uint32_t number=0;result=Call(29,files_->descriptors[slot],0x80045430,pointer(&number));if(result)return true;
                const auto entry=nativeTerminals.find(DeviceNumber(136+number/256,number%256));
                const auto state=entry==nativeTerminals.end()?nullptr:entry->second.lock();
                if(request==0x5429 && (!state || !state->session)){result=-25;return true;}
                const auto value=state?(request==0x540f?state->foreground:state->session):0;
                result=memory.CopyOut(frame.rdx,&value,sizeof value)?0:-14;return true;
            }
            if(info.deviceMajor<136 || info.deviceMajor>143){result=-25;return true;}
            const auto device=DeviceNumber(info.deviceMajor,info.deviceMinor);
            auto tty=process_.controllingTerminal;
            if(request==0x540e){
                if(frame.rdx>1){result=-22;return true;}
                if(!process_.sessionLeader || process_.sessionId!=process_.ProcessId() || (tty && tty->device!=device)){result=-1;return true;}
                for(auto entry=nativeTerminals.begin();entry!=nativeTerminals.end();)if(entry->second.expired())entry=nativeTerminals.erase(entry);else ++entry;
                tty=nativeTerminals[device].lock();if(tty && tty->session && tty->session!=process_.sessionId){result=-1;return true;}
                if(!tty)tty=std::make_shared<NativeProcessState::Terminal>();tty->device=device;tty->session=process_.sessionId;tty->foreground=process_.groupId;
                nativeTerminals[device]=tty;process_.controllingTerminal=tty;
                diagnostics::Emit("tty","acquire pid="+std::to_string(process_.ProcessId())+" parent="+std::to_string(process_.parentPid));
                result=0;return true;
            }
            if(!tty || tty->device!=device || tty->session!=process_.sessionId){result=-25;return true;}
            if(request==0x5422){process_.controllingTerminal.reset();result=0;return true;}
            if(request==0x540f || request==0x5429){const auto value=request==0x540f?tty->foreground:tty->session;result=memory.CopyOut(frame.rdx,&value,sizeof value)?0:-14;return true;}
            std::int32_t group=0;if(!memory.CopyIn(&group,frame.rdx,sizeof group)){result=-14;return true;}if(group<=0){result=-22;return true;}
            bool exists=false;for(const auto backend:nativeBackends)if(backend->process_.sessionId==process_.sessionId && backend->process_.groupId==static_cast<std::uint32_t>(group))exists=true;
            if(!exists){result=-1;return true;}tty->foreground=static_cast<std::uint32_t>(group);
            diagnostics::Emit("tty","foreground session="+std::to_string(tty->session)+" group="+std::to_string(group));result=0;return true;
        }
        if (request==0x5441) { // TIOCGPTPEER returns a new kernel descriptor.
            const auto flags=static_cast<std::uint32_t>(frame.rdx);
            if (flags&~(3u|0x100u|0x800u|0x80000u)) { result=-22; return true; }
            std::size_t target=0; while(target<64 && files_->descriptors[target]!=-1) ++target;
            if (target==64) { result=-24; return true; }
            auto identity=std::make_shared<DescriptorIdentity>();
            const auto fd=Call(29,files_->descriptors[slot],request,flags);
            if (fd<0) { result=fd; return true; }
            files_->descriptors[target]=fd; files_->closeOnExec[target]=(flags&0x80000)!=0;
            files_->identities[target]=std::move(identity); files_->offsets[target].reset(); files_->epolls[target].reset();
            result=static_cast<std::int64_t>(target); return true;
        }
        std::size_t size=0; bool output=false;
        switch(request) {
        case 0x80081272: case 0x1260: size=8; output=true; break; // block capacity, 64-bit LP64
        case 0x125e: case 0x1268: size=4; output=true; break; // block read-only / sector size
        case 0x5401: size=36; output=true; break; // TCGETS: kernel termios, not libc's larger object
        case 0x5402: case 0x5403: case 0x5404: size=36; break;
        case 0x802c542a: size=44; output=true; break; // TCGETS2
        case 0x402c542b: size=44; break; // TCSETS2
        case 0x5413: size=8; output=true; break; // TIOCGWINSZ
        case 0x5414: size=8; break; // TIOCSWINSZ
        case 0x80045430: case 0x80045438: case 0x80045439: case 0x80045440:
        case 0x5411: case 0x5424: size=4; output=true; break;
        case 0x40045431: case 0x5420: size=4; break; // PT lock / packet mode
        case 0x540c: case 0x540d: // TIOCEXCL / TIOCNXCL, no argument
            result=Call(29,files_->descriptors[slot],request,0); return true;
        case 0x540b: // TCFLSH uses an integer value, not an int pointer.
            result=Call(29,files_->descriptors[slot],request,static_cast<std::int32_t>(frame.rdx)); return true;
        default: result=-95; return true;
        }
        std::array<unsigned char,44> value{};
        if (!memory.CopyIn(value.data(),frame.rdx,size) || (output && !memory.CopyOut(frame.rdx,value.data(),size))) { result=-14; return true; }
        if(cooperative_ && (request==0x5403 || request==0x5404)){
            std::uint32_t queued=0;result=Call(29,files_->descriptors[slot],0x5411,pointer(&queued));if(result)return true;
            if(queued){result=PinIo(slot,files_->descriptors[slot]);if(!result){WaitForIo(slot,4);result=-11;}return true;}
        }
        result=Call(29,files_->descriptors[slot],request,pointer(value.data()));
        PumpTerminalSignals();
        if (!result && output && !memory.CopyOut(frame.rdx,value.data(),size)) result=-14;
        return true;
    }
    if (frame.rax==41 || frame.rax==53) { // socket/socketpair: real Linux AF_UNIX
        Call(-0x4d4f4351LL,-1,process_.ProcessId());
        if (static_cast<std::int32_t>(frame.rdi)!=1 && !(frame.rax==41 && frame.rdi==16 && (frame.rsi&15)==3 && frame.rdx==0)) { result=-97; return true; }
        const unsigned needed=frame.rax==53 ? 2 : 1;
        std::array<std::int32_t,2> slots{-1,-1}, actual{-1,-1}; unsigned found=0;
        for (std::size_t i=0;i<files_->descriptors.size() && found<needed;++i) if (files_->descriptors[i]==-1) slots[found++]=static_cast<std::int32_t>(i);
        if (found!=needed) { result=-24; return true; }
        if (needed==2 && (!memory.CopyIn(actual.data(),frame.r10,sizeof(actual)) || !memory.CopyOut(frame.r10,actual.data(),sizeof(actual)))) { result=-14; return true; }
        std::array<std::shared_ptr<DescriptorIdentity>,2> identities;
        for (unsigned i=0;i<needed;++i) identities[i]=std::make_shared<DescriptorIdentity>();
        result=needed==2 ? Call(199,1,static_cast<std::int32_t>(frame.rsi),static_cast<std::int32_t>(frame.rdx),pointer(actual.data())) :
            Call(198,frame.rdi,static_cast<std::int32_t>(frame.rsi),static_cast<std::int32_t>(frame.rdx));
        if (result<0) return true;
        if (needed==1) actual[0]=static_cast<std::int32_t>(result);
        if (needed==2 && !memory.CopyOut(frame.r10,slots.data(),sizeof(slots))) { Call(57,actual[0]); Call(57,actual[1]); result=-14; return true; }
        for (unsigned i=0;i<needed;++i) {
            files_->descriptors[slots[i]]=actual[i]; files_->closeOnExec[slots[i]]=(frame.rsi&0x80000)!=0;
            identities[i]->netlink=frame.rdi==16;
            files_->identities[slots[i]]=std::move(identities[i]); files_->epolls[slots[i]].reset(); files_->offsets[slots[i]].reset();
        }
        result=needed==1 ? slots[0] : 0; return true;
    }
    if ((frame.rax>=42 && frame.rax<=52) || frame.rax==54 || frame.rax==55 || frame.rax==288) {
        // sendmsg/recvmsg require separate iovec and ancillary-data translation.
        if (frame.rax==46 || frame.rax==47) { result=Message(frame,memory); return true; }
        const auto slot=static_cast<std::int32_t>(frame.rdi);
        if (slot<0 || slot>=64 || IoDescriptor(slot)==-1) { result=-9; return true; }
        const auto fd=IoDescriptor(slot); if (fd<0) { result=-88; return true; }
        if (frame.rax==50 || frame.rax==48) { if(frame.rax==50) Call(-0x4d4f4351LL,-1,process_.ProcessId()); result=Call(frame.rax==50 ? 201 : 210,fd,static_cast<std::int32_t>(frame.rsi)); return true; }
        if (frame.rax==42 || frame.rax==49) {
            if (frame.rdx>128) { result=-22; return true; }
            std::array<unsigned char,128> address{};
            if (frame.rdx && !memory.CopyIn(address.data(),frame.rsi,static_cast<std::size_t>(frame.rdx))) { result=-14; return true; }
            if(frame.rax==42) Call(-0x4d4f4351LL,-1,process_.ProcessId());
            result=frame.rax==42 ? IoCall(203,fd,pointer(address.data()),frame.rdx,slot,4) : Call(200,fd,pointer(address.data()),frame.rdx);
            return true;
        }
        if (frame.rax==54 || frame.rax==55) {
            const auto option=static_cast<std::int32_t>(frame.rdx);
            const bool scalar=option==2 || option==3 || option==4 || option==7 || option==8 || option==9 || option==12 ||
                option==15 || option==18 || option==19 || option==20 || option==21 || option==30 || option==32 || option==33 ||
                option==38 || option==39 || option==66 || option==67 || (frame.rax==55 && option==17);
            // Other options can contain nested pointers or return/install kernel
            // descriptors (e.g. SO_PEERPIDFD), requiring separate ABI translation.
            if (static_cast<std::int32_t>(frame.rsi)!=1 || !scalar) { result=-95; return true; }
            if (static_cast<std::int32_t>(frame.rsi)==1 &&
                ((frame.rax==54 && (frame.rdx==18 || frame.rdx==21 || frame.rdx==67)) || frame.rdx==16)) {
                result=-95; return true; // low-water/timeouts and explicit SCM credentials need separate scheduling/translation
            }
            std::uint32_t length=static_cast<std::uint32_t>(frame.r8);
            if (frame.rax==55 && !memory.CopyIn(&length,frame.r8,4)) { result=-14; return true; }
            if (length>65536) { result=-22; return true; }
            std::vector<unsigned char> value(length);
            if (length && !memory.CopyIn(value.data(),frame.r10,length)) { result=-14; return true; }
            if (frame.rax==55 && (!memory.CopyOut(frame.r8,&length,4) || (length && !memory.CopyOut(frame.r10,value.data(),length)))) { result=-14; return true; }
            const auto capacity=length;
            result=Call(frame.rax==54 ? 208 : 209,fd,static_cast<std::int32_t>(frame.rsi),static_cast<std::int32_t>(frame.rdx),pointer(value.data()),frame.rax==54 ? length : pointer(&length));
            if(!result && frame.rax==55 && option==17) {
                const auto nativePid=Call(-0x4d4f4351LL,fd);
                if(nativePid<0) { result=nativePid; return true; }
                if(nativePid>0 && capacity) { const auto pid=static_cast<std::int32_t>(nativePid); std::memcpy(value.data(),&pid,(std::min)(capacity,4u)); }
            }
            if (!result && frame.rax==55 && (!memory.CopyOut(frame.r8,&length,4) ||
                (length && !memory.CopyOut(frame.r10,value.data(),(std::min)(length,capacity))))) result=-14;
            return true;
        }
        const bool transfer=frame.rax==44 || frame.rax==45;
        const bool receive=frame.rax==45;
        const bool accept=frame.rax==43 || frame.rax==288;
        const auto addressPointer=transfer ? frame.r8 : frame.rsi;
        const auto lengthPointer=transfer ? frame.r9 : frame.rdx;
        std::uint32_t length=0;
        std::array<unsigned char,128> address{};
        const bool names=!transfer && !accept;
        if (addressPointer || names) {
            if (frame.rax==44) length=static_cast<std::uint32_t>(lengthPointer);
            else if (!memory.CopyIn(&length,lengthPointer,4) || !memory.CopyOut(lengthPointer,&length,4)) { result=-14; return true; }
            const auto checked=(std::min)(length,128u);
            if (frame.rax==44 && length>128) { result=-22; return true; }
            if (checked && (!memory.CopyIn(address.data(),addressPointer,checked) ||
                (frame.rax!=44 && !memory.CopyOut(addressPointer,address.data(),checked)))) { result=-14; return true; }
        }
        const auto capacity=(std::min)(length,128u); length=capacity;
        std::int32_t freeSlot=-1; std::shared_ptr<DescriptorIdentity> identity;
        if (accept) {
            for (std::int32_t i=0;i<64;++i) if (files_->descriptors[i]==-1) { freeSlot=i; break; }
            if (freeSlot<0) { result=-24; return true; }
            identity=std::make_shared<DescriptorIdentity>();
            result=IoCall(242,fd,addressPointer ? pointer(address.data()) : 0,addressPointer ? pointer(&length) : 0,slot,1,
                frame.rax==288 ? static_cast<std::uint32_t>(frame.r10) : 0);
        } else if (transfer) {
            if (frame.rdx>1024*1024) { result=-90; return true; }
            const auto flags=static_cast<std::uint32_t>(frame.r10);
            std::vector<unsigned char> bytes(static_cast<std::size_t>(frame.rdx));
            if (frame.rdx && (!memory.CopyIn(bytes.data(),frame.rsi,bytes.size()) ||
                (receive && !memory.CopyOut(frame.rsi,bytes.data(),bytes.size())))) { result=-14; return true; }
            const auto a=addressPointer ? pointer(address.data()) : 0;
            const auto b=addressPointer ? (receive ? pointer(&length) : length) : 0;
            ReceiveShape shape;shape.targets.push_back({frame.rsi,bytes.size()});shape.name=addressPointer;shape.lengthPointer=addressPointer?lengthPointer:0;shape.nameCapacity=capacity;ReceiveMeta meta;
            auto probe=[&](unsigned char* data,std::size_t size,unsigned probeFlags,ReceiveMeta& out){
                length=capacity;const auto n=Call(207,fd,pointer(data),size,probeFlags,a,b);
                if(n>=0){out.nameLength=length;out.name=address;}return n;
            };
            const bool accumulated=receive && ReceiveAll(slot,fd,flags,bytes.data(),bytes.size(),shape,meta,probe,result);
            if(!accumulated)result=(flags&0x40)?Call(receive?207:206,fd,pointer(bytes.data()),bytes.size(),flags,a,b):
                IoCall(receive?207:206,fd,pointer(bytes.data()),bytes.size(),slot,receive?1:4,flags,a,b);
            else if(result>=0){address=meta.name;length=meta.nameLength;}
            if (receive && result>=0 && !(accumulated && (flags&0x20))) {
                const auto copied=(std::min)(static_cast<std::uint64_t>(result),static_cast<std::uint64_t>(bytes.size()));
                if (copied && !memory.CopyOut(frame.rsi,bytes.data(),static_cast<std::size_t>(copied))) { result=-14; return true; }
            }
        } else result=Call(frame.rax==51 ? 204 : 205,fd,addressPointer ? pointer(address.data()) : 0,pointer(&length));
        const auto addressBytes=(std::min)(capacity,length);
        if (result>=0 && (addressPointer || names) && frame.rax!=44 &&
            ((addressBytes && !memory.CopyOut(addressPointer,address.data(),addressBytes)) || !memory.CopyOut(lengthPointer,&length,4))) {
            if (accept) Call(57,result);
            result=-14; return true;
        }
        if (accept && result>=0) {
            files_->descriptors[freeSlot]=result; files_->identities[freeSlot]=std::move(identity);
            files_->closeOnExec[freeSlot]=frame.rax==288 && (frame.r10&0x80000)!=0;
            files_->epolls[freeSlot].reset(); files_->offsets[freeSlot].reset(); result=freeSlot;
        }
        return true;
    }
    if (frame.rax==213 || frame.rax==291) { // epoll_create/epoll_create1
        if (frame.rax==213 && static_cast<std::int32_t>(frame.rdi)<=0) { result=-22; return true; }
        const auto flags=frame.rax==291 ? static_cast<std::uint32_t>(frame.rdi) : 0u;
        std::size_t slot=0; while(slot<files_->descriptors.size() && files_->descriptors[slot]!=-1) ++slot;
        if (slot==files_->descriptors.size()) { result=-24; return true; }
        auto state=std::make_shared<EpollState>(); auto identity=std::make_shared<DescriptorIdentity>();
        auto& registry=EpollRegistry(); registry.reserve(registry.size()+1);
        const auto fd=Call(20,flags); if (fd<0) { result=fd; return true; }
        state->control=Call(23,fd);
        if (state->control<0) { result=state->control; Call(57,fd); return true; }
        registry.push_back(state);
        files_->descriptors[slot]=fd; files_->closeOnExec[slot]=(flags&0x80000)!=0;
        files_->epolls[slot]=std::move(state); files_->identities[slot]=std::move(identity); files_->offsets[slot].reset();
        result=static_cast<std::int64_t>(slot); return true;
    }
    if (frame.rax==233 || frame.rax==232 || frame.rax==281 || frame.rax==441) {
        const auto slot=static_cast<std::int32_t>(frame.rdi);
        if (slot<0 || slot>=64 || IoDescriptor(slot)==-1) { result=-9; return true; }
        const auto epoll=(pinnedFd_>=0 && pinnedSlot_==slot && pinnedSyscall_==frame.rax) ? pinnedEpoll_ : files_->epolls[slot];
        if (!epoll) { result=-22; return true; }
        // Both x86-64 ABIs use the packed 12-byte Linux epoll_event layout.
        using Event=std::array<unsigned char,12>;
        if (frame.rax==233) {
            if(HostEpollControl(frame,memory,epoll,result))return true;
            const auto target=static_cast<std::int32_t>(frame.rdx), operation=static_cast<std::int32_t>(frame.rsi);
            if (target<0 || target>=64 || files_->descriptors[target]==-1) { result=-9; return true; }
            if (files_->descriptors[target]<0) { result=-1; return true; } // synthetic devices have no kernel poll file
            if (files_->identities[target]==files_->identities[slot]) { result=-22; return true; }
            if (operation<1 || operation>3) { result=-22; return true; }
            Event event{};
            if (operation!=2 && !memory.CopyIn(event.data(),frame.r10,event.size())) { result=-14; return true; }
            if(operation!=2 && files_->identities[target] && files_->identities[target]->signal) {
                std::uint32_t requested=0;std::memcpy(&requested,event.data(),4);requested&=0xf0000001U;std::memcpy(event.data(),&requested,4);
            }
            auto& watches=epoll->watches;
            auto found=std::find_if(watches.begin(),watches.end(),[&](const std::unique_ptr<EpollWatch>& watch) {
                return watch->slot==target && watch->identity.lock()==files_->identities[target];
            });
            if (operation==1) {
                if (found!=watches.end()) { result=-17; return true; }
                auto watch=std::make_unique<EpollWatch>();
                watch->slot=target; watch->identity=files_->identities[target];
                watch->anchor=Call(23,files_->descriptors[target]);
                if (watch->anchor<0) { result=watch->anchor; return true; }
                // Allocate before changing the kernel interest list.
                watches.reserve(watches.size()+1);
                result=Call(21,files_->descriptors[slot],operation,watch->anchor,pointer(event.data()));
                if (!result) watches.push_back(std::move(watch));
            } else {
                if (found==watches.end()) { result=-2; return true; }
                result=Call(21,files_->descriptors[slot],operation,(*found)->anchor,operation==2 ? 0 : pointer(event.data()));
                if (!result && operation==2) watches.erase(found);
            }
            return true;
        }
        const auto count=static_cast<std::int32_t>(frame.rdx);
        if (count<=0 || count>1024) { result=-22; return true; }
        if (frame.rax!=232 && frame.r8) { result=-95; return true; } // atomic signal mask swap not implemented
        std::vector<Event> events(static_cast<std::size_t>(count));
        const auto bytes=events.size()*sizeof(Event);
        if (!memory.CopyIn(events.data(),frame.rsi,bytes) || !memory.CopyOut(frame.rsi,events.data(),bytes)) { result=-14; return true; }
        std::array<std::int64_t,2> timeout{};
        bool finite;
        if (frame.rax==441) {
            finite=frame.r10!=0;
            if (finite && !memory.CopyIn(timeout.data(),frame.r10,sizeof(timeout))) { result=-14; return true; }
            if (timeout[0]<0 || timeout[1]<0 || timeout[1]>=1000000000) { result=-22; return true; }
        } else {
            const auto ms=static_cast<std::int32_t>(frame.r10); finite=ms>=0;
            if (finite) timeout={ms/1000,(ms%1000)*1000000LL};
        }
        const auto started=Monotonic100ns();
        const auto fraction=static_cast<std::uint64_t>((timeout[1]+99)/100);
        const auto seconds=static_cast<std::uint64_t>(timeout[0]);
        const auto duration=seconds>(UINT64_MAX-fraction)/10000000 ? UINT64_MAX : seconds*10000000+fraction;
        const auto deadline=retryPoll ? ioDeadline_ : (duration>UINT64_MAX-started ? UINT64_MAX : started+duration);
        for (;;) {
            const auto first=epoll->hostTurn?HostEvents(*epoll,events[0].data(),static_cast<std::size_t>(count),true):0;
            result=first<count?Call(22,IoDescriptor(slot),pointer(events.data()+first),count-first,0):0;
            if (result<0) return true;
            if (result>count-first) { result=-5; return true; }
            result+=first;
            if(!epoll->hostTurn && result<count)result+=HostEvents(*epoll,events[static_cast<std::size_t>(result)].data(),static_cast<std::size_t>(count-result),true);
            if (result) {epoll->hostTurn=!epoll->hostTurn;if (!memory.CopyOut(frame.rsi,events.data(),static_cast<std::size_t>(result)*sizeof(Event))) result=-14; return true; }
            const auto now=Monotonic100ns(); if (finite && now>=deadline) return true;
            if (cooperative_) {
                result=PinIo(slot,IoDescriptor(slot)); if (result) return true;
                interests_[0]={slot,1}; interestCount_=1;
                ioDeadline_=finite ? deadline : UINT64_MAX; ioPoll_=true; ioTimer_=false; ioPending_=true;
                result=-11; return true;
            }
            std::array<std::int64_t,2> delay{0,static_cast<std::int64_t>((finite ? (std::min)(deadline-now,std::uint64_t(100000)) : 100000)*100)};
            result=Call(101,pointer(delay.data())); if (result<0) return true;
        }
    }
    if (frame.rax==284 || frame.rax==290 || frame.rax==283) {
        const auto flags=frame.rax==284 ? 0u : static_cast<std::uint32_t>(frame.rsi);
        std::size_t slot=0;
        while (slot<files_->descriptors.size() && files_->descriptors[slot]!=-1) ++slot;
        if (slot==files_->descriptors.size()) { result=-24; return true; }
        const auto fd=frame.rax==283 ? Call(85,static_cast<std::int32_t>(frame.rdi),flags) :
            Call(19,static_cast<std::uint32_t>(frame.rdi),flags);
        if (fd<0) { result=fd; return true; }
        files_->descriptors[slot]=fd; files_->closeOnExec[slot]=(flags&0x80000)!=0; files_->offsets[slot].reset();
        files_->identities[slot]=std::make_shared<DescriptorIdentity>(); files_->epolls[slot].reset();
        result=static_cast<std::int64_t>(slot); return true;
    }
    if (frame.rax==286 || frame.rax==287) {
        const auto slot=static_cast<std::int32_t>(frame.rdi);
        if (slot<0 || slot>=static_cast<std::int32_t>(files_->descriptors.size()) || files_->descriptors[slot]==-1) { result=-9; return true; }
        if (files_->descriptors[slot]<0) { result=-22; return true; }
        // Linux x64 itimerspec consists of two {s64 sec,s64 nsec} timespecs.
        std::array<std::int64_t,4> requested{}, previous{}, probe{};
        const auto target=frame.rax==286 ? frame.r10 : frame.rsi;
        if (frame.rax==286 && !memory.CopyIn(requested.data(),frame.rdx,sizeof(requested))) { result=-14; return true; }
        if ((frame.rax==287 || target) && (!memory.CopyIn(probe.data(),target,sizeof(probe)) ||
            !memory.CopyOut(target,probe.data(),sizeof(probe)))) { result=-14; return true; }
        result=frame.rax==286 ? Call(86,files_->descriptors[slot],static_cast<std::uint32_t>(frame.rsi),pointer(requested.data()),target ? pointer(previous.data()) : 0) :
            Call(87,files_->descriptors[slot],pointer(previous.data()));
        if (!result && (frame.rax==287 || target) && !memory.CopyOut(target,previous.data(),sizeof(previous))) result=-14;
        return true;
    }
    if (frame.rax == 4 || frame.rax == 5 || frame.rax == 6 || frame.rax == 262 || frame.rax == 332) {
        if (frame.rax == 5) {
            const auto slot = static_cast<int32_t>(frame.rdi);
            if (slot < 0 || slot >= static_cast<int32_t>(files_->descriptors.size()) || files_->descriptors[slot] == -1) { result = -9; return true; }
            if (files_->descriptors[slot] < 0) { result = -95; return true; }
        }
        if (frame.rax == 262 && (static_cast<uint32_t>(frame.r10) & ~0x1900u)) { result = -22; return true; }
        const bool descriptor = frame.rax == 5;
        const bool at = frame.rax == 262 || frame.rax == 332;
        const bool extended = frame.rax == 332;
        const auto flags = descriptor ? 0x1000u : static_cast<uint32_t>(extended ? frame.rdx : (at ? frame.r10 : (frame.rax == 6 ? 0x100 : 0)));
        if (!extended && (flags & ~0x1900u)) { result = -22; return true; }
        std::string path;
        const auto address = at ? frame.rsi : frame.rdi;
        result = descriptor || (!address && (flags & 0x1000)) ? 0 : pathAt(address, path);
        if (result) return true;
        std::int64_t dir;
        if (!directory(descriptor || at ? frame.rdi : static_cast<uint64_t>(-100LL), path, dir)) { result = -9; return true; }
        Statx data{};
        result = Call(291, dir, pointer(path.c_str()), flags, extended ? static_cast<uint32_t>(frame.r10) : 0x7ff, pointer(&data));
        if (result) return true;
        const auto target = extended ? frame.r8 : (at ? frame.rdx : frame.rsi);
        const auto legacy = LegacyStat(data);
        if (!(extended ? memory.CopyOut(target, &data, sizeof(data)) : memory.CopyOut(target, &legacy, sizeof(legacy)))) result = -14;
        return true;
    }
    if (frame.rax == 88 || frame.rax == 266) { // symlink/symlinkat
        std::string target, path;
        result = pathAt(frame.rdi, target);
        if (!result) result = pathAt(frame.rax == 88 ? frame.rsi : frame.rdx, path);
        if (result) return true;
        std::int64_t dir;
        if (!directory(frame.rax == 88 ? static_cast<uint64_t>(-100LL) : frame.rsi, path, dir)) result = -9;
        else result = Call(36, pointer(target.c_str()), dir, pointer(path.c_str()));
        return true;
    }
    if (frame.rax == 89 || frame.rax == 267) { // readlink/readlinkat, never append NUL
        const bool at = frame.rax == 267;
        std::string path;
        result = pathAt(at ? frame.rsi : frame.rdi, path);
        if (result) return true;
        std::int64_t dir;
        if (!directory(at ? frame.rdi : static_cast<uint64_t>(-100LL), path, dir)) { result = -9; return true; }
        const auto requested = static_cast<int32_t>(at ? frame.r10 : frame.rdx);
        if (requested <= 0) { result = -22; return true; }
        const auto size = static_cast<std::size_t>((std::min)(static_cast<uint32_t>(requested), 65536u));
        std::vector<unsigned char> data(size);
        result = Call(78, dir, pointer(path.c_str()), pointer(data.data()), size);
        if (result > static_cast<int64_t>(size)) result = -5;
        else if (result > 0 && !memory.CopyOut(at ? frame.rdx : frame.rsi, data.data(), static_cast<std::size_t>(result))) result = -14;
        return true;
    }
    if (frame.rax == 86 || frame.rax == 265 || frame.rax == 264 || frame.rax == 316) {
        const bool legacy = frame.rax == 86, link = legacy || frame.rax == 265;
        std::string oldPath, newPath;
        result = pathAt(legacy ? frame.rdi : frame.rsi, oldPath);
        if (!result) result = pathAt(legacy ? frame.rsi : frame.r10, newPath);
        if (result) return true;
        std::int64_t oldDir, newDir;
        if (!directory(legacy ? static_cast<uint64_t>(-100LL) : frame.rdi, oldPath, oldDir) ||
            !directory(legacy ? static_cast<uint64_t>(-100LL) : frame.rdx, newPath, newDir)) result = -9;
        else result = Call(link ? 37 : (frame.rax == 316 ? 276 : 38), oldDir, pointer(oldPath.c_str()), newDir,
            pointer(newPath.c_str()), legacy || frame.rax == 264 ? 0 : static_cast<uint32_t>(frame.r8));
        return true;
    }
    if (frame.rax == 21 || frame.rax == 258 || frame.rax == 263 || frame.rax == 269 || frame.rax == 439) {
        std::string path;
        result = pathAt(frame.rax == 21 ? frame.rdi : frame.rsi, path);
        if (result) return true;
        std::int64_t dir;
        if (!directory(frame.rax == 21 ? static_cast<uint64_t>(-100LL) : frame.rdi, path, dir)) result = -9;
        else result = Call(frame.rax == 258 ? 34 : (frame.rax == 263 ? 35 : (frame.rax == 439 ? 439 : 48)), dir,
            pointer(path.c_str()), static_cast<uint32_t>(frame.rax == 21 ? frame.rsi : frame.rdx), frame.rax == 439 ? frame.r10 : 0);
        return true;
    }
    if(frame.rax==84) { // rmdir -> existing unlinkat path and AT_REMOVEDIR.
        auto translated=frame;translated.rax=263;translated.rsi=frame.rdi;
        translated.rdi=static_cast<std::uint64_t>(-100LL);translated.rdx=0x200;
        return Invoke(translated,memory,result);
    }
    if(frame.rax==76) {
        std::string path; result=pathAt(frame.rdi,path);
        if(!result) result=Call(45,reinterpret_cast<std::int64_t>(path.c_str()),frame.rsi);
        return true;
    }
    if(frame.rax==17 || frame.rax==18) {
        const auto slot=static_cast<std::int32_t>(frame.rdi);
        if(slot<0 || slot>=64 || files_->descriptors[slot]==-1) { result=-9; return true; }
        if(files_->descriptors[slot]<0) { result=-29; return true; }
        if(static_cast<std::int64_t>(frame.r10)<0) { result=-22; return true; }
        const auto size=static_cast<std::size_t>((std::min)(frame.rdx,std::uint64_t(65536)));
        std::vector<unsigned char> data(size);
        if(size && (!memory.CopyIn(data.data(),frame.rsi,size) || (frame.rax==17 && !memory.CopyOut(frame.rsi,data.data(),size)))) { result=-14; return true; }
        result=Call(frame.rax==17 ? 67 : 68,files_->descriptors[slot],reinterpret_cast<std::int64_t>(data.data()),size,frame.r10);
        if(result>static_cast<std::int64_t>(size)) result=-5;
        else if(frame.rax==17 && result>0 && !memory.CopyOut(frame.rsi,data.data(),static_cast<std::size_t>(result))) result=-14;
        return true;
    }
    if (frame.rax == 77 || frame.rax == 91) { // ftruncate/fchmod
        const auto slot = static_cast<int32_t>(frame.rdi);
        if (slot < 0 || slot >= static_cast<int32_t>(files_->descriptors.size()) || files_->descriptors[slot] == -1) result = -9;
        else if (files_->descriptors[slot] < 0) result = -95;
        else {
            const auto identity=files_->identities[slot];
            if(frame.rax==77 && identity && identity->memfd && (identity->seals&2)) {
                Statx data{}; const char empty[]="";
                result=Call(291,files_->descriptors[slot],reinterpret_cast<std::int64_t>(empty),0x1000,0x7ff,reinterpret_cast<std::int64_t>(&data));
                if(result) return true;
                if(frame.rsi<data.size) { result=-1; return true; }
            }
            result = Call(frame.rax == 77 ? 46 : 52, files_->descriptors[slot], frame.rax == 77 ? frame.rsi : static_cast<uint32_t>(frame.rsi));
        }
        return true;
    }
    if (frame.rax == 2 || frame.rax == 85) { // open/creat -> checked openat path
        auto translated = frame;
        translated.rax = 257; translated.rdi = static_cast<std::uint64_t>(-100LL);
        translated.rsi = frame.rdi;
        translated.rdx = frame.rax == 2 ? frame.rsi : 0x241;
        translated.r10 = frame.rax == 2 ? frame.rdx : frame.rsi;
        return Invoke(translated, memory, result);
    }
    if (frame.rax == 19 || frame.rax == 20) { // preserve one kernel readv/writev operation
        const auto slot = static_cast<int32_t>(frame.rdi);
        if (slot < 0 || slot >= static_cast<int32_t>(files_->descriptors.size()) || IoDescriptor(slot) == -1) { result = -9; return true; }
        if (IoDescriptor(slot) < 0) return false; // console/device transport fallback
        struct Vector { std::uint64_t address, length; };
        if (frame.rdx > 1024) { result = -22; return true; }
        std::vector<Vector> guest(static_cast<std::size_t>(frame.rdx)), kernel(guest.size());
        if (!guest.empty() && !memory.CopyIn(guest.data(), frame.rsi, guest.size() * sizeof(Vector))) { result = -14; return true; }
        std::size_t total = 0;
        for (const auto& vector : guest) {
            if (vector.length > 1024 * 1024 - total) { result = -22; return true; }
            total += static_cast<std::size_t>(vector.length);
        }
        std::vector<unsigned char> bytes(total);
        std::size_t offset = 0;
        for (std::size_t i = 0; i < guest.size(); ++i) {
            const auto size = static_cast<std::size_t>(guest[i].length);
            auto data = size ? bytes.data() + offset : nullptr;
            if (frame.rax == 20 && size && !memory.CopyIn(data, guest[i].address, size)) { result = -14; return true; }
            if (frame.rax==19 && size && (!memory.CopyIn(data,guest[i].address,size) ||
                !memory.CopyOut(guest[i].address,data,size))) { result=-14; return true; }
            kernel[i] = {reinterpret_cast<std::uint64_t>(data), size}; offset += size;
        }
        if(frame.rax==19) {
            std::vector<ReadTarget> targets;for(const auto& vector:guest)targets.push_back({vector.address,vector.length});
            if(TerminalRead(IoDescriptor(slot),slot,targets,memory,result))return true;
        }
        result = IoCall(frame.rax == 19 ? 65 : 66, IoDescriptor(slot), pointer(kernel.data()), kernel.size(), slot, frame.rax==19 ? 1 : 4);
        if (result > static_cast<int64_t>(total)) { result = -5; return true; }
        if (frame.rax == 19 && result > 0) {
            std::size_t left = static_cast<std::size_t>(result); offset = 0;
            for (const auto& vector : guest) {
                const auto size = (std::min)(static_cast<std::size_t>(vector.length), left);
                if (size && !memory.CopyOut(vector.address, bytes.data() + offset, size)) { result = offset ? static_cast<int64_t>(offset) : -14; return true; }
                offset += size; left -= size;
                if (!left) break;
            }
        }
        return true;
    }
    if (frame.rax == 22 || frame.rax == 293) { // pipe/pipe2, real Linux endpoints
        std::array<int32_t, 2> slots{-1, -1}, pipe{-1, -1};
        unsigned found = 0;
        for (std::size_t i = 0; i < files_->descriptors.size() && found < 2; ++i)
            if (files_->descriptors[i] == -1) slots[found++] = static_cast<int32_t>(i);
        if (found != 2) { result = -24; return true; }
        const auto flags = frame.rax == 293 ? static_cast<uint32_t>(frame.rsi) : 0u;
        result = Call(59, pointer(pipe.data()), flags);
        if (result) return true;
        if (!memory.CopyOut(frame.rdi, slots.data(), sizeof(slots))) {
            Call(57, pipe[0]); Call(57, pipe[1]); result = -14; return true;
        }
        for (unsigned i = 0; i < 2; ++i) {
            files_->descriptors[slots[i]] = pipe[i];
            files_->closeOnExec[slots[i]] = (flags & 0x80000) != 0;
            files_->offsets[slots[i]].reset();
            files_->identities[slots[i]]=std::make_shared<DescriptorIdentity>(); files_->epolls[slots[i]].reset();
        }
        return true;
    }
    if (frame.rax == 7 || frame.rax == 271) { // poll/ppoll, translated descriptors
        struct PollFd { int32_t fd; int16_t events, revents; };
        static_assert(sizeof(PollFd) == 8, "Linux pollfd ABI");
        if (frame.rsi > files_->descriptors.size()) { result = -22; return true; }
        const auto count = static_cast<std::size_t>(frame.rsi);
        std::array<PollFd, 64> guest{}, kernel{};
        if (count && !memory.CopyIn(guest.data(), frame.rdi, count * sizeof(PollFd))) { result = -14; return true; }
        std::array<int64_t, 2> timeout{};
        bool finite;
        if (frame.rax == 271) {
            if (frame.r10) { result = -95; return true; } // Linux signal delivery is not ported
            finite = frame.rdx != 0;
            if (finite && !memory.CopyIn(timeout.data(), frame.rdx, sizeof(timeout))) { result = -14; return true; }
            if (timeout[0] < 0 || timeout[1] < 0 || timeout[1] >= 1000000000) { result = -22; return true; }
        } else {
            const auto milliseconds = static_cast<int32_t>(frame.rdx);
            finite = milliseconds >= 0;
            if (finite) { timeout[0] = milliseconds / 1000; timeout[1] = (milliseconds % 1000) * 1000000LL; }
        }
        const auto started = Monotonic100ns();
        const auto fraction = static_cast<uint64_t>((timeout[1] + 99) / 100);
        const auto seconds = static_cast<uint64_t>(timeout[0]);
        const auto duration = seconds > (UINT64_MAX - fraction) / 10000000 ? UINT64_MAX : seconds * 10000000 + fraction;
        const auto deadline = retryPoll ? ioDeadline_ : (duration > UINT64_MAX - started ? UINT64_MAX : started + duration);
        for (;;) {
            bool hasKernel = false;
            for (std::size_t i = 0; i < count; ++i) {
                kernel[i] = {-1, guest[i].events, 0}; guest[i].revents = 0;
                const auto slot = guest[i].fd;
                if (slot < 0) continue;
                if (slot >= static_cast<int32_t>(files_->descriptors.size()) || files_->descriptors[slot] == -1) { guest[i].revents = 0x20; continue; }
                const auto fd = files_->descriptors[slot];
                const auto identity=files_->identities[slot];
                if(identity && identity->HostIo()) {guest[i].revents=static_cast<std::int16_t>(identity->PollHost(static_cast<std::uint16_t>(guest[i].events)));continue;}
                if(files_->epolls[slot] && (guest[i].events&1) && HostEvents(*files_->epolls[slot],nullptr,0,false))guest[i].revents|=1;
                if (fd >= 0) {
                    kernel[i].fd=static_cast<int32_t>(fd);
                    if(files_->identities[slot] && files_->identities[slot]->signal)kernel[i].events&=1;
                    hasKernel=true;continue;
                }
                uint16_t available = 0;
                if (fd == -3) { PumpInput(); if (!input_->events.empty()) available = 0x41; }
                else if (fd == -2) { if (*files_->offsets[slot] < UserDevices::Width * 4 * UserDevices::Height) available = 0x104; }
                else if (devices_) available = devices_->ConsolePoll(fd == -5);
                guest[i].revents = static_cast<int16_t>(available & (static_cast<uint16_t>(guest[i].events) | 0x38));
            }
            if (hasKernel) {
                std::array<int64_t, 2> immediate{};
                result = Call(73, pointer(kernel.data()), count, pointer(immediate.data()));
                if (result < 0) return true;
            }
            result = 0;
            for (std::size_t i = 0; i < count; ++i) {
                guest[i].revents |= kernel[i].revents;
                if (guest[i].revents) ++result;
            }
            const auto now = Monotonic100ns();
            if (result || (finite && now >= deadline)) {
                if (count && !memory.CopyOut(frame.rdi, guest.data(), count * sizeof(PollFd))) { result = -14; return true; }
                if (frame.rax == 271 && finite) {
                    const auto left = now < deadline ? deadline - now : 0;
                    timeout = {static_cast<int64_t>(left / 10000000), static_cast<int64_t>((left % 10000000) * 100)};
                    if (!memory.CopyOut(frame.rdx, timeout.data(), sizeof(timeout))) result = -14;
                }
                return true;
            }
            const auto ticks = finite ? (std::min)(deadline - now, uint64_t(100000)) : 100000;
            if (cooperative_) {
                interestCount_=count;
                for (std::size_t i=0;i<count;++i) interests_[i]={guest[i].fd,guest[i].events};
                ioDeadline_=finite ? deadline : UINT64_MAX; ioPoll_=true; ioTimer_=false; ioPending_=true;
                result=-11; return true;
            }
            std::array<int64_t, 2> delay{0, static_cast<int64_t>(ticks * 100)};
            result = Call(101, pointer(delay.data()));
            if (result < 0) return true;
        }
    }
    if(frame.rax==92 || frame.rax==94 || frame.rax==93){
        if(frame.rax==93){const auto slot=static_cast<std::int32_t>(frame.rdi);result=slot<0 || slot>=64 || files_->descriptors[slot]<0?-9:Call(55,files_->descriptors[slot],frame.rsi,frame.rdx);}
        else {std::string path;result=pathAt(frame.rdi,path);if(!result)result=Call(54,-100,pointer(path.c_str()),frame.rsi,frame.rdx,frame.rax==94?0x100:0);}
        return true;
    }
    if(frame.rax==280 || frame.rax==268 || frame.rax==452 || frame.rax==260){
        std::string path;std::int64_t dir=-100;const bool times=frame.rax==280;
        if(frame.rsi){result=pathAt(frame.rsi,path);if(result)return true;if(!directory(frame.rdi,path,dir)){result=-9;return true;}}
        else {const auto slot=static_cast<std::int32_t>(frame.rdi);if(!times || slot<0 || slot>=64 || files_->descriptors[slot]<0){result=-9;return true;}dir=files_->descriptors[slot];}
        if(times){std::array<std::int64_t,4> values{};if(frame.rdx && !memory.CopyIn(values.data(),frame.rdx,sizeof values)){result=-14;return true;}
            result=Call(88,dir,frame.rsi?pointer(path.c_str()):0,frame.rdx?pointer(values.data()):0,frame.r10);
        }else if(frame.rax==260)result=Call(54,dir,pointer(path.c_str()),frame.rdx,frame.r10,frame.r8);
        else result=Call(frame.rax==452?452:53,dir,pointer(path.c_str()),frame.rdx,frame.rax==452?frame.r10:0);
        return true;
    }
    if (frame.rax == 59) {
        std::string path;
        result = pathAt(frame.rdi, path);
        if (result) return true;
        NativeElfArguments arguments;
        arguments.argv.clear();
        std::size_t total = 0;
        auto strings = [&](std::uint64_t table, std::vector<std::string>& values) -> std::int64_t {
            if (!table) return 0;
            for (std::uint64_t i = 0; i <= 32; ++i) {
                std::uint64_t address;
                if (table > UINT64_MAX - i * 8 || !memory.CopyIn(&address, table + i * 8, 8)) return -14;
                if (!address) return 0;
                if (i == 32) return -7;
                std::string value;
                const auto status = pathAt(address, value);
                if (status) return status == -36 ? -7 : status;
                if (value.size() + 1 > 8192 - total) return -7;
                total += value.size() + 1;
                values.push_back(std::move(value));
            }
            return -7;
        };
        result = strings(frame.rsi, arguments.argv);
        if (!result) result = strings(frame.rdx, arguments.environment);
        if (result) return true;
        auto image = std::make_unique<ExecImage>();
        result = LoadExecImage(path, *image);
        if (result) return true;
        if(!image->scriptPrefix.empty()){
            std::vector<std::string> values=image->scriptPrefix;
            if(!arguments.argv.empty())values.insert(values.end(),arguments.argv.begin()+1,arguments.argv.end());
            if(values.size()>32){result=-7;return true;}
            std::size_t bytes=0;for(const auto& value:arguments.environment)bytes+=value.size()+1;
            for(const auto& value:values)bytes+=value.size()+1;
            if(bytes>8192){result=-7;return true;}arguments.argv=std::move(values);
        }
        arguments.auxEntry=image->auxEntry; arguments.auxPhdr=image->auxPhdr; arguments.auxPhnum=image->auxPhnum;
        arguments.auxBase=image->auxBase; arguments.execPath=image->arguments.execPath;
        image->arguments = std::move(arguments);
        pending_ = std::move(image);
        return true;
    }
    if (frame.rax == 35 || frame.rax == 230) {
        std::array<int64_t, 2> delay{}, remaining{};
        const bool clock=frame.rax==230;
        const auto requested=clock ? frame.rdx : frame.rdi, remainder=clock ? frame.r10 : frame.rsi;
        const auto clockId=clock ? static_cast<std::int32_t>(frame.rdi) : 1;
        const auto flags=clock ? static_cast<std::uint32_t>(frame.rsi) : 0;
        if (!memory.CopyIn(delay.data(),requested,sizeof(delay))) { result=-14; return true; }
        if (delay[0]<0 || delay[1]<0 || delay[1]>=1000000000 || (flags&~1u)) { result=-22; return true; }
        if (!cooperative_) {
            result=clock ? Call(115,clockId,flags,pointer(delay.data()),remainder ? pointer(remaining.data()) : 0) :
                Call(101,pointer(delay.data()),remainder ? pointer(remaining.data()) : 0);
            if (result==-4 && !(flags&1) && remainder && !memory.CopyOut(remainder,remaining.data(),sizeof(remaining))) result=-14;
            return true;
        }
        if (clockId!=0 && clockId!=1 && clockId!=7) { result=clockId==2 || clockId==3 ? -95 : -22; return true; }
        if (!retryTimer) {
            std::array<std::int64_t,2> now{};
            result=ContextCall(113,clockId,pointer(now.data()));
            if (result<0) return true;
            timerClock_=(flags&1) ? clockId : -1;
            timerTarget_=delay; timerSyscall_=frame.rax;
            if (!(flags&1)) {
                const auto nanos=static_cast<std::uint64_t>((delay[1]+99)/100);
                const auto seconds=static_cast<std::uint64_t>(delay[0]);
                const auto start=Monotonic100ns();
                if (nanos>UINT64_MAX-start || seconds>(UINT64_MAX-start-nanos)/10000000) { result=-75; return true; }
                ioDeadline_=start+seconds*10000000+nanos;
            }
        }
        if (TimerReady()) { result=timerError_; return true; }
        interestCount_=0; ioPoll_=false; ioTimer_=true; ioPending_=true;
        result=-11;
        return true;
    }
    if (frame.rax == 79) {
        const auto size = static_cast<std::size_t>((std::min)(frame.rsi, std::uint64_t(4096)));
        if (!size) { result = -22; return true; }
        std::vector<char> path(size);
        result = Call(17, pointer(path.data()), size);
        if (result > 0 && (result > static_cast<int64_t>(size) || !memory.CopyOut(frame.rdi, path.data(), static_cast<std::size_t>(result)))) result = -14;
        return true;
    }
    if (frame.rax == 82) {
        std::string oldPath, newPath;
        result = pathAt(frame.rdi, oldPath);
        if (!result) result = pathAt(frame.rsi, newPath);
        if (!result) result = Call(38, -100, pointer(oldPath.c_str()), -100, pointer(newPath.c_str()));
        return true;
    }
    if (frame.rax == 90 || frame.rax == 87) {
        std::string path;
        result = pathAt(frame.rdi, path);
        if (!result) result = frame.rax == 90 ? Call(53, -100, pointer(path.c_str()), frame.rsi) :
            Call(35, -100, pointer(path.c_str()), 0);
        return true;
    }
    if (frame.rax == 81) { // fchdir: acquire an independent reference before changing cwd
        const auto slot = static_cast<std::int32_t>(frame.rdi);
        if (slot < 0 || slot >= static_cast<std::int32_t>(files_->descriptors.size()) || files_->descriptors[slot] == -1) result = -9;
        else if (files_->descriptors[slot] < 0) result = -20;
        else {
            const auto next = Call(23, files_->descriptors[slot]);
            result = next < 0 ? next : ContextCall(50, next);
            if (!result) { ContextCall(57, fs_->directory); fs_->directory = next; }
            else if (next >= 0) ContextCall(57, next);
        }
        return true;
    }
    if (frame.rax == 80 || frame.rax == 83) {
        std::string path;
        result = pathAt(frame.rdi, path);
        if (!result && frame.rax == 83) result = Call(34, -100, pointer(path.c_str()), static_cast<uint32_t>(frame.rsi));
        else if (!result) {
            const auto next = Call(56, -100, pointer(path.c_str()), 0x290000);
            result = next < 0 ? next : ContextCall(50, next);
            if (!result) { ContextCall(57, fs_->directory); fs_->directory = next; }
            else if (next >= 0) ContextCall(57, next);
        }
        return true;
    }
    if (frame.rax == 63) { // x86-64 uname -> asm-generic uname
        std::array<char, 390> uts = {};
        result = Call(160, pointer(uts.data()));
        if (!result && !memory.CopyOut(frame.rdi, uts.data(), uts.size())) result = -14;
        return true;
    }
    if (frame.rax == 228) {
        std::array<int64_t, 2> time = {};
        result = Call(113, static_cast<int32_t>(frame.rdi), pointer(time.data()));
        if (!result && !memory.CopyOut(frame.rsi, time.data(), sizeof(time))) result = -14;
        return true;
    }
    if (frame.rax == 32 || frame.rax == 33 || frame.rax == 292 || frame.rax == 72) {
        const auto source = static_cast<int32_t>(frame.rdi);
        if (source < 0 || source >= static_cast<int32_t>(files_->descriptors.size()) || files_->descriptors[source] == -1) {
            result = -9; return true;
        }
        const auto fd = files_->descriptors[source];
        const auto command = static_cast<int32_t>(frame.rsi);
        if (frame.rax == 72 && command != 0 && command != 1030) {
            const auto identity=files_->identities[source];
            if((command==1033 || command==1034) && fd>=0 && identity && identity->memfd) {
                if(command==1034) result=identity->seals;
                else if(identity->seals&1) result=-1;
                else if(frame.rdx&~3ULL) result=-95; // Only SEAL_SEAL/SHRINK are guaranteed by the NOMMU frontend.
                else { identity->seals|=static_cast<std::uint32_t>(frame.rdx); result=0; }
                return true;
            }
            if (command == 1) result = files_->closeOnExec[source] ? 1 : 0;
            else if (command == 2) { files_->closeOnExec[source] = (frame.rdx & 1) != 0; result = 0; }
            else if ((command == 3 || command == 4) && fd >= 0) {
                result=Call(25,fd,command,frame.rdx);
                if(command==3 && result>=0 && identity && identity->signal)result&=~3LL;
            }
            else if (command == 4 && fd == -4 && !(frame.rdx & ~0x800ULL)) { input_->consoleReadNonblocking = (frame.rdx & 0x800) != 0; result = 0; }
            else if (command == 3 && fd == -4) result = input_->consoleReadNonblocking ? 0x800 : 0;
            else if (command == 3) result = fd == -5 || fd == -2 ? 1 : 0x800;
            else result = -95; // transport flags/locking are not kernel file operations
            return true;
        }
        bool cloexec = frame.rax == 72 && command == 1030;
        int32_t target = 0;
        if (frame.rax == 33 || frame.rax == 292) {
            target = static_cast<int32_t>(frame.rsi);
            if (frame.rax == 292) {
                if (frame.rdx & ~0x80000ULL || target == source) { result = -22; return true; }
                cloexec = (frame.rdx & 0x80000) != 0;
            }
            if (target < 0 || target >= static_cast<int32_t>(files_->descriptors.size())) { result = -9; return true; }
            if (target == source) { result = target; return true; }
        } else {
            if (frame.rax == 72) {
                if (frame.rdx >= files_->descriptors.size()) { result = -22; return true; }
                target = static_cast<int32_t>(frame.rdx);
            }
            while (target < static_cast<int32_t>(files_->descriptors.size()) && files_->descriptors[target] != -1) ++target;
            if (target == static_cast<int32_t>(files_->descriptors.size())) { result = -24; return true; }
        }
        const auto duplicate = fd >= 0 ? Call(23, fd) : fd;
        if (fd >= 0 && duplicate < 0) { result = duplicate; return true; }
        // Duplicate first: failure must preserve an existing target descriptor.
        if(files_->identities[target])CloseMqueue(files_->identities[target]->mqueue);
        if (files_->descriptors[target] >= 0) Call(57, files_->descriptors[target]);
        files_->descriptors[target] = duplicate;
        files_->offsets[target] = files_->offsets[source];
        files_->identities[target]=files_->identities[source]; files_->epolls[target]=files_->epolls[source];
        files_->closeOnExec[target] = cloexec;
        result = target; return true;
    }
    if (frame.rax == 257) { // openat: validate guest path before entering kernel
        std::string path;
        for (std::uint64_t i = 0; i < 4096; ++i) {
            char ch;
            if (i > UINT64_MAX - frame.rsi || !memory.CopyIn(&ch, frame.rsi + i, 1)) { result = -14; return true; }
            if (!ch) {
                std::int64_t dir;
                if (!directory(frame.rdi, path, dir)) { result = -9; return true; }
                for (std::size_t slot = 0; slot < files_->descriptors.size(); ++slot) {
                    if (files_->descriptors[slot] != -1) continue;
                    files_->closeOnExec[slot] = (frame.rdx & 0x80000) != 0;
                    files_->identities[slot]=std::make_shared<DescriptorIdentity>(); files_->epolls[slot].reset();
                    files_->identities[slot]->procPid=ProcRequest(frame,memory);
                    if(devices_ && path=="/dev/dri/card0"){
                        if((frame.rdx&~0x88802ULL) || (frame.rdx&3)!=2){result=-22;return true;}
                        const auto fd=Call(19,0,0x800);if(fd<0){result=fd;return true;}
                        try{files_->identities[slot]->drm=DrmFile::Open(*devices_);}catch(...){Call(57,fd);throw;}
                        files_->identities[slot]->drm->nonblocking=(frame.rdx&0x800)!=0;files_->descriptors[slot]=fd;files_->offsets[slot].reset();result=slot;
                        diagnostics::Emit("drm","M18 UWP virtual KMS card opened; render/PRIME=false; atomic=true; GEM names=true");return true;
                    }
                    if (devices_ && path == "/dev/input/event0") {
                        if ((frame.rdx & ~0x88000ULL) != 0 && (frame.rdx & ~0x88000ULL) != 0x800) { result = -95; return true; }
                        files_->descriptors[slot] = -3; result = static_cast<int64_t>(slot); return true;
                    }
                    if(devices_ && (path=="/dev/snd/controlC0" || path=="/dev/snd/pcmC0D0p")) {
                        const bool control=path=="/dev/snd/controlC0";const auto mode=frame.rdx&3;
                        if((frame.rdx&~0x88803ULL) || (!control && mode!=1 && mode!=2) || mode==3){result=-95;return true;}
                        std::shared_ptr<HostPcm> stream;
                        if(!control){stream=HostPcm::Create(devices_->audio,result);if(!stream)return true;}
                        auto description=std::make_shared<AlsaPcm>(stream,devices_->audio);description->nonblocking=(frame.rdx&0x800)!=0;
                        const auto fd=Call(19,0,0x800);if(fd<0){result=fd;return true;}
                        files_->identities[slot]->alsa=std::move(description);files_->identities[slot]->audio=std::move(stream);
                        files_->descriptors[slot]=fd;files_->offsets[slot].reset();result=static_cast<std::int64_t>(slot);
                        diagnostics::Emit("audio",control?"ALSA control opened":"ALSA playback opened");return true;
                    }
                    if (devices_ && (path == "/dev/dsp" || path == "/dev/dsp0")) {
                        if((frame.rdx&3)!=1 || (frame.rdx&~0x88801ULL)) {result=-95;return true;}
                        auto stream=HostPcm::Create(devices_->audio,result);if(!stream)return true;
                        stream->nonblocking=(frame.rdx&0x800)!=0;
                        const auto fd=Call(19,0,0x800);if(fd<0){result=fd;return true;}
                        files_->identities[slot]->audio=std::move(stream);files_->descriptors[slot]=fd;
                        files_->offsets[slot].reset();result=static_cast<std::int64_t>(slot);
                        diagnostics::Emit("audio","OSS playback open; fd="+std::to_string(slot));return true;
                    }
                    if (devices_ && path == "/dev/fb0") {
                        if ((frame.rdx & ~0x88000ULL) != 1) { result = -95; return true; }
                        files_->offsets[slot] = std::make_shared<std::size_t>(0); files_->descriptors[slot] = -2;
                        result = static_cast<int64_t>(slot); return true;
                    }
                    const auto fd = Call(56, dir, pointer(path.c_str()), static_cast<uint32_t>(frame.rdx),
                        static_cast<uint32_t>(frame.r10));
                    if (fd < 0) result = fd;
                    else { files_->descriptors[slot] = fd; result = static_cast<int64_t>(slot); }
                    return true;
                }
                result = -24; return true;
            }
            path.push_back(ch);
        }
        result = -36; return true;
    }
    if (frame.rax != 0 && frame.rax != 1 && frame.rax != 3 && frame.rax != 8 && frame.rax != 74 && frame.rax != 75 && frame.rax != 217) return false;
    const auto slot = static_cast<int32_t>(frame.rdi);
    if (slot < 0 || slot >= static_cast<int32_t>(files_->descriptors.size()) || IoDescriptor(slot) == -1) {
        result = -9; return true;
    }
    const auto fd = IoDescriptor(slot);
    if (frame.rax == 3) {
        result = fd >= 0 ? Call(57, fd) : 0;
        // Linux retires the fd even when flush/close returns EIO or EINTR.
        // Keeping this slot could redirect a retry to a reused kernel fd.
        if(files_->identities[slot])CloseMqueue(files_->identities[slot]->mqueue);
        files_->descriptors[slot] = -1; files_->closeOnExec[slot] = false; files_->offsets[slot].reset(); files_->identities[slot].reset(); files_->epolls[slot].reset();
        return true;
    }
    if (fd == -4 || fd == -5) {
        if (!devices_) result = -38;
        else if (frame.rdx > static_cast<std::uint64_t>(SIZE_MAX)) result = -22;
        else if (fd == -4 && frame.rax == 0) {
            do {
                result = devices_->ConsoleRead(memory, frame.rsi, static_cast<std::size_t>(frame.rdx));
                if (result != -11 || input_->consoleReadNonblocking) break;
                if (cooperative_) { WaitForIo(slot,1); break; }
                std::array<int64_t, 2> delay{0, 10000000};
                const auto waited = Call(101, pointer(delay.data()));
                if (waited < 0) { result = waited; break; }
            } while (true);
        }
        else if (fd == -5 && frame.rax == 1) result = devices_->ConsoleWrite(memory, frame.rsi, static_cast<std::size_t>(frame.rdx));
        else result = frame.rax == 0 || frame.rax == 1 ? -9 : -95;
        return true;
    }
    if (fd == -3) {
        if (frame.rax == 3) { files_->descriptors[slot] = -1; result = 0; return true; }
        if (frame.rax != 0) { result = -95; return true; }
        if (frame.rdx < sizeof(InputEvent)) { result = -22; return true; }
        PumpInput();
        if (input_->events.empty()) result = -11;
        else if (!memory.CopyOut(frame.rsi, &input_->events.front(), sizeof(InputEvent))) result = -14;
        else { input_->events.pop_front(); result = sizeof(InputEvent); }
        return true;
    }
    if (fd == -2) { // Host framebuffer transport, not a kernel fbdev driver.
        if (frame.rax == 3) { files_->descriptors[slot] = -1; result = 0; return true; }
        const auto pitch = UserDevices::Width * 4;
        auto& offset = *files_->offsets[slot];
        if (frame.rax != 1) { result = -95; return true; }
        if (frame.rdx != pitch || offset >= pitch * UserDevices::Height) { result = -22; return true; }
        std::array<unsigned char, UserDevices::Width * 4> row;
        if (!memory.CopyIn(row.data(), frame.rsi, row.size())) { result = -14; return true; }
        if (!devices_->WritePixels(0, static_cast<unsigned>(offset / pitch), UserDevices::Width, 1, row.data(), row.size(), pitch)) result = -5;
        else { offset += pitch; result = pitch; }
        return true;
    }
    if (frame.rax == 3) { result = Call(57, fd); if (!result) files_->descriptors[slot] = -1; return true; }
    if (frame.rax == 74 || frame.rax == 75) { result = Call(frame.rax==74?82:83, fd); return true; }
    if (frame.rax == 8) { result = Call(62, fd, static_cast<int64_t>(frame.rsi), static_cast<int32_t>(frame.rdx)); return true; }
    const auto size = static_cast<std::size_t>((std::min)(frame.rdx, std::uint64_t(65536)));
    if (!size) { result = 0; return true; }
    std::vector<unsigned char> bytes(size);
    if ((frame.rax==0 || frame.rax==217) && (!memory.CopyIn(bytes.data(),frame.rsi,size) ||
        !memory.CopyOut(frame.rsi,bytes.data(),size))) { result=-14; return true; }
    if (frame.rax == 1 && !memory.CopyIn(bytes.data(), frame.rsi, size)) { result = -14; return true; }
    if(frame.rax==0 && TerminalRead(fd,slot,{{frame.rsi,size}},memory,result))return true;
    result = frame.rax==217 ? Call(61,fd,pointer(bytes.data()),size) :
        IoCall(frame.rax==0 ? 63 : 64,fd,pointer(bytes.data()),size,slot,frame.rax==0 ? 1 : 4);
    if (result > static_cast<int64_t>(size)) { result = -5; return true; }
    if ((frame.rax == 0 || frame.rax == 217) && result > 0 && !memory.CopyOut(frame.rsi, bytes.data(), static_cast<std::size_t>(result))) result = -14;
    return true;
}
} } }


#include "kernel_ipc.h"
#include "kernel_ipc_namespace.h"
