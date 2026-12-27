/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include "user_mmu.h"
#include "native_proc_types.h"
#include <vector>

namespace moco { namespace uwp {
class UserDevices;
struct NativeProcessState;
struct NativeElfArguments;
// Explicit cooperative entry. Does NOT intercept the CPU's SYSCALL instruction.
// A future guest trampoline must save/restore native context and call this API.
struct X64SyscallFrame {
    std::uint64_t rax = 0, rdi = 0, rsi = 0, rdx = 0, r10 = 0, r8 = 0, r9 = 0;
};
class UserSyscallBackend {
public:
    virtual ~UserSyscallBackend() = default;
    virtual bool ExecPending() const { return false; }
    virtual bool TakeExecImage(std::vector<unsigned char>&, std::vector<std::uint64_t>&, NativeElfArguments&) { return false; }
    virtual std::int64_t CommitExec() { return 0; }
    // A worker exec keeps the process leader backend, including a borrowed
    // host owner. Equal non-null kinds authorize a noexcept state takeover.
    virtual const void* ExecBackendKind() const {return nullptr;}
    virtual void AdoptExec(UserSyscallBackend&) noexcept {}
    virtual NativeProcessState* ProcessState() { return nullptr; }
    virtual std::shared_ptr<const NativeProcFiles> ProcFiles(bool) {return nullptr;}
    virtual std::shared_ptr<UserMappedFile> PinProcFile(const std::string&) {return nullptr;}
    virtual void SetCooperative(bool) {}
    virtual bool LifecycleReady() const {return false;}
    virtual void ServiceLifecycle(UserAddressSpace&) {}
    virtual bool IoPending() const { return false; }
    virtual std::int64_t ReadClock(std::int32_t,std::int64_t&,std::int64_t&) { return -95; }
    virtual bool IoReady() { return true; }
    virtual void CancelIo() {}
    virtual std::int64_t InterruptIo(const X64SyscallFrame&,UserAddressSpace&,bool& restartable) { restartable=false; CancelIo(); return -4; }
    virtual void ResumeIo() {}
    virtual std::unique_ptr<UserSyscallBackend> CloneProcess(std::uint32_t, std::int64_t& error, std::uint64_t=0) { error=-38; return nullptr; }
    virtual bool Invoke(const X64SyscallFrame& frame, UserAddressSpace& memory, std::int64_t& result) = 0;
};
class UserSyscalls final {
public:
    explicit UserSyscalls(UserAddressSpace& memory, UserDevices* devices = nullptr, UserSyscallBackend* backend = nullptr) :
        memory_(memory), devices_(devices), backend_(backend) {}
    // Writes the Linux result/negative errno to RAX; preserves argument registers.
    void Dispatch(X64SyscallFrame& frame) noexcept;
    void SetBackend(UserSyscallBackend* backend) { backend_=backend; }
private:
    std::int64_t Invoke(const X64SyscallFrame& frame);
    UserAddressSpace& memory_;
    UserDevices* devices_;
    UserSyscallBackend* backend_;
};
} }
