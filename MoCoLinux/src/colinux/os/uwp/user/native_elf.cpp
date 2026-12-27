#include "native_task_limits.h"
#include "native_worker_context.h"
#include "native_preemption.h"
#include "diagnostic_log.h"
#include "native_fs_probe.h"
/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "native_elf.h"
#include "native_region.h"
#include "native_host.h"
#include "native_image_region.h"
#include "native_mappings.h"
#include "elf_stage.h"
#include "user_syscalls.h"
#include "native_process_state.h"
#include "user_devices.h"
#include <windows.h>
#include "native_signal_context.h"
#include <algorithm>
#include <cstring>
#include <new>
#include <cstdio>
#include <thread>
#include <condition_variable>

namespace moco { namespace uwp {
#if defined(_M_X64)
namespace {
constexpr std::uint64_t GuestStackBytes=8*1024*1024;
constexpr std::uint64_t StackScratchBytes=64*1024;
using NativeState=NativeEntryState;
static_assert(offsetof(NativeState, initialWords) == 24 && offsetof(NativeState, wordCount) == 32,
    "Native entry assembly layout");
static_assert(offsetof(NativeState, resumeContext) == 40 && offsetof(NativeState, resumeError) == 88,
    "Native resume assembly layout");
static_assert(offsetof(NativeState,dispatchTop)==152&&offsetof(NativeState,dispatchFunction)==160&&offsetof(DISPATCHER_CONTEXT,HandlerData)==56,"Native signal dispatch assembly layout");
static_assert(offsetof(NativeState,stackBytes)==96 && GuestStackBytes%4096==0,"Native stack assembly layout");
static_assert(offsetof(NativeState,hostBase)==104 && offsetof(NativeState,guestBase)==120 && offsetof(NativeState,mainBase)==136,"Native guest stack/TEB layout");
extern "C" void MocoNativeEnter(std::uint64_t entry, NativeState* state);
extern "C" void MocoNativeLeave();
extern "C" void MocoNativeDispatchEntry();
extern "C" std::uint64_t MocoNativeReadFsBase();
extern "C" void MocoNativeWriteFsBase(std::uint64_t);
class NativeCopySpace final : public UserAddressSpace {
public:
    NativeCopySpace(NativeImageRegion& region, NativeState& state,NativeMappings& mappings) : region_(region), state_(state),mappings_(mappings) {}
    bool CopyIn(void* output, std::uint64_t address, std::size_t size) const override {
        if (StackRange(address, size) && (!size || output)) {
            if (size) std::memcpy(output, reinterpret_cast<const void*>(address), size);
            return true;
        }
        if (mappings_.CopyIn(output, address, size)) return true;
        const auto base = reinterpret_cast<std::uintptr_t>(region_.Base());
        return address >= base && address - base <= region_.Size() &&
            region_.Read(static_cast<std::size_t>(address - base), output, size);
    }
    bool CopyOut(std::uint64_t address, const void* input, std::size_t size) override {
        if (StackRange(address, size) && (!size || input)) {
            if (size) std::memcpy(reinterpret_cast<void*>(address), input, size);
            return true;
        }
        if (mappings_.CopyOut(address, input, size)) return true;
        const auto base = reinterpret_cast<std::uintptr_t>(region_.Base());
        return address >= base && address - base <= region_.Size() &&
            region_.Write(static_cast<std::size_t>(address - base), input, size);
    }
    std::int64_t MapAnonymous(std::uint64_t a, std::uint64_t n, unsigned p, bool exact) override { return mappings_.MapAnonymous(a, n, p, exact); }
    std::int64_t MapSharedAnonymous(std::uint64_t a,std::uint64_t n,unsigned p,bool exact) override { return mappings_.MapSharedAnonymous(a,n,p,exact); }
    std::int64_t MapFile(std::uint64_t a,std::uint64_t n,unsigned p,bool shared,std::uint64_t offset,const std::shared_ptr<UserMappedFile>& file,bool mayWrite,bool exact=false) override {
        return mappings_.MapFile(a,n,p,shared,offset,file,mayWrite,exact);
    }
    std::int64_t SyncMapped(std::uint64_t a,std::uint64_t n,unsigned flags) override { return mappings_.SyncMapped(a,n,flags); }
    std::int64_t FlushFileMappings() override { return mappings_.FlushFileMappings(); }
    std::int64_t RefreshFileMappings() override { return mappings_.RefreshFileMappings(); }
    bool SignalStack(std::uint64_t address,std::uint64_t size)const {
        if(!size||address>=UserMmu::UserEnd||size>UserMmu::UserEnd-address)return false;
        if(address>=state_.mainLimit&&address<=state_.mainBase&&size<=state_.mainBase-address)return true;
        const auto base=reinterpret_cast<std::uintptr_t>(region_.Base());
        if(address>=base&&address-base<=region_.Size()&&size<=region_.Size()-(address-base)){for(auto page=(address-base)/4096;page<=(address-base+size-1)/4096;++page)if(region_.ProcAccess()[page]!=NativeRegion::Access::ReadWrite)return false;return true;}
        return mappings_.SignalStack(address,size);
    }
    bool MappedAddress(std::uint64_t address)const {const auto base=reinterpret_cast<std::uintptr_t>(region_.Base());return (address>=base&&address-base<region_.Size())||(address>=state_.mainLimit&&address<state_.mainBase)||mappings_.MappedAddress(address);}
    void ProcMaps(NativeProcMaps& out)const {mappings_.ProcMaps(out);}
    void GuestExecutePages(std::vector<NativePreemptionClock::Range>& pages)const {mappings_.GuestExecutePages(pages);}
    std::uint64_t ProcBytes()const {return mappings_.ProcBytes();}
    bool HasFileMappings() const override { return mappings_.HasFileMappings() || mappings_.HasModules(); }
    bool FileBusAddress(std::uint64_t a) const override { return mappings_.FileBusAddress(a); }
    std::int64_t MapExecutableModule(const ModuleLayout& m,ModuleMapInfo& info) override { return mappings_.MapExecutableModule(m,info); }
    void ModuleHandler(void* handler,void* cookie) { mappings_.ModuleHandler(handler,cookie); }
    bool ModuleCode(std::uint64_t a) const { return mappings_.ModuleCode(a); }
    bool ModuleSite(std::uint64_t a) const { return mappings_.ModuleSite(a); }
    bool ModuleFs(std::uint64_t a,SoftwareFsInstruction& d) const {return mappings_.ModuleFs(a,d);}
    std::int64_t Protect(std::uint64_t a, std::uint64_t n, unsigned p) override {
        if(p==1 && n && region_.SealRead(a,n)) return 0;
        return mappings_.Protect(a, n, p);
    }
    std::int64_t Unmap(std::uint64_t a, std::uint64_t n) override { return mappings_.Unmap(a, n); }
    std::int64_t PublishShared() { return mappings_.PublishShared(); }
    std::int64_t Capture(NativeMappings::Image& image) { return mappings_.Capture(image); }
    std::int64_t Activate(const NativeMappings::Image& image) { return mappings_.SwitchBank(image); }
    void ReleaseUnused(const NativeMappings::Image* const* images, std::size_t count) { mappings_.ReleaseUnused(images,count); }
private:
    bool StackRange(std::uint64_t address, std::size_t size) const {
        if (!state_.savedStack) return false;
        const auto low = state_.mainLimit;
        const auto high = state_.mainBase;
        return address >= low && address <= high && size <= high - address;
    }
    NativeImageRegion& region_;
    NativeState& state_;
    NativeMappings& mappings_;
};
struct Session : NativeWorkerContext {
    // state and continuation are worker-local.
    // // first: the native exception bridge reads its dispatch stack
    Session(UserDevices& devices,UserSyscallBackend* services,std::shared_ptr<NativeSharedVm> shared=std::make_shared<NativeSharedVm>()) : devices(devices),vm(shared?std::move(shared):throw std::invalid_argument("null shared VM")),vmBarrier(vm->barrier),dispatchRouter(vm->dispatch),region(vm->region),memory(region,state,vm->mappings),syscalls(memory,&devices,services),backend(services){process=services&&services->ProcessState()?services->ProcessState():&localProcess;fsEnabled=RuntimeUsesNativeFs();hostFs=fsEnabled?MocoNativeReadFsBase():0;}
    UserDevices& devices;
    std::shared_ptr<NativeSharedVm> vm;
    NativeVmBarrier& vmBarrier;
    NativeDispatchRouter& dispatchRouter;
    NativeImageRegion& region;
    NativeElfArguments arguments;
    std::uint64_t argAddress=0,argBytes=0;
    NativeCopySpace memory;
    UserSyscalls syscalls;
    UserSyscallBackend* backend;
    std::function<std::int64_t(const X64SyscallFrame&)> parallelWake;
    NativePreemptionClock* preemption=nullptr;
    NativePreemptionClock::Time::time_point preemptionDeadline;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> executable;
    std::vector<std::uint64_t> sites;
    std::map<std::uint64_t,SoftwareFsInstruction> fsSites;
    std::function<void()> meter;
    std::function<void(unsigned)> discardSignal;

};
void SignalBounds(Session& session){
    auto base=session.normalBase,limit=session.normalLimit;
    if(!(session.process->altStack.flags&2)){base=(std::max)(base,session.process->altStack.address+session.process->altStack.size);limit=(std::min)(limit,session.process->altStack.address);}
    for(std::size_t i=0;i<session.signalDepth;++i){base=(std::max)(base,session.signalFrames[i].runBase);limit=(std::min)(limit,session.signalFrames[i].runLimit);}
    session.state.guestBase=base;session.state.guestLimit=limit;
}
void SetSignalMask(Session::SignalFrame& frame,std::uint64_t mask){frame.mask=mask;std::memcpy(frame.bytes.data()+NativeSigContextOffset+offsetof(NativeSignalContext,mask),&mask,8);std::memcpy(frame.bytes.data()+NativeSigContextOffset+offsetof(NativeSignalContext,registers)+21*8,&mask,8);}
bool SignalFailure(Session& session){session.result.status=0;session.result.terminationSignal=11;session.result.exitCode=139;return false;}
bool DeliverSignal(Session& session, CONTEXT& context)
{
    auto& process=*session.process;
    while(const auto signal=process.NextSignal(~process.mask)){
        const auto info=process.PendingInfo(signal);process.ConsumeSignal(NativeProcessState::Bit(signal));const auto action=process.Actions()[signal-1];
        if(action.handler==1||(!action.handler&&NativeProcessState::IgnoredDefault(signal)))continue;
        if(!action.handler&&NativeProcessState::StopDefault(signal)){process.Stop(signal);return true;}
        auto code=[&](std::uint64_t a){for(const auto& r:session.executable)if(a>=r.first&&a<r.second)return true;return session.memory.ModuleCode(a);};
        if(!action.handler){session.result.status=0;session.result.terminationSignal=signal;session.result.exitCode=128+signal;return false;}
        if(session.signalDepth>=NativeSignalDepth||!code(action.handler)||!code(action.restorer))return SignalFailure(session);
        std::uint64_t base=session.normalBase,limit=session.normalLimit,top=context.Rsp;
        if(session.signalDepth){const auto& current=session.signalFrames[session.signalDepth-1];if(top>=current.runLimit&&top<=current.runBase){base=current.runBase;limit=current.runLimit;}}
        if((action.flags&0x08000000)&&!(process.altStack.flags&2)&&!process.OnAltStack(context.Rsp)){base=process.altStack.address+process.altStack.size;limit=process.altStack.address;top=base;}
        if(top<limit||top>base||top-limit<NativeSignalFrameBytes+512)return SignalFailure(session);
        const auto address=((top-128-NativeSignalFrameBytes)&~std::uint64_t(63))-8;
        if(address<limit||!session.memory.SignalStack(address,NativeSignalFrameBytes))return SignalFailure(session);
        auto& frame=session.signalFrames[session.signalDepth];frame={};frame.context=context;frame.mask=process.mask;frame.address=address;frame.runBase=base;frame.runLimit=limit;frame.oldAlt=process.altStack;
        NativeSignalContext uc;NativeSaveSignalContext(context,uc);uc.stack=process.altStack;if(process.OnAltStack(context.Rsp))uc.stack.flags|=1;uc.mask[0]=process.mask;uc.registers[21]=process.mask;uc.registers[22]=info.address;uc.registers[20]=signal==11?14:signal==4?6:signal==8?0:signal==5?3:0;
        uc.fpregs=address+NativeSigFpOffset;std::memcpy(frame.bytes.data(),&action.restorer,8);std::memcpy(frame.bytes.data()+NativeSigContextOffset,&uc,sizeof uc);std::memcpy(frame.bytes.data()+NativeSigFpOffset,&context.FltSave,512);const auto abi=info.Abi(signal);std::memcpy(frame.bytes.data()+NativeSigInfoOffset,abi.data(),abi.size());
        ++session.signalDepth;
        if((action.flags&0x08000000)&&(process.altStack.flags&0x80000000)&&base==process.altStack.address+process.altStack.size)process.altStack={};
        process.mask|=action.mask;if(!(action.flags&0x40000000))process.mask|=NativeProcessState::Bit(signal);process.mask=NativeProcessState::Blockable(process.mask);if(action.flags&0x80000000)process.Actions()[signal-1]={};
        SignalBounds(session);
        context.Rip=session.signalThunk;context.Rax=action.handler;context.Rdi=signal;context.R8=reinterpret_cast<std::uintptr_t>(frame.bytes.data());context.R9=address;context.R10=session.state.guestBase;context.R11=session.state.guestLimit;context.EFlags&=~(0x400u|0x100u);
        if(signal==28)diagnostics::Emit("signal","deliver pid="+std::to_string(process.ProcessId())+" signal=28");
        return true;
    }return true;
}
bool ReturnSignal(Session& session,CONTEXT& context){
    if(!session.signalDepth)return SignalFailure(session);
    const auto saved=session.signalFrames[session.signalDepth-1];NativeSignalContext uc;
    if(!session.memory.CopyIn(&uc,saved.address+NativeSigContextOffset,sizeof uc))return SignalFailure(session);
    auto next=saved.context;NativeLoadSignalContext(next,uc);
    bool executable=false;for(const auto& r:session.executable)if(next.Rip>=r.first&&next.Rip<r.second)executable=true;if(session.memory.ModuleCode(next.Rip))executable=true;
    bool knownStack=next.Rsp>=session.normalLimit&&next.Rsp<=session.normalBase;
    if(!(uc.stack.flags&2)&&next.Rsp>=uc.stack.address&&next.Rsp-uc.stack.address<=uc.stack.size)knownStack=true;
    for(std::size_t i=0;i+1<session.signalDepth;++i)if(next.Rsp>=session.signalFrames[i].runLimit&&next.Rsp<=session.signalFrames[i].runBase)knownStack=true;
    if(!knownStack||!executable||next.Rsp<1024||!session.memory.SignalStack(next.Rsp-512,512))return SignalFailure(session);
    if(uc.fpregs){if(!session.memory.CopyIn(&next.FltSave,uc.fpregs,512)||(next.FltSave.MxCsr&~0xffbfU))return SignalFailure(session);}else{next.FltSave={};next.FltSave.ControlWord=0x37f;next.FltSave.MxCsr=0x1f80;}next.MxCsr=next.FltSave.MxCsr;
    auto alt=uc.stack;alt.flags&=~1u;if(alt.flags&~0x80000002u)return SignalFailure(session);if(alt.flags&2)alt={};else if(alt.size<NativeMinSignalStack||!session.memory.SignalStack(alt.address,alt.size))return SignalFailure(session);
    --session.signalDepth;session.process->altStack=alt;session.process->mask=NativeProcessState::Blockable(uc.mask[0]);context=next;SignalBounds(session);
    const auto depth=session.signalDepth;if(!DeliverSignal(session,context))return false;if(session.signalDepth>depth)return true;
    const auto data=session.tlsData+128;const auto imageBase=reinterpret_cast<std::uintptr_t>(session.workerTrampolines.Base());const std::uint64_t values[]={session.state.guestBase,session.state.guestLimit,context.Rip,context.Rax};if(!session.workerTrampolines.Write(static_cast<std::size_t>(data-imageBase),values,sizeof values))return SignalFailure(session);context.Rip=session.signalReturnThunk;return true;
}
// Complete a masked I/O wait under its temporary mask. A caught handler must
// retain that mask while sigreturn restores the mask preceding the wait.
bool DeliverWaitSignal(Session& session,CONTEXT& context,bool interrupted=true)
{
    const bool restore=session.waitMaskActive;
    const auto mask=session.waitMask,depth=session.signalDepth;
    session.waitMaskActive=false;
    if (restore && !interrupted) session.process->mask=mask;
    const bool result=DeliverSignal(session,context);
    if (restore && interrupted) {
        if (session.signalDepth>depth) SetSignalMask(session.signalFrames[depth],mask);
        else session.process->mask=mask;
    }
    return result;
}
unsigned PendingDelivery(const NativeProcessState& process)
{
    const auto ready=process.AllPending()&~process.mask;
    if (ready&NativeProcessState::Bit(9)) return 9;
    for (unsigned signal=1;signal<=64;++signal) if ((ready&NativeProcessState::Bit(signal)) &&
        process.Actions()[signal-1].handler!=1 && (process.Actions()[signal-1].handler || !NativeProcessState::IgnoredDefault(signal))) return signal;
    return 0;
}
struct FsRestore {
    Session& session;
    ~FsRestore() { if (session.fsEnabled) MocoNativeWriteFsBase(session.hostFs); }
};
void LeaveGuest(Session& session, CONTEXT& context)
{
    if (!session.yielded) session.continuation=context;
    if (!session.yielded && !session.result.execRequested && session.process->clearTid) {
        const std::uint32_t zero = 0;
        if (session.memory.CopyOut(session.process->clearTid, &zero, sizeof(zero))) session.clearedTid=session.process->clearTid;
        session.process->clearTid = 0;
    }
    context.Rdx = reinterpret_cast<std::uintptr_t>(&session.state);
    context.Rsp = session.state.savedStack;
    context.Rip = reinterpret_cast<std::uintptr_t>(&MocoNativeLeave);
    context.Rax = session.result.exitCode;
    context.EFlags &= ~0x400u;
}
void PauseGuest(Session& session, CONTEXT& context, unsigned request, bool advance)
{
    session.request=request;
    if (context.Rsp<session.state.guestLimit+1024 || context.Rsp>session.state.guestBase) session.result.status=-14;
    else {
        session.continuation=context;
        auto& next=session.continuation; next.ContextFlags=CONTEXT_ALL;
        if (advance) { next.Rax=0; next.Rcx=next.Rip+2; next.R11=next.EFlags; next.Rip+=2; }
        session.state.resumeLow=next.Rsp; session.state.resumeSize=0;
        session.yielded=true;
        if (request==24) ++session.result.yieldCount;
    }
    LeaveGuest(session,context);
}
bool RecoverLostFs(Session& session, const EXCEPTION_RECORD& exception, CONTEXT& context, std::uint64_t observedFs)
{
    if (!session.fsEnabled || !session.guestFs || observedFs || !session.tlsThunk ||
        exception.ExceptionCode!=EXCEPTION_ACCESS_VIOLATION || exception.NumberParameters<2 || exception.ExceptionInformation[0]==8) return false;
    bool code=false;
    for (const auto& range : session.executable) if (context.Rip>=range.first && context.Rip<range.second) code=true;
    if (!code && !session.memory.ModuleCode(context.Rip)) return false;
    bool fs=false, opcode=false;
    for (std::size_t i=0;i<15;++i) {
        unsigned char byte;
        if (!session.memory.CopyIn(&byte,context.Rip+i,1)) return false;
        if (byte==0x64) { fs=true; continue; }
        if (byte==0x26 || byte==0x2e || byte==0x36 || byte==0x3e || byte==0x65) { fs=false; continue; }
        if (byte==0x66 || byte==0x67 || byte==0xf0 || byte==0xf2 || byte==0xf3 || (byte>=0x40 && byte<=0x4f)) continue;
        opcode=true; break;
    }
    if (!fs || !opcode) return false;
    // Effective FS offsets can be negative; x64 address addition wraps modulo 2^64.
    const auto target=session.guestFs+exception.ExceptionInformation[1];
    unsigned char probe;
    if (target<UserMmu::UserBegin || target>=UserMmu::UserEnd || !session.memory.CopyIn(&probe,target,1)) return false;
    // Do not turn a malformed FS access into an unbounded fault/retry loop.
    const std::uint64_t registers[]={context.Rip,context.Rsp,context.Rax,context.Rbx,context.Rcx,context.Rdx,
        context.Rsi,context.Rdi,context.Rbp,context.R8,context.R9,context.R10,context.R11,context.R12,context.R13,
        context.R14,context.R15,context.EFlags};
    std::uint64_t hash=1469598103934665603ULL;
    for (auto value : registers) hash=(hash^value)*1099511628211ULL;
    const auto tick=Monotonic100ns();
    session.fsRepairRepeats=hash==session.fsRepairHash && tick-session.fsRepairTick<10000 ? session.fsRepairRepeats+1 : 1;
    session.fsRepairHash=hash; session.fsRepairTick=tick;
    if (session.fsRepairRepeats>8) return false;
    const std::uint64_t resume[]={session.guestFs,context.Rip};
    if (!session.workerTrampolines.Write(32768,resume,sizeof(resume))) return false;
    context.Rip=session.tlsThunk;
    ++session.result.tlsRecoveries;
    return true;
}
std::vector<NativePreemptionClock::Range> PreemptionRanges(Session& session){
    // Handler thunks/unwind bridges must stay executable while guest code is NX.
    std::vector<NativePreemptionClock::Range> pages,ranges;const auto base=reinterpret_cast<std::uintptr_t>(session.region.Base());
    for(const auto& s:session.executable)for(auto p=(s.first&~std::uint64_t(4095));p<s.second;p+=4096){
        const auto index=static_cast<std::size_t>((p-base)/4096);
        if(p>=base&&index<session.region.ProcAccess().size()&&session.region.ProcAccess()[index]==NativeRegion::Access::ExecuteRead)pages.push_back({static_cast<std::uintptr_t>(p),4096});
    }
    session.memory.GuestExecutePages(pages);std::sort(pages.begin(),pages.end());
    for(const auto& p:pages){if(!ranges.empty()&&p.first/65536==ranges.back().first/65536&&p.first<=ranges.back().first+ranges.back().second)ranges.back().second=(std::max)(ranges.back().second,p.first+p.second-ranges.back().first);else ranges.push_back(p);}
    return ranges;
}
// A turn owns revocation until all its execution bindings have left. Services
// on the serial path disarm before any map/protection changes and re-arm with
// fresh ranges and the same deadline before returning to Linux.
struct NativePreemptionTurn {
    Session& session;NativePreemptionClock& clock;
    NativePreemptionTurn(Session& s,NativePreemptionClock& c):session(s),clock(c){const auto ranges=PreemptionRanges(s);session.preemptionDeadline=NativePreemptionClock::Time::now()+std::chrono::milliseconds(NativePreemptionClock::QuantumMs);clock.Arm(ranges,session.preemptionDeadline);session.preemption=&clock;}
    ~NativePreemptionTurn(){const auto e=clock.Stop();session.preemption=nullptr;if(e){session.result.status=-5;session.result.hostError=e;}}
};
struct NativePreemptionService {
    Session& session;CONTEXT& context;bool serial;
    NativePreemptionService(Session& s,CONTEXT& c):session(s),context(c),serial(s.preemption&&!s.parallelTurn){if(serial&&s.preemption->Stop())throw std::runtime_error("Linux preemption service stop");}
    ~NativePreemptionService(){if(serial&&!session.yielded&&context.Rip!=reinterpret_cast<std::uintptr_t>(&MocoNativeLeave)&&!std::uncaught_exceptions())try{session.preemption->Arm(PreemptionRanges(session),session.preemptionDeadline);}catch(...){session.result.status=-5;LeaveGuest(session,context);}}
};
bool PoolSignalsAllowed(const NativeProcessState& process){for(const auto& action:process.Actions())if(action.handler>1)return false;return true;}
EXCEPTION_DISPOSITION GuestHandlerImpl(EXCEPTION_RECORD* exception, void*, CONTEXT* context,
    DISPATCHER_CONTEXT* dispatcher)
{
    NativeDispatchRouter* router=nullptr;std::memcpy(&router,dispatcher->HandlerData,sizeof router);
    auto session=router?static_cast<Session*>(router->Current()):nullptr;
    if(!session)return ExceptionContinueSearch;
    const auto observedFs=session && session->fsEnabled ? MocoNativeReadFsBase() : 0;
    if (session && session->fsEnabled) MocoNativeWriteFsBase(session->hostFs);
    if (!session || !session->state.savedStack || (exception->ExceptionFlags & EXCEPTION_UNWINDING))
        return ExceptionContinueSearch;
    if(session->preemption&&session->preemption->Owns(*exception,*context)){
        ++session->result.preemptionCount;PauseGuest(*session,*context,0x106,false);return ExceptionContinueExecution;
    }
    NativePreemptionService preemptionService(*session,*context);
    NativeWorkerService service(*session,session->vmBarrier,!session->parallelTurn);
    while(session->signalDepth){const auto& f=session->signalFrames[session->signalDepth-1];if(context->Rsp>=f.runLimit&&context->Rsp<=f.runBase&&context->Rsp<=f.address+NativeSignalFrameBytes)break;--session->signalDepth;}
    SignalBounds(*session);
    EXCEPTION_RECORD softwareFault{};
    if(!session->fsEnabled && exception->ExceptionCode==EXCEPTION_ILLEGAL_INSTRUCTION) {
        SoftwareFsInstruction instruction;const auto found=session->fsSites.find(context->Rip);
        const bool profiled=found!=session->fsSites.end() || session->memory.ModuleFs(context->Rip,instruction);
        if(profiled) {
            if(found!=session->fsSites.end()) instruction=found->second;
            // Software read/modify/write must remain exclusive against native accesses.
            if(session->parallelTurn&&instruction.memoryDestination&&instruction.operation!=SoftwareFsInstruction::Move&&instruction.operation!=SoftwareFsInstruction::Compare&&instruction.operation!=SoftwareFsInstruction::Test){PauseGuest(*session,*context,0x105,false);return ExceptionContinueExecution;}
            std::uint64_t address=0;
            if(ExecuteSoftwareFs(instruction,*context,session->guestFs,session->memory,address)) {
                ++session->result.softwareTlsInstructions;if(session->grouped&&!session->parallelTurn&&!session->signalDepth&&PoolSignalsAllowed(*session->process))PauseGuest(*session,*context,0x104,false);return ExceptionContinueExecution;
            }
            softwareFault=*exception;softwareFault.ExceptionCode=EXCEPTION_ACCESS_VIOLATION;
            softwareFault.NumberParameters=2;softwareFault.ExceptionInformation[0]=instruction.memoryDestination && instruction.operation!=SoftwareFsInstruction::Compare && instruction.operation!=SoftwareFsInstruction::Test?1:0;
            softwareFault.ExceptionInformation[1]=address;exception=&softwareFault;
        }
    }
    if (exception->ExceptionCode == EXCEPTION_ILLEGAL_INSTRUCTION &&
        (std::binary_search(session->sites.begin(), session->sites.end(), context->Rip) || session->memory.ModuleSite(context->Rip))) {
        if(session->parallelTurn && context->Rax==202 && (context->Rsi&~0x80ULL)==0){std::uint32_t value=0;
            if(!(context->Rdi&3)&&session->memory.CopyIn(&value,context->Rdi,4)&&value!=static_cast<std::uint32_t>(context->Rdx)){
                context->Rax=static_cast<std::uint64_t>(-11LL);context->Rcx=context->Rip+2;context->R11=context->EFlags;context->Rip+=2;++session->result.syscallCount;++session->dispatchCalls;if(session->fsEnabled)MocoNativeWriteFsBase(session->guestFs);return ExceptionContinueExecution;
            }
        }
        if(session->parallelTurn && context->Rax==202 && (context->Rsi&~0x80ULL)==1 && session->parallelWake){
            X64SyscallFrame f{context->Rax,context->Rdi,context->Rsi,context->Rdx,context->R10,context->R8,context->R9};
            context->Rax=session->parallelWake(f);context->Rcx=context->Rip+2;context->R11=context->EFlags;context->Rip+=2;
            ++session->result.syscallCount;++session->dispatchCalls;if(session->fsEnabled)MocoNativeWriteFsBase(session->guestFs);return ExceptionContinueExecution;
        }
        if(session->parallelTurn && context->Rax!=39 && context->Rax!=186 && context->Rax!=14 && context->Rax!=158 && context->Rax!=218 && context->Rax!=60){session->signalCall=context->Rax;PauseGuest(*session,*context,0x105,false);return ExceptionContinueExecution;}
        ++session->result.syscallCount;++session->dispatchCalls;
        if(context->Rax==62||context->Rax==200||context->Rax==234||context->Rax==129||context->Rax==297){session->signalCall=context->Rax;PauseGuest(*session,*context,0x102,true);return ExceptionContinueExecution;}
        if (context->Rax==109 || context->Rax==111 || context->Rax==112 || context->Rax==121 || context->Rax==124) {
            session->signalCall=context->Rax;
            PauseGuest(*session,*context,0x103,true); return ExceptionContinueExecution;
        }
        if (context->Rax == 202 || context->Rax == 24 || context->Rax == 56 || context->Rax == 57 || context->Rax == 58 || context->Rax == 61 || context->Rax==98 || context->Rax==100 || context->Rax==128 || context->Rax==435) {
            session->request = static_cast<unsigned>(context->Rax);
            session->waitPid = static_cast<std::int32_t>(context->Rdi);
            session->waitStatus = context->Rsi; session->waitOptions = context->Rdx; session->waitUsage = context->R10;
            PauseGuest(*session,*context,session->request,true); return ExceptionContinueExecution;
        }
        if (context->Rax == 130 || context->Rax == 34) { // rt_sigsuspend / pause
            std::uint64_t mask=session->process->mask;
            std::int64_t error=0;
            if (context->Rax==130) {
                if (context->Rsi!=8) error=-22;
                else if (!session->memory.CopyIn(&mask,context->Rdi,sizeof(mask))) error=-14;
            }
            if (!error) {
                session->suspendMask=session->process->mask;
                session->process->mask=NativeProcessState::Blockable(mask);
                PauseGuest(*session,*context,130,true); return ExceptionContinueExecution;
            }
            context->Rax=static_cast<std::uint64_t>(error);
            context->Rcx=context->Rip+2; context->R11=context->EFlags; context->Rip+=2;
            if (!DeliverSignal(*session,*context)) LeaveGuest(*session,*context);
            else if (session->fsEnabled) MocoNativeWriteFsBase(session->guestFs);
            return ExceptionContinueExecution;
        }
        if (context->Rax == 60 || context->Rax == 231) {
            session->exitGroup=context->Rax==231;
            session->result.status = 0;
            session->result.exitCode = static_cast<std::uint32_t>(context->Rdi & 255);
        } else {
            if(context->Rax==15){if(ReturnSignal(*session,*context)){if(session->fsEnabled)MocoNativeWriteFsBase(session->guestFs);}else LeaveGuest(*session,*context);return ExceptionContinueExecution;}
            session->process->userStackPointer=context->Rsp;
            X64SyscallFrame frame;
            frame.rax = context->Rax; frame.rdi = context->Rdi; frame.rsi = context->Rsi;
            frame.rdx = context->Rdx; frame.r10 = context->R10; frame.r8 = context->R8; frame.r9 = context->R9;
            if(frame.rax==131){
                auto& process=*session->process;auto old=process.altStack;if(process.OnAltStack(context->Rsp))old.flags|=1;NativeSignalStack next;
                std::int64_t error=0;if(frame.rdi&&!session->memory.CopyIn(&next,frame.rdi,sizeof next))error=-14;
                if(!error&&frame.rdi){if(process.OnAltStack(context->Rsp))error=-1;else if(next.flags&~0x80000002u)error=-22;else if(next.flags&2)next={};else if(next.size<NativeMinSignalStack)error=-12;else if(!session->memory.SignalStack(next.address,next.size))error=-14;}
                if(!error&&frame.rsi&&!session->memory.CopyOut(frame.rsi,&old,sizeof old))error=-14;
                if(!error&&frame.rdi)process.altStack=next;
                context->Rax=static_cast<std::uint64_t>(error);context->Rcx=context->Rip+2;context->R11=context->EFlags;context->Rip+=2;SignalBounds(*session);
                if(!DeliverSignal(*session,*context))LeaveGuest(*session,*context);else if(session->fsEnabled)MocoNativeWriteFsBase(session->guestFs);return ExceptionContinueExecution;
            }
            const auto actionSignal=frame.rax==13&&frame.rsi?static_cast<unsigned>(frame.rdi):0;
            const bool memoryCall=frame.rax==9||frame.rax==10||frame.rax==11||frame.rax==MapProfiledModuleCall;
            const bool maskedWait=frame.rax==271 || frame.rax==281 || frame.rax==441;
            const auto maskAddress=frame.rax==271 ? frame.r10 : frame.r8;
            const auto maskBytes=frame.rax==271 ? frame.r8 : frame.r9;
            std::int64_t maskError=0;
            if (maskedWait && maskAddress) {
                if (!session->waitMaskActive) {
                    std::uint64_t mask=0;
                    if (maskBytes!=8) maskError=-22;
                    else if (!session->memory.CopyIn(&mask,maskAddress,sizeof(mask))) maskError=-14;
                    else {
                        session->waitMask=session->process->mask;
                        session->waitMaskActive=true;
                        session->process->mask=NativeProcessState::Blockable(mask);
                    }
                }
                // Signal state belongs to the native process, not the LKL
                // host task. Keep the guest arguments intact for a retry.
                if (frame.rax==271) frame.r10=0; else frame.r8=0;
            }
            if (maskError) frame.rax=static_cast<std::uint64_t>(maskError);
            else if (frame.rax==11 && frame.rdi<=context->Rsp && frame.rsi>context->Rsp-frame.rdi) frame.rax=static_cast<std::uint64_t>(-95LL);
            else if (frame.rax == 158) { // arch_prctl: native Linux FS TLS; Windows GS is never changed
                std::int64_t status;
                if (static_cast<uint32_t>(frame.rdi) == 0x1002) {
                    if (frame.rsi >= UserMmu::UserEnd) status = -1;
                    else { session->guestFs = frame.rsi; status = 0; }
                } else if (static_cast<uint32_t>(frame.rdi) == 0x1003)
                    status = session->memory.CopyOut(frame.rsi, &session->guestFs, sizeof(session->guestFs)) ? 0 : -14;
                else status = static_cast<uint32_t>(frame.rdi) == 0x1001 || static_cast<uint32_t>(frame.rdi) == 0x1004 ? -95 : -22;
                frame.rax = static_cast<uint64_t>(status);
            } else {
                std::int64_t status;
                if (session->process->Invoke(frame, session->memory, status)) frame.rax = static_cast<uint64_t>(status);
                else session->syscalls.Dispatch(frame);
            }
            if(actionSignal&&frame.rax==0&&actionSignal<=64&&(session->process->Actions()[actionSignal-1].handler==1||(!session->process->Actions()[actionSignal-1].handler&&NativeProcessState::IgnoredDefault(actionSignal)))&&session->discardSignal)session->discardSignal(actionSignal);
            if(memoryCall&&session->meter)session->meter();
            if (session->backend && session->backend->IoPending()) {
                if (frame.rax==static_cast<std::uint64_t>(-11LL)) {
                    PauseGuest(*session,*context,0x100,false); return ExceptionContinueExecution;
                }
                // A console readv fallback may already have completed earlier
                // vectors. Return its short count rather than replaying them.
                session->backend->ResumeIo();
            }
            if (session->backend && session->backend->ExecPending()) {
                PauseGuest(*session,*context,0x101,true); return ExceptionContinueExecution;
            } else {
                const bool boundary=static_cast<std::int64_t>(frame.rax)>=0 &&
                    ((context->Rax==9 && !(context->R10&0x20)) || context->Rax==MapProfiledModuleCall || context->Rax==26 || (context->Rax==11 && session->memory.HasFileMappings()));
                context->Rax = frame.rax;
                context->Rcx = context->Rip + 2;
                context->R11 = context->EFlags;
                context->Rip += 2;
                if(boundary || (session->grouped && !session->parallelTurn && !session->signalDepth && PoolSignalsAllowed(*session->process)) || (session->peers && session->dispatchCalls>=NativeSyscallQuantum) || (session->backend && session->backend->LifecycleReady())) { PauseGuest(*session,*context,0x104,false); return ExceptionContinueExecution; }
                if (!DeliverWaitSignal(*session, *context,frame.rax==static_cast<std::uint64_t>(-4LL))) { LeaveGuest(*session, *context); return ExceptionContinueExecution; }
                if(session->process->job->stopped){PauseGuest(*session,*context,0x104,false);return ExceptionContinueExecution;}
                if (session->fsEnabled) MocoNativeWriteFsBase(session->guestFs);
                return ExceptionContinueExecution;
            }
        }
    } else {
        if (RecoverLostFs(*session,*exception,*context,observedFs)) return ExceptionContinueExecution;
        session->result.faultCode = exception->ExceptionCode;
        {char message[256];std::snprintf(message,sizeof message,"M18 native fault code=%08lx rip=%llx address=%llx flags=%lx",exception->ExceptionCode,static_cast<unsigned long long>(context->Rip),static_cast<unsigned long long>(exception->NumberParameters>=2?exception->ExceptionInformation[1]:0),exception->ExceptionFlags);
            diagnostics::Emit("native",message);
#ifdef MOCO_LKL_CONSOLE_PROBE
            std::fprintf(stderr,"%s\n",message);std::fflush(stderr);
            std::fprintf(stderr,"FAULT_REG rcx=%llx rdx=%llx r8=%llx rax=%llx r9=%llx rbp=%llx\n",context->Rcx,context->Rdx,context->R8,context->Rax,context->R9,context->Rbp);
            for(auto frame=context->Rbp;frame;){MEMORY_BASIC_INFORMATION info{};if(!VirtualQuery(reinterpret_cast<void*>(frame),&info,sizeof info) || info.State!=MEM_COMMIT || (info.Protect&(PAGE_GUARD|PAGE_NOACCESS)) || frame+16>reinterpret_cast<ULONG_PTR>(info.BaseAddress)+info.RegionSize)break;auto values=reinterpret_cast<const ULONG_PTR*>(frame);std::fprintf(stderr,"FAULT_FRAME %llx\n",static_cast<unsigned long long>(values[1]));if(values[0]<=frame || values[0]-frame>1048576)break;frame=values[0];}std::fflush(stderr);

#endif
        }
        session->result.faultInstruction = context->Rip;
        session->result.faultExpectedFs=session->guestFs; session->result.faultObservedFs=observedFs;
        if (exception->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && exception->NumberParameters >= 2)
            session->result.faultAddress = exception->ExceptionInformation[1];
        const unsigned signal = exception->ExceptionCode == EXCEPTION_ACCESS_VIOLATION ?
            (session->memory.FileBusAddress(session->result.faultAddress) ? 7u : 11u) :
            (exception->ExceptionCode == EXCEPTION_ILLEGAL_INSTRUCTION ? 4u : exception->ExceptionCode==EXCEPTION_INT_DIVIDE_BY_ZERO||exception->ExceptionCode==EXCEPTION_INT_OVERFLOW?8u:exception->ExceptionCode==EXCEPTION_BREAKPOINT||exception->ExceptionCode==EXCEPTION_SINGLE_STEP?5u:0u);
        if (signal && session->process->Actions()[signal-1].handler > 1 && !(session->process->mask & NativeProcessState::Bit(signal))) {
            NativeSignalInfo info;info.code=signal==11?(session->memory.MappedAddress(session->result.faultAddress)?2:1):signal==7?2:1;info.address=signal==4||signal==5||signal==8?reinterpret_cast<std::uintptr_t>(exception->ExceptionAddress):session->result.faultAddress;if(exception->ExceptionCode==EXCEPTION_SINGLE_STEP)info.code=2;session->process->QueueInfo(signal,info);
            if (DeliverSignal(*session, *context)) {
                if (session->fsEnabled) MocoNativeWriteFsBase(session->guestFs);
                return ExceptionContinueExecution;
            }
        } else if (signal && (session->grouped || signal==7)) {
            session->result.status=0; session->result.terminationSignal=signal; session->result.exitCode=128+signal;
        } else session->result.status = -8;
    }
    LeaveGuest(*session, *context);
    return ExceptionContinueExecution;
}
EXCEPTION_DISPOSITION GuestHandler(EXCEPTION_RECORD* exception,void* frame,CONTEXT* context,DISPATCHER_CONTEXT* dispatcher){try{return GuestHandlerImpl(exception,frame,context,dispatcher);}catch(...){NativeDispatchRouter* router=nullptr;std::memcpy(&router,dispatcher->HandlerData,sizeof router);auto session=router?static_cast<Session*>(router->Current()):nullptr;if(!session)return ExceptionContinueSearch;session->result.status=-12;LeaveGuest(*session,*context);return ExceptionContinueExecution;}}
struct Registration {
    std::vector<RUNTIME_FUNCTION> functions;
    bool registered = false;
    ~Registration() { if (registered) RtlDeleteFunctionTable(functions.data()); }
};
NativeElfResult PrepareNativeImage(Session&, Registration&, std::uint64_t&, const void*, std::size_t,
    const std::uint64_t*, std::size_t, const NativeElfArguments*);
struct NativeProgram {
    std::uint64_t entry=0, initialWords=0, wordCount=0, argv0=0, signalThunk=0;
    std::uint64_t tlsThunk=0, tlsData=0;
    std::vector<std::uint64_t> sites;
    std::map<std::uint64_t,SoftwareFsInstruction> fsSites;
    std::vector<std::pair<std::uint64_t,std::uint64_t>> executable;
    std::vector<RUNTIME_FUNCTION> functions;
    NativeElfArguments arguments;
    NativeProcSources sources;
    std::uint64_t argAddress=0,argBytes=0;
    std::string Comm()const {auto name=arguments.execPath.empty()?(arguments.argv.empty()?"native":arguments.argv[0]):arguments.execPath;return name.substr(name.find_last_of('/')==std::string::npos?0:name.find_last_of('/')+1,15);}
};
std::shared_ptr<NativeProgram> CaptureProgram(Session& session, Registration& registration, std::uint64_t entry)
{
    auto program=std::make_shared<NativeProgram>();
    program->arguments=session.arguments;program->argAddress=session.argAddress;program->argBytes=session.argBytes;
    if(session.backend){ProcElfSources(session.backend->PinProcFile(program->arguments.execPath),0,program->arguments.auxPhdr,program->sources);if(program->arguments.auxBase)ProcElfSources(session.backend->PinProcFile(MuslInterpreter),program->arguments.auxBase,0,program->sources);}
    program->entry=entry; program->initialWords=session.state.initialWords; program->wordCount=session.state.wordCount;
    program->argv0=session.state.argv0; program->signalThunk=session.signalThunk;
    program->tlsThunk=session.tlsThunk; program->tlsData=session.tlsData;
    program->sites=session.sites;program->fsSites=session.fsSites; program->executable=session.executable; program->functions=registration.functions;
    return program;
}
struct FutexKey {
    std::shared_ptr<NativeSharedMapping> shared;
    std::uint64_t address=0;
    std::uint32_t owner=0;
    bool Matches(const FutexKey& other) const { return shared==other.shared && address==other.address && owner==other.owner; }
};
struct FutexWait {
    bool blocked=false,timed=false;
    FutexKey key;
    std::uint32_t bits=UINT32_MAX;
    std::uint64_t sequence=0,deadline=UINT64_MAX;
    std::int32_t clock=-1;
    std::int64_t seconds=0,nanoseconds=0;
};
// One authoritative snapshot per process VM; all its cooperative threads share it.
struct NativeVm {
    std::uint32_t id=0;
    std::uint64_t deadCpu=0,deadSwitches=0,peakKiB=0;
    NativeUsage children;
    NativeRegion::Image image;
    NativeMappings::Image mappings;
    std::uint64_t stackLow=0;
    std::vector<unsigned char> stack;
    std::shared_ptr<const NativeProcMaps> procMaps;
};
struct NativeTask {
    std::shared_ptr<NativeProgram> program;
    bool start=false;
    std::uint64_t cpu=0,startTick=0,switches=0,dispatches=0,serviceCalls=0;
    NativeUsage finalUsage;
    unsigned accountingRequest=0;
    struct SignalWait {bool active=false;std::uint64_t mask=0,info=0,deadline=UINT64_MAX;} signalWait;
    std::unique_ptr<UserSyscallBackend> owned;
    UserSyscallBackend* backend = nullptr;
    std::uint32_t pid = 0, parent = 0, waitCode = 0;
    bool zombie = false, waiting = false, noHang = false, ioBlocked = false, suspended = false,serialTurn=false;
    std::uint32_t vforkChild=0;std::shared_ptr<NativeProgram> vforkProgram;
    std::uint64_t suspendMask=0,waitMask=0;
    bool waitMaskActive=false;
    std::int32_t waitPid = -1;
    std::uint32_t waitGroup=0,waitFlags=0;
    NativeProcessState identity;
    FutexWait futex;
    std::uint64_t waitStatus = 0,waitUsage=0;
    CONTEXT context{};
    std::shared_ptr<NativeVm> vm=std::make_shared<NativeVm>();
    std::uint64_t stackBase=0,stackLimit=0;
    std::uint64_t fs = 0;
    std::array<Session::SignalFrame,NativeSignalDepth> signals{};
    std::size_t depth = 0;
};
struct CloneRequest {
    std::uint64_t flags=0,parentTid=0,childTid=0,tls=0,stack=0,stackBase=0,stackLimit=0;
};
class SuspendedMemory final : public UserAddressSpace {
    // The scheduler keeps this VM active; all thread stacks are guest memory.
    Session& session_;
public:
    SuspendedMemory(NativeTask&,Session& session):session_(session) {}
    bool CopyIn(void* out,std::uint64_t address,std::size_t size) const override { return session_.memory.CopyIn(out,address,size); }
    bool CopyOut(std::uint64_t address,const void* in,std::size_t size) override { return session_.memory.CopyOut(address,in,size); }
    std::int64_t MapAnonymous(std::uint64_t,std::uint64_t,unsigned,bool) override { return -95; }
    std::int64_t Protect(std::uint64_t,std::uint64_t,unsigned) override { return -95; }
    std::int64_t Unmap(std::uint64_t,std::uint64_t) override { return -95; }
};
std::int64_t FutexAddress(NativeTask& task,Session& session,std::uint64_t address,bool privateKey,FutexKey& key,std::uint32_t* value)
{
    if (address&3) return -22;
    if (address>=UserMmu::UserEnd || 4>UserMmu::UserEnd-address) return -14;
    if (value) { SuspendedMemory memory(task,session); if (!memory.CopyIn(value,address,4)) return -14; }
    key={}; key.address=address; key.owner=task.vm->id;
    if (!privateKey) for(const auto& mapping:task.vm->mappings.mappings) {
        if(address<mapping.region.address || address-mapping.region.address>mapping.region.bytes.size() ||
            4>mapping.region.bytes.size()-(address-mapping.region.address)) continue;
        const auto offset=static_cast<std::size_t>(address-mapping.region.address);
        if(mapping.shared && mapping.present[offset/4096]) { key.shared=mapping.shared; key.address=mapping.fileOffset+offset; key.owner=0; }
        break;
    }
    return 0;
}
std::int64_t FutexExpired(const NativeTask& task,bool& expired)
{
    const auto& wait=task.futex; expired=false;
    if(!wait.timed) return 0;
    if(wait.clock<0) { expired=Monotonic100ns()>=wait.deadline; return 0; }
    std::int64_t seconds=0,nanoseconds=0;
    const auto error=task.backend ? task.backend->ReadClock(wait.clock,seconds,nanoseconds) : -95;
    if(!error) expired=seconds>wait.seconds || (seconds==wait.seconds && nanoseconds>=wait.nanoseconds);
    return error;
}
std::int64_t DecodeClone(unsigned number,const NativeTask& task,Session& session,CloneRequest& request)
{
    if (number==57 || number==58) return 0;
    const auto& context=task.context;
    std::uint64_t signal,stack,stackSize=0;
    if (number==56) {
        request.flags=context.Rdi&~255ULL; signal=context.Rdi&255;
        stack=context.Rsi; request.parentTid=context.Rdx; request.childTid=context.R10; request.tls=context.R8;
    } else {
        if (context.Rsi>4096) return -7;
        if (context.Rsi<64) return -22;
        std::array<unsigned char,4096> input{};
        SuspendedMemory memory(const_cast<NativeTask&>(task),session);
        if (!memory.CopyIn(input.data(),context.Rdi,static_cast<std::size_t>(context.Rsi))) return -14;
        std::array<std::uint64_t,11> args{};
        std::memcpy(args.data(),input.data(),(std::min)(static_cast<std::size_t>(context.Rsi),sizeof(args)));
        for (std::size_t i=sizeof(args);i<context.Rsi;++i) if (input[i]) return -7;
        request.flags=args[0]; request.parentTid=args[3]; request.childTid=args[2]; request.tls=args[7];
        signal=args[4]; stack=args[5]; stackSize=args[6];
        if ((request.flags&255) || signal>64 || (!stack && stackSize) || (stack && !stackSize)) return -22;
        if ((args[8] && !args[9]) || (!args[8] && args[9]) || args[9]>32) return -22;
        if (args[8] || args[9]) return -95;
    }
    if((request.flags&0x08000000)&&(request.flags&(0x10000|0x40000)))return -22;
    if ((request.flags&0x800) && !(request.flags&0x100)) return -22; // SIGHAND requires VM
    if ((request.flags&0x10000) && ((request.flags&0x900)!=0x900)) return -22; // THREAD requires VM|SIGHAND
    const bool thread=(request.flags&0x10000)!=0;
    constexpr std::uint64_t supported=0x00080000|0x00100000|0x00200000|0x01000000|0x08000000|0x600;
    constexpr std::uint64_t threadFlags=0x100|0x800|0x10000|0x40000|0x400000;
    if (request.flags&~(supported|(thread ? threadFlags : 0))) return -95;
    if (thread) {
        if ((request.flags&0x900)!=0x900 || signal || !stack) return -95;
        request.stack=number==435 ? stack+stackSize : stack;
        if (request.stack<stack || request.stack%8) return -22;
        for (const auto& m:task.vm->mappings.mappings) {
            const auto& region=m.region;
            if (request.stack<=region.address || request.stack>region.address+region.bytes.size()) continue;
            if(m.file || m.module) return -95; // Unload/truncate must not invalidate an active Windows dispatch stack.
            auto page=static_cast<std::size_t>((request.stack-1-region.address)/4096);
            if (!m.present[page] || region.access[page]!=NativeRegion::Access::ReadWrite) return -14;
            auto first=page,last=page;
            while(first && m.present[first-1] && region.access[first-1]==NativeRegion::Access::ReadWrite) --first;
            while(last+1<m.present.size() && m.present[last+1] && region.access[last+1]==NativeRegion::Access::ReadWrite) ++last;
            request.stackLimit=region.address+first*4096; request.stackBase=region.address+(last+1)*4096;
            break;
        }
        if (!request.stackBase || request.stack-request.stackLimit<16384) return -14;
    } else if(stack || signal!=17) return -95;
    if ((request.flags&0x00080000) && request.tls>=UserMmu::UserEnd) return -1;
    return 0;
}
bool FrozenWord(NativeTask& task,Session& session,std::uint64_t top,std::uint64_t address,std::uint32_t value)
{
    const auto low=task.vm->stackLow;
    if (address>=low && address-low<=task.vm->stack.size() && sizeof(value)<=task.vm->stack.size()-(address-low)) {
        std::memcpy(task.vm->stack.data()+static_cast<std::size_t>(address-low),&value,sizeof(value)); return true;
    }
    (void)top;
    auto write=[&](NativeRegion::Image& image,const std::vector<unsigned char>* present) {
        if (address<image.address || address-image.address>image.bytes.size() || sizeof(value)>image.bytes.size()-(address-image.address)) return false;
        const auto offset=static_cast<std::size_t>(address-image.address);
        for (auto page=offset/4096;page<=(offset+sizeof(value)-1)/4096;++page)
            if (image.access[page]!=NativeRegion::Access::ReadWrite || (present && !(*present)[page])) return false;
        std::memcpy(image.bytes.data()+offset,&value,sizeof(value)); return true;
    };
    if (write(task.vm->image,nullptr)) return true;
    for (auto& mapping : task.vm->mappings.mappings) if (write(mapping.region,&mapping.present)) {
        if (mapping.shared) {
            if(mapping.file) std::memcpy(static_cast<unsigned char*>(mapping.file->section->Data())+mapping.fileOffset+static_cast<std::size_t>(address-mapping.region.address),&value,sizeof(value));
            else std::memcpy(mapping.shared->bytes.data()+static_cast<std::size_t>(address-mapping.region.address),&value,sizeof(value));
            // fork's shared TID stores also update the currently active parent
            // mapping before another capture can publish its old CPU bytes.
            session.memory.CopyOut(address,&value,sizeof(value));
        }
        return true;
    }
    return false;
}
bool BindWorkerTrampolines(Session& session) {
    if(!session.workerTrampolines.Size()) {
        std::array<unsigned char,416> code{};const auto imageBase=reinterpret_cast<std::uintptr_t>(session.region.Base());
        if(!session.region.Read(static_cast<std::size_t>(session.tlsThunk-imageBase),code.data(),code.size()) || !session.workerTrampolines.Allocate(65536) || !session.workerTrampolines.Write(4096+96,code.data(),code.size()))return false;
        const auto base=reinterpret_cast<std::uintptr_t>(session.workerTrampolines.Base());
        if(!session.workerTrampolines.RegisterModule({{base+4096+96,base+4096+512}},49152,reinterpret_cast<void*>(&MocoNativeDispatchEntry),&session.dispatchRouter) || !session.workerTrampolines.Protect(4096,4096,NativeRegion::Access::ExecuteRead))return false;
    }
    const auto base=reinterpret_cast<std::uintptr_t>(session.workerTrampolines.Base());
    session.tlsThunk=base+4096+96;session.tlsData=base+32768;session.signalReturnThunk=base+4096+160;return true;
}
// Two persistent Windows workers. Only the coordinator owns the task queue.
class LinuxPairPool {
 struct Slot {HANDLE thread=nullptr;std::function<void()> work;bool ready=false,done=true;};
 Slot slots_[2];std::mutex mutex_;std::condition_variable changed_;bool stop_=false;
 struct Start {LinuxPairPool* pool;unsigned slot;} start_[2];
 static DWORD WINAPI Entry(void* p){const auto start=*static_cast<Start*>(p);auto& pool=*start.pool;auto& slot=pool.slots_[start.slot];for(;;){std::function<void()> work;{std::unique_lock<std::mutex> lock(pool.mutex_);pool.changed_.wait(lock,[&]{return pool.stop_||slot.ready;});if(pool.stop_)return 0;work=std::move(slot.work);slot.ready=false;}work();{std::lock_guard<std::mutex> lock(pool.mutex_);slot.done=true;pool.changed_.notify_all();}}}
public:
 LinuxPairPool(){for(unsigned i=0;i<2;++i){start_[i]={this,i};slots_[i].thread=CreateThread(nullptr,16*1024*1024,Entry,start_+i,STACK_SIZE_PARAM_IS_A_RESERVATION,nullptr);if(!slots_[i].thread){Stop();throw std::bad_alloc();}}}
 void Stop(){ {std::lock_guard<std::mutex> lock(mutex_);stop_=true;changed_.notify_all();}for(auto& slot:slots_)if(slot.thread){WaitForSingleObjectEx(slot.thread,INFINITE,FALSE);CloseHandle(slot.thread);slot.thread=nullptr;}}
 ~LinuxPairPool(){Stop();}
 void Run(std::function<void()> a,std::function<void()> b){std::unique_lock<std::mutex> lock(mutex_);slots_[0].work=std::move(a);slots_[1].work=std::move(b);for(auto& slot:slots_){slot.done=false;slot.ready=true;}changed_.notify_all();changed_.wait(lock,[&]{return slots_[0].done&&slots_[1].done;});}
};
struct ParallelTurn {std::unique_ptr<Session> worker;std::shared_ptr<NativeProgram> program;std::uint32_t pid=0;std::uint64_t cpu=0;};
std::unique_ptr<ParallelTurn> PrepareParallelTurn(Session& root,NativeTask& task){
 auto turn=std::make_unique<ParallelTurn>();turn->pid=task.pid;turn->program=task.program;turn->worker=std::make_unique<Session>(root.devices,task.backend,root.vm);auto& w=*turn->worker;
 w.process=task.backend?task.backend->ProcessState():&w.localProcess;w.continuation=task.context;w.guestFs=task.fs;w.signalFrames=task.signals;w.signalDepth=task.depth;
 w.sites=task.program->sites;w.fsSites=task.program->fsSites;w.executable=task.program->executable;w.signalThunk=task.program->signalThunk;w.tlsThunk=task.program->tlsThunk;w.tlsData=task.program->tlsData;
 w.state.mainBase=root.state.mainBase;w.state.mainLimit=root.state.mainLimit;w.state.guestBase=task.stackBase;w.state.guestLimit=task.stackLimit;w.normalBase=task.stackBase;w.normalLimit=task.stackLimit;
 w.state.resumeLow=task.context.Rsp;w.state.resumeContext=&w.continuation;w.state.resumeFs=w.guestFs;w.state.fsEnabled=w.fsEnabled;w.peers=true;w.grouped=true;w.parallelTurn=true;w.result.status=0;
 if(!w.dispatchStack.Allocate(256*1024+4096)||!w.dispatchStack.Protect(0,4096,NativeRegion::Access::None))throw std::bad_alloc();
 w.state.dispatchTop=reinterpret_cast<std::uintptr_t>(w.dispatchStack.Base())+w.dispatchStack.Size();w.state.dispatchFunction=reinterpret_cast<std::uintptr_t>(&GuestHandler);
 if(!BindWorkerTrampolines(w))throw std::bad_alloc();return turn;
}
void ExecuteParallelTurn(ParallelTurn& turn,std::uint64_t entry) noexcept {
 auto& w=*turn.worker;auto clock=[](){FILETIME c{},e{},k{},u{};GetThreadTimes(GetCurrentThread(),&c,&e,&k,&u);return (std::uint64_t(k.dwHighDateTime)<<32)+k.dwLowDateTime+(std::uint64_t(u.dwHighDateTime)<<32)+u.dwLowDateTime;};
 diagnostics::Emit("executor","pool_start linux_tid="+std::to_string(turn.pid)+"; rip="+std::to_string(w.continuation.Rip)+"; fs="+std::to_string(w.guestFs));w.hostFs=w.fsEnabled?MocoNativeReadFsBase():0;FsRestore restore{w};const auto before=clock();
 try{if(w.fsEnabled&&!NativeFsAvailable())throw std::runtime_error("worker FS unavailable");NativeExecutionBinding execution(w,w.vmBarrier);NativeDispatchRouter::Binding binding(w.dispatchRouter,w);MocoNativeEnter(entry,&w.state);if(w.state.resumeError)w.result.status=-14;const auto tib=reinterpret_cast<NT_TIB*>(NtCurrentTeb());if(reinterpret_cast<std::uintptr_t>(tib->StackBase)!=w.state.hostBase || reinterpret_cast<std::uintptr_t>(tib->StackLimit)!=w.state.hostLimit){w.result.status=-5;w.result.hostError=ERROR_BAD_STACK;}}catch(...){w.result.status=-5;}
 turn.cpu=clock()-before;diagnostics::Emit("executor","pool_worker host_tid="+std::to_string(GetCurrentThreadId())+"; linux_tid="+std::to_string(turn.pid)+"; request="+std::to_string(w.request)+"; deferred="+std::to_string(w.signalCall)+"; native_fs="+std::to_string(w.fsEnabled)+"; software_tls="+std::to_string(w.result.softwareTlsInstructions));
}
void ApplyParallelTurn(Session& root,ParallelTurn& turn){auto& w=*turn.worker;auto total=root.result;root.result=w.result;
 root.result.syscallCount+=total.syscallCount;root.result.yieldCount+=total.yieldCount;root.result.preemptionCount+=total.preemptionCount;root.result.tlsRecoveries+=total.tlsRecoveries;root.result.softwareTlsInstructions+=total.softwareTlsInstructions;root.result.resumeCount=total.resumeCount+1;root.result.execCount=total.execCount;root.result.vmSnapshotBytes=total.vmSnapshotBytes;root.result.vmPeakSnapshotBytes=total.vmPeakSnapshotBytes;
 root.continuation=w.continuation;root.guestFs=w.guestFs;root.signalFrames=w.signalFrames;root.signalDepth=w.signalDepth;root.yielded=w.yielded;root.exitGroup=w.exitGroup;root.request=w.request;root.clearedTid=w.clearedTid;root.dispatchCalls=w.dispatchCalls;
 root.signalCall=w.signalCall;root.suspendMask=w.suspendMask;root.waitMaskActive=w.waitMaskActive;root.waitMask=w.waitMask;root.waitPid=w.waitPid;root.waitStatus=w.waitStatus;root.waitOptions=w.waitOptions;root.waitUsage=w.waitUsage;
}
NativeElfResult RunScheduled(Session& session, std::uint64_t entry, Registration& registration)
{
    diagnostics::Emit("executor","task_limit="+std::to_string(NativeTaskLimit)+"; fork_snapshot_budget="+std::to_string(NativeSnapshotBudget)+"; scheduling=timed-execute-revocation; quantum_ms=8");
    std::array<std::unique_ptr<NativeTask>,NativeTaskLimit> tasks;
    tasks[0]=std::make_unique<NativeTask>();
    tasks[0]->backend=session.backend; tasks[0]->pid=session.process->pid;
    tasks[0]->identity=*session.process;
    tasks[0]->vm->id=session.process->ProcessId();
    tasks[0]->vm->stackLow=session.state.mainBase;
    tasks[0]->stackBase=session.state.mainBase; tasks[0]->stackLimit=session.state.mainLimit;
    const auto rootVm=tasks[0]->vm;
    UserSyscallBackend* const rootBackend=session.backend;
    auto processOf=[](NativeTask& task) -> NativeProcessState& {
        auto state=task.backend ? task.backend->ProcessState() : nullptr;
        return state ? *state : task.identity;
    };
    tasks[0]->program=CaptureProgram(session,registration,entry);
    auto activeProgram=tasks[0]->program;
    if(session.process->comm.empty())session.process->comm=activeProgram->Comm();
    std::size_t current=0;
    std::unique_ptr<LinuxPairPool> pool;
    NativePreemptionClock preemptionClock;
    std::array<std::unique_ptr<ParallelTurn>,NativeTaskLimit> completed;
    std::uint32_t nextPid=session.process->pid+1;
    auto vmBytes=[](const NativeVm& vm) {
        std::uint64_t bytes=vm.image.bytes.size()+vm.stack.size();
        for(const auto& m:vm.mappings.mappings)bytes+=m.region.bytes.size();return bytes;
    };
    auto snapshotBytes=[&] {
        std::uint64_t bytes=0;std::array<const NativeVm*,NativeTaskLimit> seen{};std::size_t count=0;
        for(const auto& peer:tasks)if(peer && std::find(seen.begin(),seen.begin()+count,peer->vm.get())==seen.begin()+count) {seen[count++]=peer->vm.get();bytes+=vmBytes(*peer->vm);}
        return bytes;
    };
    auto save = [&](NativeTask& task) {
        NativeVmBarrier::Lease mutation(session.vmBarrier,true);
        task.context=session.continuation;
        task.waitMaskActive=session.waitMaskActive; task.waitMask=session.waitMask;
        task.fs=session.guestFs; task.signals=session.signalFrames; task.depth=session.signalDepth;
        if (task.context.Rsp>=session.state.mainLimit && task.context.Rsp<=session.state.mainBase)
            task.vm->stackLow=(std::min)(task.vm->stackLow,task.context.Rsp);
        // A peer may already have advanced the VM's main stack in a completed
        // pool turn which has not yet been replayed. Capture that live extent
        // before another VM can reuse the physical stack reservation.
        for(std::size_t i=0;i<completed.size();++i)if(completed[i]&&tasks[i]&&tasks[i]->vm==task.vm){const auto sp=completed[i]->worker->continuation.Rsp;if(sp>=session.state.mainLimit&&sp<=session.state.mainBase)task.vm->stackLow=(std::min)(task.vm->stackLow,sp);}
        for(std::size_t i=0;i<session.signalDepth;++i){const auto sp=session.signalFrames[i].context.Rsp;if(sp>=session.state.mainLimit&&sp<=session.state.mainBase)task.vm->stackLow=(std::min)(task.vm->stackLow,sp);}
        task.vm->stack.resize(static_cast<std::size_t>(session.state.mainBase-task.vm->stackLow));
        if (!task.vm->stack.empty()) std::memcpy(task.vm->stack.data(),reinterpret_cast<void*>(task.vm->stackLow),task.vm->stack.size());
        if (!session.region.Capture(task.vm->image)) return std::int64_t(-12);
        const auto error=session.memory.Capture(task.vm->mappings);
        std::uint64_t bytes=task.vm->image.bytes.size()+task.vm->stack.size();
        for(const auto& m:task.vm->mappings.mappings) bytes+=m.region.bytes.size();
        session.result.vmSnapshotBytes+=bytes;
        std::uint64_t snapshots=0;
        std::array<const NativeVm*,NativeTaskLimit> seen{}; std::size_t count=0;
        for(const auto& peer:tasks) if(peer && std::find(seen.begin(),seen.begin()+count,peer->vm.get())==seen.begin()+count) {
            seen[count++]=peer->vm.get();
            snapshots+=peer->vm->image.bytes.size()+peer->vm->stack.size();
            for(const auto& m:peer->vm->mappings.mappings) snapshots+=m.region.bytes.size();
        }
        session.result.vmPeakSnapshotBytes=(std::max)(session.result.vmPeakSnapshotBytes,snapshots);
        return error;
    };
    auto load = [&](NativeTask& task) {
        NativeVmBarrier::Lease mutation(session.vmBarrier,true);
        if (registration.registered && activeProgram!=task.program) {
            RtlDeleteFunctionTable(registration.functions.data()); registration.registered=false;
        }
        if (!session.region.Apply(task.vm->image)) return false;
        if (session.memory.Activate(task.vm->mappings)) return false;
        if (!registration.registered) {
            registration.functions=task.program->functions;
            registration.registered=RtlAddFunctionTable(registration.functions.data(),
                static_cast<DWORD>(registration.functions.size()),task.vm->image.address)!=FALSE;
            if (!registration.registered) return false;
        }
        activeProgram=task.program;
        session.sites=task.program->sites;session.fsSites=task.program->fsSites; session.executable=task.program->executable; session.signalThunk=task.program->signalThunk;session.signalReturnThunk=session.signalThunk+128;
        session.tlsThunk=task.program->tlsThunk; session.tlsData=task.program->tlsData;
        session.state.initialWords=task.program->initialWords; session.state.wordCount=task.program->wordCount;
        session.state.argv0=task.program->argv0;
        session.backend=task.backend; session.syscalls.SetBackend(task.backend);
        session.process=task.backend && task.backend->ProcessState() ? task.backend->ProcessState() : &task.identity;
        if (!task.vm->stack.empty()) std::memcpy(reinterpret_cast<void*>(task.vm->stackLow),task.vm->stack.data(),task.vm->stack.size());
        session.continuation=task.context;
        session.waitMaskActive=task.waitMaskActive; session.waitMask=task.waitMask;
        session.guestFs=task.fs; session.signalFrames=task.signals; session.signalDepth=task.depth;
        session.state.resumeLow=task.context.Rsp;
        session.state.resumeSize=0;
        session.normalBase=task.stackBase;session.normalLimit=task.stackLimit;SignalBounds(session);
        return true;
    };
    auto usageOf=[&](const std::shared_ptr<NativeVm>& vm){NativeUsage usage;usage.cpu=vm->deadCpu;usage.switches=vm->deadSwitches;usage.peakKiB=vm->peakKiB;for(const auto& peer:tasks)if(peer&&peer->vm==vm){usage.cpu+=peer->cpu;usage.switches+=peer->switches;}return usage;};
    auto usageOut=[&](std::uint64_t address,const NativeUsage& usage){const auto data=usage.Abi();return !address||session.memory.CopyOut(address,data.data(),sizeof data);};
    auto statusOut = [&](NativeTask&, std::uint64_t address, std::uint32_t status) {
        if (!address) return true;
        return session.memory.CopyOut(address,&status,sizeof(status));
    };
    auto finishAccounting=[&](NativeTask& active){
        if(active.accountingRequest==98){
                NativeUsage usage;std::int64_t error=0;const auto who=static_cast<std::int32_t>(active.context.Rdi);
                if(who==0)usage=usageOf(active.vm);else if(who==-1)usage=active.vm->children;else if(who==1)usage={active.cpu,active.vm->peakKiB,active.switches};else error=-22;
                if(!error&&!usageOut(active.context.Rsi,usage))error=-14;
                if(!active.context.Rsi&&!error)error=-14;active.context.Rax=static_cast<std::uint64_t>(error);
            } else {
                const auto own=usageOf(active.vm);const auto& children=active.vm->children;const std::array<std::int64_t,4> values{{static_cast<std::int64_t>(own.cpu/100000),0,static_cast<std::int64_t>(children.cpu/100000),0}};
                active.context.Rax=active.context.Rdi&&!session.memory.CopyOut(active.context.Rdi,values.data(),sizeof values)?static_cast<std::uint64_t>(-14LL):session.devices.proc->Ticks();

        }active.accountingRequest=0;
    };
    auto wait = [&](NativeTask& task) {
        bool found=false;
        for (std::size_t i=1;i<tasks.size();++i) if (tasks[i] && tasks[i]->parent==processOf(task).ProcessId() && tasks[i]->pid==tasks[i]->vm->id &&
            (task.waitPid==-1 || task.waitPid==static_cast<std::int32_t>(tasks[i]->pid) ||
             (task.waitPid<=0 && processOf(*tasks[i]).groupId==task.waitGroup))) {
            found=true;
            auto& child=*tasks[i];auto& job=*processOf(child).job;
            if (!child.zombie){
                const bool event=(job.event==0xffff && (task.waitFlags&8)) || ((job.event&0xff)==0x7f && (task.waitFlags&2));
                if(!event)continue;
                if(!usageOut(task.waitUsage,usageOf(child.vm))||!statusOut(task,task.waitStatus,job.event))task.context.Rax=static_cast<std::uint64_t>(-14LL);
                else {task.context.Rax=child.pid;job.event=0;}
                task.waiting=false;return;
            }
            if (!usageOut(task.waitUsage,child.finalUsage)||!statusOut(task,task.waitStatus,tasks[i]->waitCode)) task.context.Rax=static_cast<std::uint64_t>(-14LL);
            else { task.vm->children.Add(child.finalUsage);task.context.Rax=tasks[i]->pid; tasks[i].reset(); }
            task.waiting=false; return;
        }
        if (!found) { task.context.Rax=static_cast<std::uint64_t>(-10LL); task.waiting=false; }
        else if (task.noHang) { task.context.Rax=usageOut(task.waitUsage,{})?0:static_cast<std::uint64_t>(-14LL); task.waiting=false; }
    };
    std::uint64_t futexSequence=0;
    auto wakeFutex=[&](const FutexKey& key,std::int32_t count,std::uint32_t bits) {
        std::int64_t woke=0;
        // The legacy futex syscall wakes one matching waiter even for count<=0.
        const auto limit=(std::max)(std::int32_t(1),count);
        while(woke<limit) {
            NativeTask* selected=nullptr;
            for(auto& task:tasks) if(task && !task->zombie && task->futex.blocked && task->futex.key.Matches(key) && (task->futex.bits&bits) &&
                (!selected || task->futex.sequence<selected->futex.sequence)) selected=task.get();
            if(!selected) break;
            selected->futex={}; selected->context.Rax=0; ++woke;
        }
        return woke;
    };
    auto proc=session.devices.proc;
    auto cpuClock=[] {FILETIME c{},e{},k{},u{};if(!GetThreadTimes(GetCurrentThread(),&c,&e,&k,&u))return std::uint64_t(0);return (std::uint64_t(k.dwHighDateTime)<<32)+k.dwLowDateTime+(std::uint64_t(u.dwHighDateTime)<<32)+u.dwLowDateTime;};
    bool cpuActive=false;
    std::uint64_t cpuMark=0,totalCpu=proc->Snapshot()->cpu,poolCpu1=0;
    auto charge=[&]{if(cpuActive){const auto now=cpuClock();const auto delta=now>=cpuMark?now-cpuMark:0;tasks[current]->cpu+=delta;totalCpu+=delta;cpuMark=now;}};
    tasks[0]->startTick=proc->Ticks();
    session.meter=[&]{auto& vm=*tasks[current]->vm;const auto bytes=session.region.Size()+session.mainStack.Size()+session.memory.ProcBytes();vm.peakKiB=(std::max)(vm.peakKiB,(bytes+1023)/1024);};
    session.meter();
    session.discardSignal=[&](unsigned n){for(auto& t:tasks)if(t&&t->vm==tasks[current]->vm)processOf(*t).DiscardSignal(n);};
    proc->collect=[&]{
        charge();session.meter();NativeProcSnapshot snap;snap.ticks=proc->Ticks();snap.cpu=totalCpu;snap.cpu1=poolCpu1;snap.cpus=pool?2:1;
        std::vector<const NativeVm*> seen;
        for(const auto& task:tasks)if(task){
            auto& p=processOf(*task);NativeProcTask t;t.tid=task->pid;t.tgid=p.ProcessId();t.parent=p.parentPid;t.group=p.groupId;t.session=p.sessionId;t.uid=p.uid;
            t.state=task->zombie?'Z':p.job->stopped?'T':(task->vforkChild||task->waiting||task->ioBlocked||task->suspended||task->signalWait.active||task->futex.blocked)?'S':'R';
            const bool details=proc->detailsPid==t.tid||proc->detailsPid==t.tgid;
            if(task->backend)t.files=task->backend->ProcFiles(details);
            if(details&&!task->zombie){
                auto maps=std::make_shared<NativeProcMaps>();
                if(task->vm==tasks[current]->vm){ProcImageMaps(reinterpret_cast<std::uintptr_t>(session.region.Base()),session.region.ProcAccess(),task->program->sources,"[moco-image]",*maps);session.memory.ProcMaps(*maps);}
                else {ProcImageMaps(task->vm->image.address,task->vm->image.access,task->program->sources,"[moco-image]",*maps);NativeMappings::ProcMaps(task->vm->mappings,*maps);}
                if(session.mainStack.Size())ProcImageMaps(reinterpret_cast<std::uintptr_t>(session.mainStack.Base()),session.mainStack.ProcAccess(),{},"[stack]",*maps);
                std::sort(maps->begin(),maps->end(),[](const NativeProcMap& a,const NativeProcMap& b){return a.low<b.low;});task->vm->procMaps=std::move(maps);
            }
            t.maps=task->vm->procMaps;
            t.peakKiB=task->vm->peakKiB;t.childCpu=task->vm->children.cpu;t.switches=task->switches;if(t.tid==t.tgid)t.retiredSwitches=task->vm->deadSwitches;
            t.dispatches=task->dispatches;t.serviceCalls=task->serviceCalls;t.cpu=task->cpu;t.start=task->startTick;t.exitCode=task->waitCode;
            const auto& args=task->program->arguments;t.exe=args.execPath;
            t.comm=t.exe.empty()?(args.argv.empty()?"native":args.argv[0]):t.exe;t.comm=t.comm.substr(t.comm.find_last_of('/')==std::string::npos?0:t.comm.find_last_of('/')+1,15);
            if(!p.comm.empty())t.comm=p.comm;
            if(t.tid==t.tgid)t.retiredCpu=task->vm->deadCpu;
            const auto& program=*task->program;
            if(!task->zombie && program.argBytes && program.argBytes<=8192){
                t.cmdline.resize(static_cast<std::size_t>(program.argBytes));
                if(task->vm==tasks[current]->vm){if(!session.memory.CopyIn(&t.cmdline[0],program.argAddress,t.cmdline.size()))t.cmdline.clear();}
                else {const auto& image=task->vm->image;const auto offset=program.argAddress-image.address;if(program.argAddress<image.address || offset>image.bytes.size() || t.cmdline.size()>image.bytes.size()-offset)t.cmdline.clear();else std::memcpy(&t.cmdline[0],image.bytes.data()+offset,t.cmdline.size());}
            }
            if(!task->zombie){
                if(task->vm==tasks[current]->vm){t.bytes=session.region.Size()+session.mainStack.Size()+session.memory.ProcBytes();}
                else {t.bytes=task->vm->image.bytes.size()+session.mainStack.Size();for(const auto& m:task->vm->mappings.mappings)t.bytes+=4096*std::count(m.present.begin(),m.present.end(),1);}
                t.pages=t.bytes/4096;
                if(std::find(seen.begin(),seen.end(),task->vm.get())==seen.end()){snap.bytes+=t.bytes;seen.push_back(task->vm.get());}
            }
            t.threads=0;for(const auto& peer:tasks)if(peer&&processOf(*peer).ProcessId()==t.tgid)++t.threads;
            if(p.controllingTerminal && p.controllingTerminal->session==p.sessionId){const auto d=p.controllingTerminal->device;t.tty=static_cast<unsigned>(d);t.foreground=p.controllingTerminal->foreground;}
            snap.tasks.push_back(std::move(t));
        }
        proc->Publish(std::move(snap));
    };
    struct ProcScope {Session& session;std::shared_ptr<NativeProcView> view;std::uint64_t& cpu;std::uint64_t& cpu1;std::unique_ptr<LinuxPairPool>& pool;~ProcScope(){session.meter={};session.discardSignal={};view->collect={};NativeProcSnapshot s;s.ticks=view->Ticks();s.cpu=cpu;s.cpu1=cpu1;s.cpus=pool?2:1;view->Publish(std::move(s));}} procScope{session,proc,totalCpu,poolCpu1,pool};
    bool resume=false, terminated=false;
    for (;;) {
        for(std::size_t i=0;i<tasks.size();++i)if(completed[i]&&(!tasks[i]||tasks[i]->zombie||tasks[i]->pid!=completed[i]->pid||tasks[i]->program!=completed[i]->program))completed[i].reset();
        if(session.backend) session.backend->ServiceLifecycle(session.memory);
        session.state.resumeContext=resume ? &session.continuation : nullptr;
        session.state.resumeBytes=nullptr;
        session.state.resumeFs=session.guestFs; session.state.fsEnabled=session.fsEnabled;
        session.yielded=false; session.exitGroup=false; session.request=0; session.clearedTid=0;
        session.peers=false;
        for (std::size_t i=1;i<tasks.size();++i) if (tasks[i]) session.peers=true;
        session.grouped=false;
        for (const auto& peer:tasks) if(peer && !peer->zombie && peer.get()!=tasks[current].get() && peer->vm==tasks[current]->vm) session.grouped=true;
        if (session.backend) session.backend->SetCooperative(true);
        if (!terminated) {
            auto eligible=[&](std::size_t i){if(!tasks[i]||tasks[i]->zombie||tasks[i]->vforkChild||tasks[i]->start||tasks[i]->serialTurn||completed[i]||tasks[i]->waiting||tasks[i]->ioBlocked||tasks[i]->futex.blocked||tasks[i]->suspended||tasks[i]->signalWait.active||tasks[i]->depth||!tasks[i]->backend)return false;auto* p=tasks[i]->backend->ProcessState();if(!p||p->job->stopped||PendingDelivery(*p))return false;unsigned live=0;for(const auto& other:tasks)if(other&&!other->zombie&&other->vm==tasks[i]->vm)++live;if(live>2&&tasks[i]->pid==tasks[i]->vm->id)return false;return PoolSignalsAllowed(*p);};
            std::size_t peer=tasks.size();
            if(!completed[current]&&resume&&eligible(current))for(std::size_t i=0;i<tasks.size();++i)if(i!=current&&eligible(i)&&tasks[i]->vm==tasks[current]->vm&&tasks[i]->program==tasks[current]->program){peer=i;break;}
            if(peer<tasks.size()){
                if(!pool)pool=std::make_unique<LinuxPairPool>();
                auto a=PrepareParallelTurn(session,*tasks[current]);auto b=PrepareParallelTurn(session,*tasks[peer]);
                auto attachWake=[&](ParallelTurn& turn,NativeTask& task){turn.worker->parallelWake=[&,target=&task](const X64SyscallFrame& f){FutexKey key;const auto error=FutexAddress(*target,session,f.rdi,(f.rsi&0x80)!=0,key,nullptr);return error?error:wakeFutex(key,static_cast<std::int32_t>(f.rdx),UINT32_MAX);};};
                attachWake(*a,*tasks[current]);attachWake(*b,*tasks[peer]);
                ++tasks[current]->dispatches;++tasks[peer]->dispatches;
                {NativePreemptionTurn preempt(session,preemptionClock);a->worker->preemption=&preemptionClock;b->worker->preemption=&preemptionClock;
                pool->Run([&]{ExecuteParallelTurn(*a,tasks[current]->program->entry);},[&]{ExecuteParallelTurn(*b,tasks[peer]->program->entry);});}
                tasks[current]->cpu+=a->cpu;tasks[peer]->cpu+=b->cpu;totalCpu+=a->cpu+b->cpu;poolCpu1+=b->cpu;
                completed[current]=std::move(a);completed[peer]=std::move(b);
                diagnostics::Emit("executor","parallel_pair=2; same_vm=1");
            }
            if(completed[current]){tasks[current]->serviceCalls+=completed[current]->worker->dispatchCalls;ApplyParallelTurn(session,*completed[current]);completed[current].reset();}
            else {
                tasks[current]->serialTurn=false;

            if (session.fsEnabled) MocoNativeWriteFsBase(session.guestFs);
            proc->Refresh(tasks[current]->pid);cpuMark=cpuClock();cpuActive=true;
            if(!BindWorkerTrampolines(session)){session.result.status=-12;break;}
            session.dispatchCalls=0;++tasks[current]->dispatches;
            {NativePreemptionTurn preempt(session,preemptionClock);
            NativeExecutionBinding execution(session,session.vmBarrier);
            NativeDispatchRouter::Binding binding(session.dispatchRouter,session);
            MocoNativeEnter(tasks[current]->program->entry,&session.state);}
            tasks[current]->serviceCalls+=session.dispatchCalls;
            charge();cpuActive=false;
            const auto tib=reinterpret_cast<NT_TIB*>(NtCurrentTeb());
            if (reinterpret_cast<std::uintptr_t>(tib->StackBase)!=session.state.hostBase || reinterpret_cast<std::uintptr_t>(tib->StackLimit)!=session.state.hostLimit) {
                session.result.status=-5; session.result.hostError=ERROR_BAD_STACK; break;
            }
            if (session.state.resumeError) { session.result.status=-14; break; }
            if (resume) ++session.result.resumeCount;

            }
        }
        terminated=false;
        if (!session.yielded) {
            auto& ending=*tasks[current];
            if(session.process->clearTid) {
                const std::uint32_t zero=0; SuspendedMemory memory(ending,session);
                if(memory.CopyOut(session.process->clearTid,&zero,4)) session.clearedTid=session.process->clearTid;
                session.process->clearTid=0;
            }
            const auto captured=save(ending);
            if(captured) { session.result.status=captured; break; }
            if(session.clearedTid) {
                FutexKey key;
                if(!FutexAddress(ending,session,session.clearedTid,false,key,nullptr)) wakeFutex(key,1,UINT32_MAX);
            }
            const auto vm=ending.vm;
            const bool wholeGroup=session.exitGroup || session.result.terminationSignal || session.result.status;
            bool remaining=false;
            for(const auto& peer:tasks) if(peer && peer.get()!=&ending && !peer->zombie && peer->vm==vm) remaining=true;
            const auto code=session.result.terminationSignal ? session.result.terminationSignal :
                (session.result.status ? (session.result.faultCode==EXCEPTION_ILLEGAL_INSTRUCTION ? 4u : 11u) : session.result.exitCode<<8);
            diagnostics::Emit("executor","task_exit tid="+std::to_string(ending.pid)+"; status="+std::to_string(session.result.status)+"; wait="+std::to_string(code));
            if(wholeGroup || !remaining) {
                if(vm==rootVm) break;
                NativeTask* leader=nullptr;
                for(auto& peer:tasks) if(peer && peer->vm==vm && peer->pid==vm->id) leader=peer.get();
                if(!leader) { session.result.status=-5; break; }
                for(auto& orphan:tasks)if(orphan && orphan->vm!=vm && orphan->parent==leader->pid){orphan->parent=tasks[0]->pid;processOf(*orphan).parentPid=tasks[0]->pid;}
                leader->finalUsage=usageOf(vm);leader->finalUsage.Add(vm->children);
                const auto parentPid=leader->parent;
                leader->identity=processOf(*leader);
                for(auto& peer:tasks) if(peer && peer->vm==vm) {
                    processOf(*peer).ClearPending(true);if(peer->backend) peer->backend->CancelIo();
                    peer->zombie=true; peer->owned.reset(); peer->backend=nullptr;
                }
                leader->waitCode=code;
                bool autoReap=false;
                for(auto& peer:tasks) if(peer && processOf(*peer).ProcessId()==parentPid && peer->backend) {
                    auto& parent=processOf(*peer);
                    autoReap=parent.Actions()[16].handler==1 || (parent.Actions()[16].flags&2)!=0;
                    if(parent.Actions()[16].handler!=1)parent.QueueSignal(17,leader->pid,leader->identity.uid,(code&127)?2:1,true,(code&127)?int(code&127):int((code>>8)&255));
                    break;
                }
                for(auto& peer:tasks) if(peer && peer->vm==vm && (peer.get()!=leader || autoReap)){if(peer.get()!=leader)vm->deadCpu+=peer->cpu;vm->deadSwitches+=peer->switches;peer.reset();}
                vm->image={}; vm->mappings={}; vm->stack.clear();
            } else {
                processOf(ending).ClearPending();ending.identity=processOf(ending);
                if(ending.backend) ending.backend->CancelIo();
                ending.zombie=true; ending.owned.reset(); ending.backend=nullptr;
                if(ending.pid!=vm->id){vm->deadCpu+=ending.cpu;vm->deadSwitches+=ending.switches;tasks[current].reset();}
            }
            session.result.status=0; session.result.exitCode=0; session.result.terminationSignal=0;
            session.result.faultCode=0; session.result.faultAddress=session.result.faultInstruction=0;
            session.result.faultExpectedFs=session.result.faultObservedFs=0;
        } else {
            // Preserve the inexpensive single-process yield path.
            if (!session.peers && session.request==24) { ++tasks[current]->switches;resume=true; SwitchToThread(); continue; }
            auto& active=*tasks[current];++active.switches;
            const auto captured=save(active);
            if (captured) { session.result.status=captured; break; }
            if(session.request==0x105)active.serialTurn=true;
            if(session.request==0x106)diagnostics::Emit("executor","preempt tid="+std::to_string(active.pid)+"; quantum_ms="+std::to_string(NativePreemptionClock::QuantumMs)+"; syscalls="+std::to_string(session.dispatchCalls));
            active.ioBlocked=session.request==0x100;
            if (session.request==202) {
                const auto& context=active.context;
                const auto op=static_cast<std::uint32_t>(context.Rsi),command=op&~0x180u;
                const bool waitingCall=command==0 || command==9;
                const auto bits=(command==9 || command==10) ? static_cast<std::uint32_t>(context.R9) : UINT32_MAX;
                std::int64_t error=0;
                FutexWait pending; pending.timed=waitingCall && context.R10;
                if(command!=0 && command!=1 && command!=3 && command!=4 && command!=9 && command!=10) error=-95;
                else if((op&0x100) && command!=9) error=-38;
                else if(!bits) error=-22;
                if(!error && pending.timed) {
                    std::array<std::int64_t,2> time{}; SuspendedMemory memory(active,session);
                    if(!memory.CopyIn(time.data(),context.R10,sizeof(time))) error=-14;
                    else if(time[0]<0 || time[1]<0 || time[1]>=1000000000) error=-22;
                    else if(command==9) { pending.clock=(op&0x100) ? 0 : 1; pending.seconds=time[0]; pending.nanoseconds=time[1]; }
                    else {
                        const auto start=Monotonic100ns(),fraction=static_cast<std::uint64_t>((time[1]+99)/100),seconds=static_cast<std::uint64_t>(time[0]);
                        const auto duration=seconds>(UINT64_MAX-fraction)/10000000 ? UINT64_MAX : seconds*10000000+fraction;
                        pending.deadline=duration>UINT64_MAX-start ? UINT64_MAX : start+duration;
                    }
                }
                FutexKey key; std::uint32_t value=0;
                if(!error) error=FutexAddress(active,session,context.Rdi,(op&0x80)!=0,key,(!waitingCall && (op&0x80)) ? nullptr : &value);
                if(!error && waitingCall && value!=static_cast<std::uint32_t>(context.Rdx)) error=-11;
                if(!error && waitingCall) {
                    pending.key=std::move(key); pending.bits=bits; pending.sequence=++futexSequence;
                    active.futex=std::move(pending);
                    bool expired=false; error=FutexExpired(active,expired);
                    if(!error && expired) error=-110;
                    if(!error) active.futex.blocked=true;
                    else active.futex={};
                } else if(!error && (command==3 || command==4)) {
                    FutexKey destination; std::uint32_t observed=0;
                    if (static_cast<std::int32_t>(context.Rdx)<0 || static_cast<std::int32_t>(context.R10)<0) error=-22;
                    else error=FutexAddress(active,session,context.R8,(op&0x80)!=0,destination,nullptr);
                    if(!error && command==4) {
                        SuspendedMemory memory(active,session);
                        if(!memory.CopyIn(&observed,context.Rdi,4)) error=-14;
                        else if(observed!=static_cast<std::uint32_t>(context.R9)) error=-11;
                    }
                    if(!error) {
                        const auto woke=context.Rdx ? wakeFutex(key,static_cast<std::int32_t>(context.Rdx),UINT32_MAX) : 0;
                        std::int64_t moved=0;
                        while(moved<static_cast<std::int32_t>(context.R10)) {
                            NativeTask* selected=nullptr;
                            for(auto& peer:tasks) if(peer && !peer->zombie && peer->futex.blocked && peer->futex.key.Matches(key) &&
                                (!selected || peer->futex.sequence<selected->futex.sequence)) selected=peer.get();
                            if(!selected || key.Matches(destination)) break;
                            selected->futex.key=destination; ++moved;
                        }
                        error=woke+moved;
                    }
                } else if(!error) error=wakeFutex(key,static_cast<std::int32_t>(context.Rdx),bits);
                active.context.Rax=static_cast<std::uint64_t>(error);
            } else if (session.request==130) {
                active.suspended=true; active.suspendMask=session.suspendMask;
                active.context.Rax=static_cast<std::uint64_t>(-4LL);
            } else if (session.request==57 || session.request==58 || session.request==56 || session.request==435) {
                CloneRequest clone;
                auto decoded=DecodeClone(session.request,active,session,clone);
                std::size_t slot=1;
                while (slot<tasks.size() && tasks[slot]) ++slot;
                if(!decoded && !(clone.flags&0x10000) && !NativeSnapshotFits(snapshotBytes(),vmBytes(*active.vm)))decoded=-11;
                if(!decoded && nextPid>=0x7fffffffU)decoded=-11;
                std::int64_t error=decoded ? decoded : (slot<tasks.size() ? -38 : -11);
                if (!decoded && slot<tasks.size() && active.backend) {
                    try {
                        auto child=std::make_unique<NativeTask>();child->startTick=proc->Ticks();
                        child->program=active.program;
                        child->context=active.context; child->context.Rax=0;
                        child->vm=(clone.flags&0x10000) ? active.vm : std::make_shared<NativeVm>(*active.vm);
                        child->stackBase=active.stackBase; child->stackLimit=active.stackLimit;
                        if (!(clone.flags&0x10000)) child->vm->id=nextPid,child->vm->deadCpu=0,child->vm->deadSwitches=0,child->vm->children=NativeUsage{},child->vm->peakKiB=(session.region.Size()+session.mainStack.Size()+session.memory.ProcBytes()+1023)/1024;
                        else { child->context.Rsp=clone.stack; child->stackBase=clone.stackBase; child->stackLimit=clone.stackLimit; }
                        child->fs=active.fs; child->signals=active.signals; child->depth=active.depth;
                        if (clone.flags&0x10000) { child->signals={}; child->depth=0; }
                        child->owned=active.backend->CloneProcess(nextPid,error,clone.flags&0x8050600);
                        if (child->owned) {
                            child->backend=child->owned.get(); child->pid=nextPid; child->parent=processOf(active).ProcessId();
                            {
                                if (clone.flags&0x00080000) child->fs=clone.tls;
                                if (auto process=child->backend->ProcessState()) process->clearTid=(clone.flags&0x00200000) ? clone.childTid : 0;
                                // Linux's parent/child put_user TID stores are best effort.
                                // Write saved banks rather than the scheduler's host stack.
                                const auto top=session.state.mainBase;
                                if (clone.flags&0x01000000) FrozenWord(*child,session,top,clone.childTid,child->pid);
                                if (clone.flags&0x00100000) FrozenWord(active,session,top,clone.parentTid,child->pid);
                                if (clone.flags&0x10000) {
                                    if (clone.flags&0x00100000) session.memory.CopyOut(clone.parentTid,&child->pid,4);
                                    if (clone.flags&0x01000000) session.memory.CopyOut(clone.childTid,&child->pid,4);
                                }
                                ++nextPid;
                                diagnostics::Emit("job","spawn pid="+std::to_string(child->pid)+" parent="+std::to_string(child->parent));
                                if(session.request==58){active.vforkChild=child->pid;active.vforkProgram=child->program;}
                                active.context.Rax=child->pid; tasks[slot]=std::move(child); error=0;
                            }
                        }
                    } catch (const std::bad_alloc&) { error=-12; }
                }
                if (error) active.context.Rax=static_cast<std::uint64_t>(error);
            } else if (session.request==0x101) {
                std::vector<unsigned char> bytes;
                std::vector<std::uint64_t> sites;
                NativeElfArguments args;
                std::int64_t error=-38;
                if (active.backend && active.backend->TakeExecImage(bytes,sites,args)) {
                    if (registration.registered) { RtlDeleteFunctionTable(registration.functions.data()); registration.registered=false; }
                    try {
                        Registration incoming;
                        std::uint64_t incomingEntry=0;
                        const auto prepared=PrepareNativeImage(session,incoming,incomingEntry,bytes.data(),bytes.size(),sites.data(),sites.size(),&args);
                        error=prepared.status;
                        if (!error) {
                            auto program=CaptureProgram(session,incoming,incomingEntry);
                            NativeRegion::Image image;
                            const auto vm=active.vm;
                            std::size_t leaderIndex=0;while(leaderIndex<tasks.size()&&(!tasks[leaderIndex]||tasks[leaderIndex]->vm!=vm||tasks[leaderIndex]->pid!=vm->id))++leaderIndex;
                            UserSyscallBackend* destination=leaderIndex<tasks.size()?(vm==rootVm?rootBackend:tasks[leaderIndex]->backend):nullptr;
                            const bool takeover=destination&&destination!=active.backend;
                            if(leaderIndex==tasks.size())error=-5;
                            else if(takeover&&(!destination->ExecBackendKind()||destination->ExecBackendKind()!=active.backend->ExecBackendKind()))error=-95;
                            else if (!session.region.Capture(image)) error=-12;
                            else if (!(error=active.backend->CommitExec())) {
                                const auto parent=tasks[leaderIndex]->parent;const auto started=tasks[leaderIndex]->startTick;
                                const bool sessionLeader=processOf(*tasks[leaderIndex]).sessionLeader;
                                // Commit only after the new ELF and descriptor transaction
                                // succeed. Retire peers without SIGCHLD or robust-owner exits.
                                for(auto& peer:tasks)if(peer&&peer.get()!=&active&&peer->vm==vm){
                                    const auto clear=processOf(*peer).clearTid;
                                    if(clear){FrozenWord(*peer,session,session.state.mainBase,clear,0);FutexKey key;if(!FutexAddress(*peer,session,clear,false,key,nullptr))wakeFutex(key,1,UINT32_MAX);}
                                    processOf(*peer).ClearPending();if(peer->backend)peer->backend->CancelIo();
                                }
                                std::unique_ptr<UserSyscallBackend> retained;
                                if(takeover){destination->AdoptExec(*active.backend);retained=std::move(tasks[leaderIndex]->owned);active.owned.reset();active.owned=std::move(retained);active.backend=destination;}
                                for(auto& peer:tasks)if(peer&&peer.get()!=&active&&peer->vm==vm){vm->deadCpu+=peer->cpu;vm->deadSwitches+=peer->switches;peer.reset();}
                                active.pid=vm->id;active.parent=parent;active.startTick=started;active.zombie=false;
                                session.backend=active.backend;session.syscalls.SetBackend(active.backend);session.process=active.backend->ProcessState();
                                session.process->pid=vm->id;session.process->tgid=0;session.process->parentPid=parent;session.process->sessionLeader=sessionLeader;
                                active.program=std::move(program);vm->image=std::move(image);vm->mappings={};vm->stack.clear();vm->stackLow=session.state.mainBase;vm->procMaps.reset();
                                active.stackBase=session.state.mainBase;active.stackLimit=session.state.mainLimit;
                                active.fs=0;active.depth=0;active.signals={};active.start=true;active.waiting=active.ioBlocked=active.suspended=active.waitMaskActive=false;active.futex={};active.signalWait={};
                                session.process->OnExec();session.process->comm=active.program->Comm();active.identity=*session.process;
                                if(current!=leaderIndex){tasks[leaderIndex]=std::move(tasks[current]);current=leaderIndex;}
                                session.result.faultCode=0; session.result.faultInstruction=session.result.faultAddress=0;
                                session.result.faultExpectedFs=session.result.faultObservedFs=0;
                                diagnostics::Emit("executor","exec committed pid="+std::to_string(vm->id)+"; one surviving thread");
                                ++session.result.execCount;
                            }
                        }
                    } catch (const std::bad_alloc&) { error=-12; }
                }
                if (error) active.context.Rax=static_cast<std::uint64_t>(error);
            } else if (session.request==0x103) {
                auto& caller=processOf(active);
                const auto number=session.signalCall;
                auto targetPid=static_cast<std::int32_t>(active.context.Rdi);
                std::int64_t error=-3;
                if (number==111) error=caller.groupId;
                else if (number==112) {
                    bool exists=caller.sessionLeader;
                    for (auto& task:tasks) if (task && processOf(*task).groupId==caller.pid) exists=true;
                    if (exists) error=-1;
                    else { caller.controllingTerminal.reset();caller.sessionLeader=true; caller.sessionId=caller.groupId=caller.pid; error=caller.pid; }
                } else {
                    if (!targetPid) targetPid=static_cast<std::int32_t>(caller.pid);
                    auto requested=static_cast<std::int32_t>(active.context.Rsi);
                    if (number==109 && requested<0) error=-22;
                    else for (auto& task:tasks) if (task && static_cast<std::int32_t>(task->pid)==targetPid) {
                        auto& target=processOf(*task);
                        if (number==121) error=target.groupId;
                        else if (number==124) error=target.sessionId;
                        else {
                            if (!requested) requested=targetPid;
                            if (task->parent!=active.pid && task->pid!=active.pid) error=-3;
                            else if (task->parent==active.pid && target.sessionId!=caller.sessionId) error=-1;
                            else if (task->parent==active.pid && target.execed) error=-13;
                            else if (target.sessionLeader) error=-1;
                            else {
                                bool exists=requested==targetPid;
                                for(auto& member:tasks) if(member && processOf(*member).groupId==static_cast<std::uint32_t>(requested) &&
                                    processOf(*member).sessionId==caller.sessionId) exists=true;
                                if (!exists) error=-1;
                                else { target.groupId=static_cast<std::uint32_t>(requested); error=0; }
                            }
                        }
                        break;
                    }
                }
                active.context.Rax=static_cast<std::uint64_t>(error);
            } else if(session.request==0x102){
                const auto call=session.signalCall;const auto target=static_cast<std::int32_t>(active.context.Rdi);const bool queued=call==129||call==297,directed=call==200||call==234||call==297;const auto tid=static_cast<std::int32_t>(call==234||call==297?active.context.Rsi:active.context.Rdi);const auto signal=static_cast<std::uint32_t>(call==234||call==297?active.context.Rdx:active.context.Rsi);
                auto& sender=processOf(active);NativeSignalInfo info;info.pid=sender.ProcessId();info.uid=sender.uid;info.code=directed?-6:0;std::int64_t error=signal>64||((call==200||call==234||call==297)&&(target<=0||tid<=0))||(queued&&(!signal||target<=0))?-22:-3;
                bool valid=error!=-22;
                if(queued&&valid){std::array<unsigned char,128> raw{};if(!session.memory.CopyIn(raw.data(),call==129?active.context.Rdx:active.context.R10,raw.size())){error=-14;valid=false;}else{info=NativeSignalInfo::Decode(raw);if(info.code==-6||(info.code>=0&&static_cast<std::uint32_t>(target)!=sender.ProcessId())){error=-1;valid=false;}}}
                std::array<std::uint32_t,NativeTaskLimit> sent{};std::size_t count=0;bool success=false;
                if(valid)for(auto& task:tasks)if(task){auto& p=processOf(*task);bool match=false;
                    if(directed)match=task->pid==static_cast<std::uint32_t>(tid)&&((call!=234&&call!=297)||p.ProcessId()==static_cast<std::uint32_t>(target));
                    else match=target>0?p.ProcessId()==static_cast<std::uint32_t>(target):target==0?p.groupId==sender.groupId:target==-1?p.ProcessId()!=sender.ProcessId():p.groupId==static_cast<std::uint64_t>(-std::int64_t(target));
                    if(!match)continue;if(task->zombie){if(!directed&&!queued)success=true;continue;}
                    if(!directed){if(std::find(sent.begin(),sent.begin()+count,p.ProcessId())!=sent.begin()+count)continue;sent[count++]=p.ProcessId();}
                    if(signal==18)for(auto& peer:tasks)if(peer&&peer->vm==task->vm)processOf(*peer).pending&=~(NativeProcessState::Bit(19)|NativeProcessState::Bit(20)|NativeProcessState::Bit(21)|NativeProcessState::Bit(22));
                    bool blocked=signal&&(p.mask&NativeProcessState::Bit(signal));if(!directed&&signal)for(const auto& peer:tasks)if(peer&&peer->vm==task->vm&&(processOf(*peer).mask&NativeProcessState::Bit(signal)))blocked=true;
                    const auto result=signal&&(signal==18||p.Actions()[signal-1].handler!=1||blocked)?p.QueueInfo(signal,info,!directed):0;
                    if(!result)success=true;else error=result;
                }
                active.context.Rax=static_cast<std::uint64_t>(success?0:error);
            } else if(session.request==128){
                std::int64_t error=0;std::uint64_t mask=0;std::array<std::int64_t,2> timeout{};
                if(active.context.R10!=8)error=-22;else if(!session.memory.CopyIn(&mask,active.context.Rdi,8))error=-14;
                else if(active.context.Rdx&&!session.memory.CopyIn(timeout.data(),active.context.Rdx,sizeof timeout))error=-14;
                else if(timeout[0]<0||timeout[1]<0||timeout[1]>=1000000000)error=-22;
                if(error)active.context.Rax=static_cast<std::uint64_t>(error);
                else {active.signalWait.active=true;active.signalWait.mask=NativeProcessState::Blockable(mask);active.signalWait.info=active.context.Rsi;active.signalWait.deadline=UINT64_MAX;if(active.context.Rdx){const auto now=Monotonic100ns(),part=std::uint64_t((timeout[1]+99)/100),seconds=std::uint64_t(timeout[0]);const auto duration=seconds>(UINT64_MAX-part)/10000000?UINT64_MAX:seconds*10000000+part;active.signalWait.deadline=duration>UINT64_MAX-now?UINT64_MAX:now+duration;}}
            } else if(session.request==98||session.request==100){active.accountingRequest=session.request;
            } else if (session.request==61) {
                active.waitPid=session.waitPid; active.waitStatus=session.waitStatus;active.waitUsage=session.waitUsage;
                active.waitGroup=active.waitPid==0 ? processOf(active).groupId : static_cast<std::uint32_t>(-std::int64_t(active.waitPid));
                if (active.waitPid==INT32_MIN) active.context.Rax=static_cast<std::uint64_t>(-3LL);
                else if (session.waitOptions&~11ULL)
                    active.context.Rax=static_cast<std::uint64_t>(-95LL);
                else {
                    active.waiting=true; active.noHang=(session.waitOptions&1)!=0;active.waitFlags=static_cast<std::uint32_t>(session.waitOptions);
                }
            }
        }
        bool selected=false, blocked=false;
        do {
        blocked=false;
        // Publish state transitions once per process, through the existing
        // SIGCHLD queue. wait4 consumes job events without reaping the task.
        for(auto& child:tasks)if(child && !child->zombie && child->pid==child->vm->id){
            auto& job=*processOf(*child).job;
            if(job.notified!=job.generation){job.notified=job.generation;
                diagnostics::Emit("job","transition pid="+std::to_string(child->pid)+" stopped="+std::to_string(job.stopped?1:0)+" signal="+std::to_string(job.stopSignal));
                for(auto& parent:tasks)if(parent && !parent->zombie && parent->pid==child->parent){
                    auto& state=processOf(*parent);
                    if(!(state.Actions()[16].flags&1) && state.Actions()[16].handler!=1)state.QueueSignal(17,child->pid,processOf(*child).uid,job.stopped?5:6,true,job.stopped?int(job.stopSignal):18);
                }
            }
        }
        for (std::size_t step=1;step<=tasks.size();++step) {
            const auto candidate=(current+step)%tasks.size();
            if (!tasks[candidate] || tasks[candidate]->zombie) continue;
            auto& task=*tasks[candidate];
            if(task.vforkChild){bool retained=false;for(const auto& child:tasks)if(child&&child->pid==task.vforkChild&&!child->zombie&&child->program==task.vforkProgram)retained=true;if(retained){blocked=true;continue;}task.vforkChild=0;task.vforkProgram.reset();}
            const auto process=task.backend ? task.backend->ProcessState() : nullptr;
            const auto signal=process ? PendingDelivery(*process) : 0;
            if(process && process->job->stopped && signal!=9){blocked=true;continue;}
            if(process && signal && NativeProcessState::StopDefault(signal) && !process->Actions()[signal-1].handler){
                process->ConsumeSignal(NativeProcessState::Bit(signal));process->Stop(signal);blocked=true;continue;
            }
            const bool fatal=signal && !process->Actions()[signal-1].handler;
            const bool caught=signal && process->Actions()[signal-1].handler>1;
            const bool restart=caught && (process->Actions()[signal-1].flags&0x10000000);
            if(task.futex.blocked) {
                bool expired=false; const auto error=FutexExpired(task,expired);
                if(!error && !expired && !signal) { blocked=true; continue; }
                const bool retry=caught && restart && !task.futex.timed && !expired && !error;
                task.futex={};
                if(retry) { task.context.Rip-=2; task.context.Rax=202; }
                else task.context.Rax=static_cast<std::uint64_t>(error ? error : expired ? -110LL : -4LL);
            }
            const bool ioReady=!task.ioBlocked || !task.backend || (!fatal && task.backend->IoReady());
            const auto waitSignal=task.signalWait.active&&process?process->NextSignal(task.signalWait.mask):0;
            if(task.signalWait.active&&!waitSignal&&!signal&&Monotonic100ns()<task.signalWait.deadline){blocked=true;continue;}
            if (task.suspended && !signal) { blocked=true; continue; }
            if (task.ioBlocked && !signal && !ioReady) { blocked=true; continue; }
            if (!load(task)) { session.result.status=-5; return session.result; }
            if(task.signalWait.active){
                std::int64_t result=signal?-4:-11;
                if(waitSignal){const auto info=process->PendingInfo(waitSignal).Abi(waitSignal);if(task.signalWait.info&&!session.memory.CopyOut(task.signalWait.info,info.data(),info.size()))result=-14;else {result=waitSignal;process->ConsumeSignal(NativeProcessState::Bit(waitSignal));}}
                task.signalWait.active=false;task.context.Rax=static_cast<std::uint64_t>(result);session.continuation=task.context;
            }
            if(task.accountingRequest){finishAccounting(task);session.continuation=task.context;}
            std::array<const NativeRegion::Image*,NativeTaskLimit> imageBanks{};
            std::array<const NativeMappings::Image*,NativeTaskLimit> mapBanks{};
            std::size_t bankCount=0;
            for (const auto& bank : tasks) if (bank && !bank->zombie) {
                imageBanks[bankCount]=&bank->vm->image; mapBanks[bankCount++]=&bank->vm->mappings;
            }
            session.region.ReleaseUnused(imageBanks.data(),bankCount);
            session.memory.ReleaseUnused(mapBanks.data(),bankCount);
            if (fatal) task.waiting=false;
            if (task.waiting) {
                wait(task);
                if (task.waiting && caught) {
                    task.waiting=false;
                    if (restart) { task.context.Rip-=2; task.context.Rax=61; }
                    else task.context.Rax=static_cast<std::uint64_t>(-4LL);
                }
                if (task.waiting) continue;
                session.continuation=task.context;
            }
            bool interrupted=false;
            if (task.ioBlocked && caught && !ioReady && task.backend) {
                auto& context=task.context;
                X64SyscallFrame frame{context.Rax,context.Rdi,context.Rsi,context.Rdx,context.R10,context.R8,context.R9};
                SuspendedMemory memory(task,session); bool restartable=false;
                const auto error=task.backend->InterruptIo(frame,memory,restartable);
                if (!(restart && restartable && error==-4)) {
                    context.Rax=static_cast<std::uint64_t>(error); context.Rcx=context.Rip+2;
                    context.R11=context.EFlags; context.Rip+=2;
                }
                session.continuation=context;
                interrupted=true;
            }
            current=candidate; selected=true; resume=!task.start; task.start=false;
            const bool ioResume=task.ioBlocked && !fatal && !interrupted;
            if (task.ioBlocked && task.backend && !interrupted) { if (fatal) task.backend->CancelIo(); else task.backend->ResumeIo(); }
            task.ioBlocked=false;
            // Caught signals save either an EINTR return or a fresh syscall
            // retry in their signal frame. Fatal signals cancel without retry.
            const auto depth=session.signalDepth;
            if (!ioResume && !DeliverWaitSignal(session,session.continuation)) terminated=true;
            if (task.suspended) {
                // The handler runs with the temporary mask, but sigreturn must
                // restore the mask from before the atomic suspend operation.
                if (session.signalDepth>depth) SetSignalMask(session.signalFrames[depth],task.suspendMask);
                task.suspended=false;
            }
            break;
        }
        if (!selected && blocked) {
            for(const auto& task:tasks) if(task && task->backend && !task->zombie) {task->backend->ServiceLifecycle(session.memory);break;}
            Sleep(1);
        }
        } while (!selected && blocked);
        if (!selected) { session.result.status=-35; break; }
    }
    return session.result;
}
NativeElfResult PrepareNativeImage(Session& session, Registration& registration, std::uint64_t& entry, const void* bytes, std::size_t size,
    const std::uint64_t* syscallSites, std::size_t siteCount,
    const NativeElfArguments* arguments)
{
    NativeElfResult result;
    session.arguments=arguments?*arguments:NativeElfArguments{};
    if (!syscallSites || !siteCount || siteCount > 8192) { result.status = -22; return result; }
    try {
        StagedElf staged;
        result.status = StageElf(bytes, size, staged);
        if (result.status) return result;
        std::uint64_t low = UserMmu::UserEnd, high = 0;
        for (const auto& segment : staged.segments) {
            low = (std::min)(low, segment.address & ~std::uint64_t(65535));
            high = (std::max)(high, segment.address + segment.size);
            if ((segment.elfFlags & 3) == 3 || !(segment.elfFlags & 4)) {
                result.status = -95; return result; // W+X and unreadable segments unsupported
            }
        }
        const auto metadata = (high + 65535) & ~std::uint64_t(65535);
        if (metadata - low > 63 * 1024 * 1024) { result.status = -12; return result; }
        session.executable.clear();
        if (!session.region.Allocate(static_cast<std::size_t>(metadata - low + 65536), static_cast<std::uintptr_t>(low))) {
            result.status = -12; result.hostError = session.region.LastError(); return result;
        }
        if (!session.region.Protect(0, session.region.Size(), NativeRegion::Access::None)) {
            result.status = -13; result.hostError = session.region.LastError(); return result;
        }
        for (const auto& segment : staged.segments) {
            const auto page = segment.address & ~std::uint64_t(4095);
            const auto pageEnd = (segment.address + segment.size + 4095) & ~std::uint64_t(4095);
            if (!session.region.Protect(static_cast<std::size_t>(page - low), static_cast<std::size_t>(pageEnd - page),
                NativeRegion::Access::ReadWrite)) {
                result.status = -13; result.hostError = session.region.LastError(); return result;
            }
            std::vector<unsigned char> data(static_cast<std::size_t>(segment.size));
            if (!staged.memory->CopyIn(data.data(), segment.address, data.size()) ||
                !session.region.Write(static_cast<std::size_t>(segment.address - low), data.data(), data.size())) {
                result.status = -14; return result;
            }
        }
        session.fsSites.clear();
        session.sites.assign(syscallSites, syscallSites + siteCount);
        std::sort(session.sites.begin(), session.sites.end());
        if (std::adjacent_find(session.sites.begin(), session.sites.end()) != session.sites.end()) {
            result.status = -22; return result;
        }
        for (auto encoded : session.sites) {
            const auto site=SiteAddress(encoded);
            bool executable = false;
            for (const auto& segment : staged.segments)
                if ((segment.elfFlags & 1) && site >= segment.address &&
                    segment.size >= 2 && site - segment.address <= segment.size - 2) executable = true;
            unsigned char instruction[2];
            if (!executable || site < low || !session.region.Read(static_cast<std::size_t>(site - low), instruction, 2) ||
                (!(encoded&FsSiteTag) && (instruction[0] != 0x0f || instruction[1] != 0x05))) { result.status = -8; return result; }
            if(encoded&FsSiteTag) {
                unsigned char bytesFs[15]{};std::size_t available=0;
                for(const auto& segment:staged.segments) if((segment.elfFlags&1) && site>=segment.address && site-segment.address<segment.size) available=static_cast<std::size_t>((std::min)(std::uint64_t(15),segment.size-(site-segment.address)));
                SoftwareFsInstruction decoded;
                if(!available || !session.region.Read(static_cast<std::size_t>(site-low),bytesFs,available) || !DecodeSoftwareFs(bytesFs,available,decoded)) {result.status=-95;return result;}
                session.fsSites.emplace(site,decoded);if(session.fsEnabled) continue;
            }
            const unsigned char trap[] = {0x0f, 0x0b};
            if (!session.region.Write(static_cast<std::size_t>(site - low), trap, 2)) { result.status = -14; return result; }
        }
        const auto metaOffset = static_cast<std::size_t>(metadata - low);
        if (!session.region.Protect(metaOffset, 65536, NativeRegion::Access::ReadWrite)) {
            result.status = -13; result.hostError = session.region.LastError(); return result;
        }
        // UNWIND_INFO v1 + EHANDLER, zero prologue/codes, handler RVA, session ptr.
        unsigned char unwind[16] = {9, 0, 0, 0};
        const auto thunkRva = static_cast<DWORD>(metaOffset + 4096);
        std::memcpy(unwind + 4, &thunkRva, 4);
        auto sessionPointer = &session.dispatchRouter;
        std::memcpy(unwind + 8, &sessionPointer, sizeof(sessionPointer));
        if (!session.region.Write(metaOffset, unwind, sizeof(unwind)) ||
            !session.region.Write(metaOffset + 32, "native-smoke", 13)) { result.status = -14; return result; }
        session.state.argv0 = metadata + 32;
        const NativeElfArguments defaults;
        const auto& args = arguments ? *arguments : defaults;
        if (args.argv.size() > 32 || args.environment.size() > 32) { result.status = -7; return result; }
        std::vector<std::uint64_t> words;
        words.push_back(args.argv.empty() ? 1 : args.argv.size());
        std::size_t stringOffset = metaOffset + 16384, stringBytes = 0;
        auto append = [&](const std::string& value) {
            if (value.find('\0') != std::string::npos || value.size() > 4095 || value.size() + 1 > 8192 - stringBytes) return false;
            if (!session.region.Write(stringOffset, value.c_str(), value.size() + 1)) return false;
            words.push_back(low + stringOffset);
            stringOffset += value.size() + 1; stringBytes += value.size() + 1;
            return true;
        };
        if (args.argv.empty() && !append("")) { result.status = -7; return result; }
        for (const auto& value : args.argv) if (!append(value)) { result.status = -7; return result; }
        session.argAddress=low+metaOffset+16384;session.argBytes=stringBytes;
        words.push_back(0);
        auto environment=args.environment;
        environment.erase(std::remove_if(environment.begin(),environment.end(),[](const std::string& value) {return value.compare(0,17,"MOCO_TLS_BACKEND=")==0;}),environment.end());
        environment.push_back(std::string("MOCO_TLS_BACKEND=")+(session.fsEnabled?"native":"software"));
        for (const auto& value : environment) if (!append(value)) { result.status = -7; return result; }
        words.push_back(0);
        if (staged.programHeaders) words.insert(words.end(), {3, args.auxPhdr ? args.auxPhdr : staged.programHeaders,
            4, staged.programHeaderSize, 5, args.auxPhnum ? args.auxPhnum : staged.programHeaderCount});
        if(!args.execPath.empty()) {
            if(args.execPath.size()>4095 || !session.region.Write(metaOffset+40960,args.execPath.c_str(),args.execPath.size()+1)) { result.status=-7; return result; }
            words.insert(words.end(),{31,metadata+40960});
        }
        words.insert(words.end(), {51,NativeMinSignalStack,6, 4096, 7, args.auxBase, 9, args.auxEntry ? args.auxEntry : staged.entry, 11,0,12,0,13,0,14,0,23,0,0,0});
        if (!session.region.Write(metaOffset + 8192, words.data(), words.size() * sizeof(words[0]))) { result.status = -14; return result; }
        session.state.initialWords = metadata + 8192;
        session.state.wordCount = words.size();
        // Handler thunk is in the same registered image (32-bit RVA), while the
        // static C++ language handler may live anywhere in the host address space.
        unsigned char thunk[12] = {0x48, 0xb8, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xe0};
        const auto handler = reinterpret_cast<std::uintptr_t>(&MocoNativeDispatchEntry);
        std::memcpy(thunk + 2, &handler, 8);
        if (!session.region.Write(metaOffset + 4096, thunk, sizeof(thunk))) { result.status = -14; return result; }
        const unsigned char signalLaunch[]={0x65,0x4c,0x89,0x14,0x25,8,0,0,0,0x65,0x4c,0x89,0x1c,0x25,16,0,0,0,0x49,0x89,0xfb,0x4c,0x89,0xcc,0x4c,0x89,0xcf,0x4c,0x89,0xc6,0xb9,0,1,0,0,0xfc,0xf3,0x48,0xa5,0x4c,0x89,0xdf,0x49,0x8d,0xb1,0xb0,3,0,0,0x49,0x8d,0x51,8,0x4c,0x89,0xcc,0x4c,0x8b,0x42,0x28,0xff,0xe0};
        session.signalThunk = metadata + 4096 + 32;
        if (!session.region.Write(metaOffset + 4096 + 32, signalLaunch, sizeof(signalLaunch))) { result.status = -14; return result; }
        registration.functions.push_back({static_cast<DWORD>(metaOffset + 4096 + 32),
            static_cast<DWORD>(metaOffset + 4096 + 32 + sizeof(signalLaunch)), static_cast<DWORD>(metaOffset)});
        // Re-establish FS after Windows restores CONTEXT, immediately before
        // retrying an FS-relative instruction. No flags/registers are consumed.
        session.tlsThunk=metadata+4096+96; session.tlsData=metadata+32768;
        unsigned char tlsLaunch[]={0x50,0x48,0x8b,0x05,0,0,0,0,0xf3,0x48,0x0f,0xae,0xd0,0x58,0xff,0x25,0,0,0,0};
        const auto fsRelative=static_cast<std::int32_t>(session.tlsData-(session.tlsThunk+8));
        const auto pcRelative=static_cast<std::int32_t>(session.tlsData+8-(session.tlsThunk+20));
        std::memcpy(tlsLaunch+4,&fsRelative,4); std::memcpy(tlsLaunch+16,&pcRelative,4);
        if (!session.region.Write(metaOffset+4096+96,tlsLaunch,sizeof(tlsLaunch))) { result.status=-14; return result; }
        registration.functions.push_back({static_cast<DWORD>(metaOffset+4096+96),
            static_cast<DWORD>(metaOffset+4096+96+sizeof(tlsLaunch)),static_cast<DWORD>(metaOffset)});
        session.signalReturnThunk=metadata+4096+160;
        std::vector<unsigned char> signalReturn;
        auto relative=[&](std::initializer_list<unsigned char> opcode,std::uint64_t target){signalReturn.insert(signalReturn.end(),opcode);const auto disp=static_cast<std::int32_t>(target-(session.signalReturnThunk+signalReturn.size()+4));const auto at=signalReturn.size();signalReturn.resize(at+4);std::memcpy(signalReturn.data()+at,&disp,4);};
        relative({0x48,0x89,0x05},session.tlsData+152);relative({0x48,0x8b,0x05},session.tlsData+128);
        for(auto byte:{0x65,0x48,0x89,0x04,0x25,8,0,0,0})signalReturn.push_back(static_cast<unsigned char>(byte));
        relative({0x48,0x8b,0x05},session.tlsData+136);for(auto byte:{0x65,0x48,0x89,0x04,0x25,16,0,0,0})signalReturn.push_back(static_cast<unsigned char>(byte));
        relative({0x48,0x8b,0x05},session.tlsData+152);relative({0xff,0x25},session.tlsData+144);
        if(!session.region.Write(metaOffset+4096+160,signalReturn.data(),signalReturn.size())){result.status=-14;return result;}
        registration.functions.push_back({static_cast<DWORD>(metaOffset+4096+160),static_cast<DWORD>(metaOffset+4096+160+signalReturn.size()),static_cast<DWORD>(metaOffset)});
        for (const auto& segment : staged.segments) {
            const auto page = segment.address & ~std::uint64_t(4095);
            const auto pageEnd = (segment.address + segment.size + 4095) & ~std::uint64_t(4095);
            const auto access = (segment.elfFlags & 1) ? NativeRegion::Access::ExecuteRead :
                ((segment.elfFlags & 2) ? NativeRegion::Access::ReadWrite : NativeRegion::Access::Read);
            if (!session.region.Protect(static_cast<std::size_t>(page - low), static_cast<std::size_t>(pageEnd - page), access)) {
                result.status = -13; result.hostError = session.region.LastError(); return result;
            }
            if (segment.elfFlags & 1) {
                session.executable.push_back({segment.address, segment.address + segment.size});
                registration.functions.push_back({static_cast<DWORD>(segment.address - low),
                    static_cast<DWORD>(segment.address + segment.size - low), static_cast<DWORD>(metaOffset)});
            }
        }
        if (!session.region.Protect(metaOffset, 4096, NativeRegion::Access::Read) ||
            !session.region.Protect(metaOffset + 4096, 4096, NativeRegion::Access::ExecuteRead) ||
            !session.region.Protect(metaOffset + 8192, 65536 - 8192, NativeRegion::Access::Read) ||
            !session.region.Protect(metaOffset + 16384, 8192, NativeRegion::Access::ReadWrite) ||
            !session.region.Protect(metaOffset + 32768, 4096, NativeRegion::Access::ReadWrite)) {
            result.status = -13; result.hostError = session.region.LastError(); return result;
        }
        std::sort(registration.functions.begin(), registration.functions.end(),
            [](const RUNTIME_FUNCTION& a, const RUNTIME_FUNCTION& b) { return a.BeginAddress < b.BeginAddress; });
        entry=staged.entry; result.status=0; return result;
    } catch (const std::bad_alloc&) { result.status = -12; return result; }
}
}
#endif
static NativeElfResult RunNativeWorkerImage(const void* bytes, std::size_t size,
    const std::uint64_t* sites, std::size_t count, UserDevices& devices, UserSyscallBackend* backend,
    const NativeElfArguments* arguments)
{
    NativeElfResult result;
#if defined(_M_X64)
    try {
        // Probe against the reservation, not just the currently committed TEB
        // StackLimit, before the assembly walks Windows stack guard pages.
        MEMORY_BASIC_INFORMATION stack{}; unsigned char here;
        const auto address=reinterpret_cast<std::uintptr_t>(&here);
        if (!VirtualQuery(&here,&stack,sizeof(stack)) || !stack.AllocationBase ||
            address<reinterpret_cast<std::uintptr_t>(stack.AllocationBase) ||
            address-reinterpret_cast<std::uintptr_t>(stack.AllocationBase)<GuestStackBytes+StackScratchBytes+65536) {
            result.status=-12; result.hostError=ERROR_NOT_ENOUGH_MEMORY; return result;
        }
        Session session(devices,backend);
        session.memory.ModuleHandler(reinterpret_cast<void*>(&MocoNativeDispatchEntry),&session.dispatchRouter);
        Registration registration;
        std::uint64_t entry=0;
        result=PrepareNativeImage(session,registration,entry,bytes,size,sites,count,arguments);
        if (result.status) return result;
        registration.registered=RtlAddFunctionTable(registration.functions.data(),
            static_cast<DWORD>(registration.functions.size()),reinterpret_cast<std::uintptr_t>(session.region.Base()))!=FALSE;
        if (!registration.registered) { result.status=-5; return result; }
        if (!session.mainStack.Allocate(GuestStackBytes+4096) || !session.mainStack.Protect(0,4096,NativeRegion::Access::None)) { result.status=-12; return result; }
        session.state.mainLimit=reinterpret_cast<std::uintptr_t>(session.mainStack.Base())+4096;
        session.state.mainBase=session.state.mainLimit+GuestStackBytes;
        if(!session.dispatchStack.Allocate(256*1024+4096)||!session.dispatchStack.Protect(0,4096,NativeRegion::Access::None)){result.status=-12;return result;}
        session.state.dispatchTop=reinterpret_cast<std::uintptr_t>(session.dispatchStack.Base())+session.dispatchStack.Size();session.state.dispatchFunction=reinterpret_cast<std::uintptr_t>(&GuestHandler);
        session.normalBase=session.state.mainBase;session.normalLimit=session.state.mainLimit;
        session.state.guestBase=session.state.mainBase; session.state.guestLimit=session.state.mainLimit;
        FsRestore restore{session};
        return RunScheduled(session,entry,registration);
    } catch (const std::bad_alloc&) { result.status=-12; return result; }
#else
    (void)bytes; (void)size; (void)sites; (void)count; (void)devices; (void)backend; (void)arguments;
    return result;
#endif
}
#if defined(_M_X64)
namespace {
struct NativeWorkerJob {
    const void* bytes; std::size_t size; const std::uint64_t* sites; std::size_t count;
    UserDevices& devices; UserSyscallBackend* backend; const NativeElfArguments* arguments;
    NativeElfResult result;
};
DWORD WINAPI NativeWorkerStart(void* parameter) {
    auto& job=*static_cast<NativeWorkerJob*>(parameter);
    try { job.result=RunNativeWorkerImage(job.bytes,job.size,job.sites,job.count,job.devices,job.backend,job.arguments); }
    catch (...) { job.result.status=-5; job.result.hostError=ERROR_UNHANDLED_EXCEPTION; }
    return 0;
}
}
#endif
NativeElfResult RunTrustedStaticElf(const void* bytes,std::size_t size,const std::uint64_t* sites,
    std::size_t count,UserDevices& devices,UserSyscallBackend* backend,const NativeElfArguments* arguments)
{
#if defined(_M_X64)
    NativeWorkerJob job{bytes,size,sites,count,devices,backend,arguments,{}};
    const bool callerFsEnabled=NativeFsAvailable();
    const auto callerFs=callerFsEnabled ? MocoNativeReadFsBase() : 0;
    // A dedicated Windows scheduler worker owns the committed guest stacks.
    // Its separate reservation does not depend on a UWP thread-pool stack.
    const auto thread=CreateThread(nullptr,16*1024*1024,NativeWorkerStart,&job,STACK_SIZE_PARAM_IS_A_RESERVATION,nullptr);
    if (!thread) {
        job.result.status=-12; job.result.hostError=GetLastError();
        if (callerFsEnabled) MocoNativeWriteFsBase(callerFs);
        return job.result;
    }
    // The handle is private and remains valid until the worker and its FLS/LKL
    // task cleanup have completed. No caller-owned input can outlive this join.
    while (WaitForSingleObjectEx(thread,INFINITE,FALSE)!=WAIT_OBJECT_0) Sleep(1);
    CloseHandle(thread);
    if (callerFsEnabled) MocoNativeWriteFsBase(callerFs);
    return job.result;
#else
    return RunNativeWorkerImage(bytes,size,sites,count,devices,backend,arguments);
#endif
}
} }
