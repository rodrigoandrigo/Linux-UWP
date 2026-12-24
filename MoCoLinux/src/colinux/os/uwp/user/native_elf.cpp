#include "native_task_limits.h"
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
#include <windows.h>
#include <algorithm>
#include <cstring>
#include <new>

namespace moco { namespace uwp {
#if defined(_M_X64)
namespace {
constexpr std::uint64_t GuestStackBytes=8*1024*1024;
constexpr std::uint64_t StackScratchBytes=64*1024;
struct NativeState {
    std::uint64_t savedStack = 0, argv0 = 0, initialStack = 0, initialWords = 0, wordCount = 0;
    CONTEXT* resumeContext = nullptr;
    const unsigned char* resumeBytes = nullptr;
    std::uint64_t resumeLow = 0, resumeSize = 0, resumeFs = 0, fsEnabled = 0, resumeError = 0;
    std::uint64_t stackBytes=GuestStackBytes;
    std::uint64_t hostBase=0,hostLimit=0,guestBase=0,guestLimit=0;
    std::uint64_t mainBase=0,mainLimit=0;
};
static_assert(offsetof(NativeState, initialWords) == 24 && offsetof(NativeState, wordCount) == 32,
    "Native entry assembly layout");
static_assert(offsetof(NativeState, resumeContext) == 40 && offsetof(NativeState, resumeError) == 88,
    "Native resume assembly layout");
static_assert(offsetof(NativeState,stackBytes)==96 && GuestStackBytes%4096==0,"Native stack assembly layout");
static_assert(offsetof(NativeState,hostBase)==104 && offsetof(NativeState,guestBase)==120 && offsetof(NativeState,mainBase)==136,"Native guest stack/TEB layout");
extern "C" void MocoNativeEnter(std::uint64_t entry, NativeState* state);
extern "C" void MocoNativeLeave();
extern "C" std::uint64_t MocoNativeReadFsBase();
extern "C" void MocoNativeWriteFsBase(std::uint64_t);
class NativeCopySpace final : public UserAddressSpace {
public:
    NativeCopySpace(NativeImageRegion& region, NativeState& state) : region_(region), state_(state) {}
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
    NativeMappings mappings_;
};
struct Session {
    Session(UserDevices& devices, UserSyscallBackend* services) : memory(region, state), syscalls(memory, &devices, services), backend(services),
        process(services && services->ProcessState() ? services->ProcessState() : &localProcess) {}
    NativeState state;
    NativeImageRegion region;
    NativeRegion mainStack;
    NativeCopySpace memory;
    UserSyscalls syscalls;
    UserSyscallBackend* backend;
    NativeProcessState localProcess;
    NativeProcessState* process;
    struct SignalFrame { CONTEXT context; std::uint64_t mask; };
    std::array<SignalFrame, 8> signalFrames{};
    std::size_t signalDepth = 0;
    std::uint64_t signalThunk = 0;
    std::uint64_t tlsThunk = 0, tlsData = 0;
    std::uint64_t fsRepairHash=0, fsRepairTick=0;
    unsigned fsRepairRepeats=0;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> executable;
    std::vector<std::uint64_t> sites;
    std::map<std::uint64_t,SoftwareFsInstruction> fsSites;
    NativeElfResult result;
    bool fsEnabled = RuntimeUsesNativeFs();
    std::uint64_t hostFs = fsEnabled ? MocoNativeReadFsBase() : 0, guestFs = 0;
    CONTEXT continuation{};

    bool yielded = false, exitGroup=false, grouped=false;
    unsigned request = 0;
    std::uint64_t signalCall=0, suspendMask=0, clearedTid=0;
    bool waitMaskActive=false;
    std::uint64_t waitMask=0;
    std::int32_t waitPid = -1;
    std::uint64_t waitStatus = 0, waitOptions = 0, waitUsage = 0;
    bool peers = false;
};
bool DeliverSignal(Session& session, CONTEXT& context)
{
    auto& process = *session.process;
    while (const auto ready = process.AllPending() & ~process.mask) {
        unsigned signal = 1;
        if (ready&NativeProcessState::Bit(9)) signal=9;
        else while (!(ready & NativeProcessState::Bit(signal))) ++signal;
        process.ConsumeSignal(NativeProcessState::Bit(signal));
        const auto action = process.Actions()[signal-1];
        if (action.handler == 1 || (!action.handler && NativeProcessState::IgnoredDefault(signal))) continue;
        bool valid = action.handler > 1 && session.signalDepth < session.signalFrames.size();
        auto code = [&](std::uint64_t address) {
            for (const auto& range : session.executable) if (address >= range.first && address < range.second) return true;
            return false;
        };
        valid = valid && (code(action.handler) || session.memory.ModuleCode(action.handler)) && (code(action.restorer) || session.memory.ModuleCode(action.restorer));
        if (!valid) {
            session.result.status = 0; session.result.terminationSignal = action.handler > 1 ? 11 : signal;
            session.result.exitCode = 128 + session.result.terminationSignal; return false;
        }
        auto& frame = session.signalFrames[session.signalDepth++]; frame.context = context; frame.mask = process.mask;
        process.mask |= action.mask;
        if (!(action.flags & 0x40000000)) process.mask |= NativeProcessState::Bit(signal);
        process.mask = NativeProcessState::Blockable(process.mask);
        if (action.flags & 0x80000000) process.Actions()[signal-1] = {};
        // The trampoline writes below guest RSP only after Windows dispatch has
        // returned: writing there inside this handler would overwrite host frames.
        context.Rip = session.signalThunk; context.Rax = action.restorer; context.Rcx = action.handler;
        context.Rdi = signal; context.Rsi = 0; context.Rdx = 0; context.EFlags &= ~0x400u;
        return true;
    }
    return true;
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
        if (session.signalDepth>depth) session.signalFrames[depth].mask=mask;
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
    const auto base=reinterpret_cast<std::uintptr_t>(session.region.Base());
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
    if (!session.region.Write(static_cast<std::size_t>(session.tlsData-base),resume,sizeof(resume))) return false;
    context.Rip=session.tlsThunk;
    ++session.result.tlsRecoveries;
    return true;
}
EXCEPTION_DISPOSITION GuestHandler(EXCEPTION_RECORD* exception, void*, CONTEXT* context,
    DISPATCHER_CONTEXT* dispatcher)
{
    Session* session;
    std::memcpy(&session, dispatcher->HandlerData, sizeof(session));
    const auto observedFs=session && session->fsEnabled ? MocoNativeReadFsBase() : 0;
    if (session && session->fsEnabled) MocoNativeWriteFsBase(session->hostFs);
    if (!session || !session->state.savedStack || (exception->ExceptionFlags & EXCEPTION_UNWINDING))
        return ExceptionContinueSearch;
    EXCEPTION_RECORD softwareFault{};
    if(!session->fsEnabled && exception->ExceptionCode==EXCEPTION_ILLEGAL_INSTRUCTION) {
        SoftwareFsInstruction instruction;const auto found=session->fsSites.find(context->Rip);
        const bool profiled=found!=session->fsSites.end() || session->memory.ModuleFs(context->Rip,instruction);
        if(profiled) {
            if(found!=session->fsSites.end()) instruction=found->second;
            std::uint64_t address=0;
            if(ExecuteSoftwareFs(instruction,*context,session->guestFs,session->memory,address)) {
                ++session->result.softwareTlsInstructions;return ExceptionContinueExecution;
            }
            softwareFault=*exception;softwareFault.ExceptionCode=EXCEPTION_ACCESS_VIOLATION;
            softwareFault.NumberParameters=2;softwareFault.ExceptionInformation[0]=instruction.memoryDestination && instruction.operation!=SoftwareFsInstruction::Compare && instruction.operation!=SoftwareFsInstruction::Test?1:0;
            softwareFault.ExceptionInformation[1]=address;exception=&softwareFault;
        }
    }
    if (exception->ExceptionCode == EXCEPTION_ILLEGAL_INSTRUCTION &&
        (std::binary_search(session->sites.begin(), session->sites.end(), context->Rip) || session->memory.ModuleSite(context->Rip))) {
        ++session->result.syscallCount;
        if (context->Rax==62 || context->Rax==200 || context->Rax==234) {
            const auto target=static_cast<std::int32_t>(context->Rdi);
            const auto self=static_cast<std::int32_t>(session->process->pid);
            const bool local=target==self && (context->Rax!=234 || static_cast<std::int32_t>(context->Rsi)==self);
            if (!local || session->grouped) {
                session->signalCall=context->Rax;
                PauseGuest(*session,*context,0x102,true); return ExceptionContinueExecution;
            }
        }
        if (context->Rax==109 || context->Rax==111 || context->Rax==112 || context->Rax==121 || context->Rax==124) {
            session->signalCall=context->Rax;
            PauseGuest(*session,*context,0x103,true); return ExceptionContinueExecution;
        }
        if (context->Rax == 202 || context->Rax == 24 || context->Rax == 56 || context->Rax == 57 || context->Rax == 61 || context->Rax==435) {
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
            if (context->Rax == 15) { // rt_sigreturn from the declared ELF restorer gate
                if (session->signalDepth) {
                    const auto& saved = session->signalFrames[--session->signalDepth];
                    *context = saved.context; session->process->mask = saved.mask;
                    if (DeliverSignal(*session, *context)) {
                        if (session->fsEnabled) MocoNativeWriteFsBase(session->guestFs);
                        return ExceptionContinueExecution;
                    }
                } else {
                    session->result.status = 0; session->result.terminationSignal = 11; session->result.exitCode = 139;
                }
                LeaveGuest(*session, *context); return ExceptionContinueExecution;
            }
            X64SyscallFrame frame;
            frame.rax = context->Rax; frame.rdi = context->Rdi; frame.rsi = context->Rsi;
            frame.rdx = context->Rdx; frame.r10 = context->R10; frame.r8 = context->R8; frame.r9 = context->R9;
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
            else if (frame.rax==59 && (session->grouped || session->process->pid!=session->process->ProcessId())) frame.rax=static_cast<std::uint64_t>(-95LL);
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
                if(boundary || (session->backend && session->backend->LifecycleReady())) { PauseGuest(*session,*context,0x104,false); return ExceptionContinueExecution; }
                if (!DeliverWaitSignal(*session, *context,frame.rax==static_cast<std::uint64_t>(-4LL))) { LeaveGuest(*session, *context); return ExceptionContinueExecution; }
                if (session->fsEnabled) MocoNativeWriteFsBase(session->guestFs);
                return ExceptionContinueExecution;
            }
        }
    } else {
        if (RecoverLostFs(*session,*exception,*context,observedFs)) return ExceptionContinueExecution;
        session->result.faultCode = exception->ExceptionCode;
        session->result.faultInstruction = context->Rip;
        session->result.faultExpectedFs=session->guestFs; session->result.faultObservedFs=observedFs;
        if (exception->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && exception->NumberParameters >= 2)
            session->result.faultAddress = exception->ExceptionInformation[1];
        const unsigned signal = exception->ExceptionCode == EXCEPTION_ACCESS_VIOLATION ?
            (session->memory.FileBusAddress(session->result.faultAddress) ? 7u : 11u) :
            (exception->ExceptionCode == EXCEPTION_ILLEGAL_INSTRUCTION ? 4u : 0u);
        if (signal && session->process->Actions()[signal-1].handler > 1 && !(session->process->mask & NativeProcessState::Bit(signal))) {
            session->process->pending |= NativeProcessState::Bit(signal);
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
};
std::shared_ptr<NativeProgram> CaptureProgram(Session& session, Registration& registration, std::uint64_t entry)
{
    auto program=std::make_shared<NativeProgram>();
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
    NativeRegion::Image image;
    NativeMappings::Image mappings;
    std::uint64_t stackLow=0;
    std::vector<unsigned char> stack;
};
struct NativeTask {
    std::shared_ptr<NativeProgram> program;
    bool start=false;
    std::unique_ptr<UserSyscallBackend> owned;
    UserSyscallBackend* backend = nullptr;
    std::uint32_t pid = 0, parent = 0, waitCode = 0;
    bool zombie = false, waiting = false, noHang = false, ioBlocked = false, suspended = false;
    std::uint64_t suspendMask=0,waitMask=0;
    bool waitMaskActive=false;
    std::int32_t waitPid = -1;
    std::uint32_t waitGroup=0;
    NativeProcessState identity;
    FutexWait futex;
    std::uint64_t waitStatus = 0;
    CONTEXT context{};
    std::shared_ptr<NativeVm> vm=std::make_shared<NativeVm>();
    std::uint64_t stackBase=0,stackLimit=0;
    std::uint64_t fs = 0;
    std::array<Session::SignalFrame,8> signals{};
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
    if (number==57) return 0;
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
    if ((request.flags&0x800) && !(request.flags&0x100)) return -22; // SIGHAND requires VM
    if ((request.flags&0x10000) && ((request.flags&0x900)!=0x900)) return -22; // THREAD requires VM|SIGHAND
    const bool thread=(request.flags&0x10000)!=0;
    constexpr std::uint64_t supported=0x00080000|0x00100000|0x00200000|0x01000000|0x600;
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
NativeElfResult RunScheduled(Session& session, std::uint64_t entry, Registration& registration)
{
    diagnostics::Emit("executor","task_limit="+std::to_string(NativeTaskLimit)+"; fork_snapshot_budget="+std::to_string(NativeSnapshotBudget)+"; scheduling=cooperative");
    std::array<std::unique_ptr<NativeTask>,NativeTaskLimit> tasks;
    tasks[0]=std::make_unique<NativeTask>();
    tasks[0]->backend=session.backend; tasks[0]->pid=session.process->pid;
    tasks[0]->identity=*session.process;
    tasks[0]->vm->id=session.process->ProcessId();
    tasks[0]->vm->stackLow=session.state.mainBase;
    tasks[0]->stackBase=session.state.mainBase; tasks[0]->stackLimit=session.state.mainLimit;
    const auto rootVm=tasks[0]->vm;
    auto processOf=[](NativeTask& task) -> NativeProcessState& {
        auto state=task.backend ? task.backend->ProcessState() : nullptr;
        return state ? *state : task.identity;
    };
    tasks[0]->program=CaptureProgram(session,registration,entry);
    auto activeProgram=tasks[0]->program;
    std::size_t current=0;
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
        task.context=session.continuation;
        task.waitMaskActive=session.waitMaskActive; task.waitMask=session.waitMask;
        task.fs=session.guestFs; task.signals=session.signalFrames; task.depth=session.signalDepth;
        if (task.context.Rsp>=session.state.mainLimit && task.context.Rsp<=session.state.mainBase)
            task.vm->stackLow=task.context.Rsp;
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
        session.sites=task.program->sites;session.fsSites=task.program->fsSites; session.executable=task.program->executable; session.signalThunk=task.program->signalThunk;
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
        session.state.guestBase=task.stackBase; session.state.guestLimit=task.stackLimit;
        return true;
    };
    auto statusOut = [&](NativeTask&, std::uint64_t address, std::uint32_t status) {
        if (!address) return true;
        return session.memory.CopyOut(address,&status,sizeof(status));
    };
    auto wait = [&](NativeTask& task) {
        bool found=false;
        for (std::size_t i=1;i<tasks.size();++i) if (tasks[i] && tasks[i]->parent==task.pid && tasks[i]->pid==tasks[i]->vm->id &&
            (task.waitPid==-1 || task.waitPid==static_cast<std::int32_t>(tasks[i]->pid) ||
             (task.waitPid<=0 && processOf(*tasks[i]).groupId==task.waitGroup))) {
            found=true;
            if (!tasks[i]->zombie) continue;
            if (!statusOut(task,task.waitStatus,tasks[i]->waitCode)) task.context.Rax=static_cast<std::uint64_t>(-14LL);
            else { task.context.Rax=tasks[i]->pid; tasks[i].reset(); }
            task.waiting=false; return;
        }
        if (!found) { task.context.Rax=static_cast<std::uint64_t>(-10LL); task.waiting=false; }
        else if (task.noHang) { task.context.Rax=0; task.waiting=false; }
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
    bool resume=false, terminated=false;
    for (;;) {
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
            if (session.fsEnabled) MocoNativeWriteFsBase(session.guestFs);
            MocoNativeEnter(tasks[current]->program->entry,&session.state);
            const auto tib=reinterpret_cast<NT_TIB*>(NtCurrentTeb());
            if (reinterpret_cast<std::uintptr_t>(tib->StackBase)!=session.state.hostBase || reinterpret_cast<std::uintptr_t>(tib->StackLimit)!=session.state.hostLimit) {
                session.result.status=-5; session.result.hostError=ERROR_BAD_STACK; break;
            }
            if (session.state.resumeError) { session.result.status=-14; break; }
            if (resume) ++session.result.resumeCount;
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
            if(wholeGroup || !remaining) {
                if(vm==rootVm) break;
                NativeTask* leader=nullptr;
                for(auto& peer:tasks) if(peer && peer->vm==vm && peer->pid==vm->id) leader=peer.get();
                if(!leader) { session.result.status=-5; break; }
                const auto parentPid=leader->parent;
                leader->identity=processOf(*leader);
                for(auto& peer:tasks) if(peer && peer->vm==vm) {
                    if(peer->backend) peer->backend->CancelIo();
                    peer->zombie=true; peer->owned.reset(); peer->backend=nullptr;
                }
                leader->waitCode=code;
                bool autoReap=false;
                for(auto& peer:tasks) if(peer && peer->pid==parentPid && peer->backend) {
                    auto& parent=processOf(*peer);
                    autoReap=parent.Actions()[16].handler==1 || (parent.Actions()[16].flags&2)!=0;
                    if(parent.Actions()[16].handler!=1)parent.QueueSignal(17,leader->pid,leader->identity.uid,(code&127)?2:1,true,(code&127)?int(code&127):int((code>>8)&255));
                }
                for(auto& peer:tasks) if(peer && peer->vm==vm && (peer.get()!=leader || autoReap)) peer.reset();
                vm->image={}; vm->mappings={}; vm->stack.clear();
            } else {
                ending.identity=processOf(ending);
                if(ending.backend) ending.backend->CancelIo();
                ending.zombie=true; ending.owned.reset(); ending.backend=nullptr;
                if(ending.pid!=vm->id) tasks[current].reset();
            }
            session.result.status=0; session.result.exitCode=0; session.result.terminationSignal=0;
            session.result.faultCode=0; session.result.faultAddress=session.result.faultInstruction=0;
            session.result.faultExpectedFs=session.result.faultObservedFs=0;
        } else {
            // Preserve the inexpensive single-process yield path.
            if (!session.peers && session.request==24) { resume=true; SwitchToThread(); continue; }
            auto& active=*tasks[current];
            const auto captured=save(active);
            if (captured) { session.result.status=captured; break; }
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
            } else if (session.request==57 || session.request==56 || session.request==435) {
                CloneRequest clone;
                auto decoded=DecodeClone(session.request,active,session,clone);
                if (!decoded && !(clone.flags&0x10000) && (session.grouped || processOf(active).pid!=processOf(active).ProcessId())) decoded=-95;
                std::size_t slot=1;
                while (slot<tasks.size() && tasks[slot]) ++slot;
                if(!decoded && !(clone.flags&0x10000) && !NativeSnapshotFits(snapshotBytes(),vmBytes(*active.vm)))decoded=-11;
                if(!decoded && nextPid>=0x7fffffffU)decoded=-11;
                std::int64_t error=decoded ? decoded : (slot<tasks.size() ? -38 : -11);
                if (!decoded && slot<tasks.size() && active.backend) {
                    try {
                        auto child=std::make_unique<NativeTask>();
                        child->program=active.program;
                        child->context=active.context; child->context.Rax=0;
                        child->vm=(clone.flags&0x10000) ? active.vm : std::make_shared<NativeVm>(*active.vm);
                        child->stackBase=active.stackBase; child->stackLimit=active.stackLimit;
                        if (!(clone.flags&0x10000)) child->vm->id=nextPid;
                        else { child->context.Rsp=clone.stack; child->stackBase=clone.stackBase; child->stackLimit=clone.stackLimit; }
                        child->fs=active.fs; child->signals=active.signals; child->depth=active.depth;
                        if (clone.flags&0x10000) { child->signals={}; child->depth=0; }
                        child->owned=active.backend->CloneProcess(nextPid,error,clone.flags&0x10600);
                        if (child->owned) {
                            child->backend=child->owned.get(); child->pid=nextPid; child->parent=active.pid;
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
                            if (!session.region.Capture(image)) error=-12;
                            else if (!(error=active.backend->CommitExec())) {
                                active.program=std::move(program); active.vm->image=std::move(image); active.vm->mappings={}; active.vm->stack.clear(); active.vm->stackLow=session.state.mainBase;
                                active.stackBase=session.state.mainBase; active.stackLimit=session.state.mainLimit;
                                active.fs=0; active.depth=0; active.signals={}; active.start=true;
                                session.process->OnExec();
                                session.result.faultCode=0; session.result.faultInstruction=session.result.faultAddress=0;
                                session.result.faultExpectedFs=session.result.faultObservedFs=0;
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
                    else { caller.sessionLeader=true; caller.sessionId=caller.groupId=caller.pid; error=caller.pid; }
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
            } else if (session.request==0x102) {
                const auto target=static_cast<std::int32_t>(active.context.Rdi);
                const auto signal=static_cast<std::uint32_t>(session.signalCall==234 ? active.context.Rdx : active.context.Rsi);
                std::int64_t error=signal>64 ? -22 : -3;
                if (signal<=64) {
                    std::array<std::uint32_t,NativeTaskLimit> delivered{}; std::size_t deliveredCount=0;
                    for (auto& task : tasks) if (task) {
                        auto& process=processOf(*task);
                        const bool directed=session.signalCall!=62;
                        const bool match=directed ? task->pid==static_cast<std::uint32_t>(target) &&
                            (session.signalCall!=234 || process.ProcessId()==static_cast<std::uint32_t>(active.context.Rdi)) :
                            target>0 ? process.ProcessId()==static_cast<std::uint32_t>(target) :
                            (target==0 ? process.groupId==processOf(active).groupId :
                             target==-1 ? process.ProcessId()!=processOf(active).ProcessId() : process.groupId==static_cast<std::uint64_t>(-std::int64_t(target)));
                        // tgkill arguments are TGID, TID, signal.
                        const bool tgMatch=session.signalCall==234 && task->pid==static_cast<std::uint32_t>(active.context.Rsi) && process.ProcessId()==static_cast<std::uint32_t>(target);
                        if (!(session.signalCall==234 ? tgMatch : match)) continue;
                        if(task->zombie) { if(!directed) error=0; continue; }
                        if (signal>=32 || (signal>=18 && signal<=22)) error=-95;
                        else {
                            error=0;
                            if(!directed) {
                                if(std::find(delivered.begin(),delivered.begin()+deliveredCount,process.ProcessId())!=delivered.begin()+deliveredCount) continue;
                                if(process.groupPending) {
                                    delivered[deliveredCount++]=process.ProcessId();
                                    if(signal && (process.Actions()[signal-1].handler!=1 || (process.mask&NativeProcessState::Bit(signal)))) process.QueueSignal(signal,processOf(active).ProcessId(),processOf(active).uid,0,true);
                                    continue;
                                }
                                bool eligible=false;
                                if(signal && (process.mask&NativeProcessState::Bit(signal))) for(const auto& peer:tasks)
                                    if(peer && !peer->zombie && peer->vm==task->vm && !(processOf(*peer).mask&NativeProcessState::Bit(signal))) eligible=true;
                                if(eligible) continue;
                                delivered[deliveredCount++]=process.ProcessId();
                            }
                            if (signal && !task->zombie && (process.Actions()[signal-1].handler!=1 || (process.mask&NativeProcessState::Bit(signal)))) process.QueueSignal(signal,processOf(active).ProcessId(),processOf(active).uid,session.signalCall==62?0:-6);
                        }
                    }
                }
                active.context.Rax=static_cast<std::uint64_t>(error);
            } else if (session.request==61) {
                active.waitPid=session.waitPid; active.waitStatus=session.waitStatus;
                active.waitGroup=active.waitPid==0 ? processOf(active).groupId : static_cast<std::uint32_t>(-std::int64_t(active.waitPid));
                if (active.waitPid==INT32_MIN) active.context.Rax=static_cast<std::uint64_t>(-3LL);
                else if (session.waitUsage || (session.waitOptions&~1ULL))
                    active.context.Rax=static_cast<std::uint64_t>(-95LL);
                else {
                    active.waiting=true; active.noHang=(session.waitOptions&1)!=0;
                }
            }
        }
        bool selected=false, blocked=false;
        do {
        blocked=false;
        for (std::size_t step=1;step<=tasks.size();++step) {
            const auto candidate=(current+step)%tasks.size();
            if (!tasks[candidate] || tasks[candidate]->zombie) continue;
            auto& task=*tasks[candidate];
            const auto process=task.backend ? task.backend->ProcessState() : nullptr;
            const auto signal=process ? PendingDelivery(*process) : 0;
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
            if (task.suspended && !signal) { blocked=true; continue; }
            if (task.ioBlocked && !signal && !ioReady) { blocked=true; continue; }
            if (!load(task)) { session.result.status=-5; return session.result; }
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
                if (session.signalDepth>depth) session.signalFrames[depth].mask=task.suspendMask;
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
    if (!syscallSites || !siteCount || siteCount > 2048) { result.status = -22; return result; }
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
        auto sessionPointer = &session;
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
        words.insert(words.end(), {6, 4096, 7, args.auxBase, 9, args.auxEntry ? args.auxEntry : staged.entry, 11,0,12,0,13,0,14,0,23,0,0,0});
        if (!session.region.Write(metaOffset + 8192, words.data(), words.size() * sizeof(words[0]))) { result.status = -14; return result; }
        session.state.initialWords = metadata + 8192;
        session.state.wordCount = words.size();
        // Handler thunk is in the same registered image (32-bit RVA), while the
        // static C++ language handler may live anywhere in the host address space.
        unsigned char thunk[12] = {0x48, 0xb8, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xe0};
        const auto handler = reinterpret_cast<std::uintptr_t>(&GuestHandler);
        std::memcpy(thunk + 2, &handler, 8);
        if (!session.region.Write(metaOffset + 4096, thunk, sizeof(thunk))) { result.status = -14; return result; }
        const unsigned char signalLaunch[] = {0x48,0x81,0xec,0x80,0,0,0, 0x48,0x83,0xe4,0xf0,
            0x48,0x83,0xec,8, 0x48,0x89,0x04,0x24, 0xff,0xe1};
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
        session.memory.ModuleHandler(reinterpret_cast<void*>(&GuestHandler),&session);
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
