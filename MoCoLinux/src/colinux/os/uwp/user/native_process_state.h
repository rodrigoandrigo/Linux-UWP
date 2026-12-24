/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include "user_syscalls.h"
#include <array>
#include <memory>
#include <atomic>
namespace moco { namespace uwp {
// Cooperative process identity/signal state, retained across exec.
// It is not a Windows PID or an LKL host-task signal table.
struct NativeProcessState {
    struct Action { std::uint64_t handler = 0, flags = 0, restorer = 0, mask = 0; };
    static_assert(sizeof(Action) == 32, "Linux x86-64 kernel sigaction ABI");
    std::array<Action, 64> actions{};
    std::shared_ptr<std::array<Action,64>> sharedActions;
    std::shared_ptr<std::uint64_t> groupPending;
    struct SignalInfo {std::uint32_t pid=0,uid=0;std::int32_t code=0,status=0;};
    std::array<SignalInfo,64> signalInfo{};
    std::shared_ptr<std::array<SignalInfo,64>> groupSignalInfo;
    std::uint32_t uid=0;
    auto& Actions() { return sharedActions ? *sharedActions : actions; }
    const auto& Actions() const { return sharedActions ? *sharedActions : actions; }
    std::uint32_t tgid=0;
    std::uint32_t ProcessId() const { return tgid ? tgid : pid; }
    std::uint64_t AllPending() const { return pending | (groupPending ? *groupPending : 0); }
    void ConsumeSignal(std::uint64_t bit) { if(pending&bit) pending&=~bit; else if(groupPending) *groupPending&=~bit; }
    void QueueSignal(unsigned signal,std::uint32_t sender,std::uint32_t senderUid,std::int32_t code,bool group=false,std::int32_t status=0) {
        if(!signal || signal>64)return;
        auto& queue=group && groupPending?*groupPending:pending;
        auto& info=group && groupSignalInfo?*groupSignalInfo:signalInfo;
        const auto bit=Bit(signal);if(!(queue&bit))info[signal-1]={sender,senderUid,code,status};queue|=bit;
    }
    SignalInfo PendingInfo(unsigned signal) const {
        return (pending&Bit(signal)) || !groupSignalInfo?signalInfo[signal-1]:(*groupSignalInfo)[signal-1];
    }
    std::uint64_t mask = 0, pending = 0, clearTid = 0;
    std::uint32_t pid = 1000;
    std::uint32_t parentPid = 0, groupId=1000, sessionId=1000;
    bool sessionLeader=true, execed=false;
    std::shared_ptr<bool> membarrierRegistered=std::make_shared<bool>(false);
    static std::uint64_t Bit(unsigned signal) { return std::uint64_t(1) << (signal - 1); }
    static std::uint64_t Blockable(std::uint64_t value) { return value & ~Bit(9) & ~Bit(19); }
    static bool IgnoredDefault(unsigned signal) { return signal == 17 || signal == 23 || signal == 28; }
    void OnExec() {
        *membarrierRegistered=false;
        execed=true;
        for (auto& action : Actions()) if (action.handler != 1) action = {};
        clearTid = 0;
    }
    bool Invoke(const X64SyscallFrame& frame, UserAddressSpace& memory, std::int64_t& result) {
        if(frame.rax==324) {
            result=-22;
            if(frame.rsi) return true;
            if(frame.rdi==0) result=24;
            else if(frame.rdi==16) { *membarrierRegistered=true; result=0; }
            else if(frame.rdi==8) {
                if(!*membarrierRegistered) result=-1;
                else { std::atomic_thread_fence(std::memory_order_seq_cst); result=0; }
            }
            return true;
        }
        if (frame.rax == 39 || frame.rax == 186 || frame.rax == 218 || frame.rax == 110) {
            if (frame.rax == 218) clearTid = frame.rdi;
            result = frame.rax == 110 ? parentPid : frame.rax == 39 ? ProcessId() : pid; return true;
        }
        if (frame.rax == 13) {
            const auto signal = static_cast<std::uint32_t>(frame.rdi);
            if (!signal || signal > 64 || frame.r10 != 8 || (frame.rsi && (signal == 9 || signal == 19))) { result = -22; return true; }
            Action action;
            if (frame.rsi && !memory.CopyIn(&action, frame.rsi, sizeof(action))) { result = -14; return true; }
            action.flags = static_cast<std::uint32_t>(action.flags); // libc may sign-extend SA_RESETHAND
            // Simple native handlers only: SIGINFO/altstack/realtime queues follow later.
            if (frame.rsi && (action.flags & ~0xd4000003ULL)) { result = -95; return true; }
            if (frame.rsi && action.handler > 1 && (!(action.flags & 0x04000000) || !action.restorer)) { result = -95; return true; }
            if (frame.rdx && !memory.CopyOut(frame.rdx, &Actions()[signal-1], sizeof(Action))) { result = -14; return true; }
            if (frame.rsi) {
                action.mask = Blockable(action.mask); Actions()[signal-1] = action;
                if (action.handler == 1 || (!action.handler && IgnoredDefault(signal))) {
                    pending &= ~Bit(signal); if(groupPending) *groupPending&=~Bit(signal);
                }
            }
            result = 0; return true;
        }
        if (frame.rax == 14) {
            if (frame.r10 != 8) { result = -22; return true; }
            std::uint64_t next = 0;
            if (frame.rsi && !memory.CopyIn(&next, frame.rsi, sizeof(next))) { result = -14; return true; }
            const auto how = static_cast<std::uint32_t>(frame.rdi);
            if (frame.rsi && how > 2) { result = -22; return true; }
            if (frame.rdx && !memory.CopyOut(frame.rdx, &mask, sizeof(mask))) { result = -14; return true; }
            if (frame.rsi) mask = Blockable(how == 0 ? mask | next : (how == 1 ? mask & ~next : next));
            result = 0; return true;
        }
        if (frame.rax == 127) {
            const auto value = AllPending() & mask;
            result = frame.rsi != 8 ? -22 : (memory.CopyOut(frame.rdi, &value, sizeof(value)) ? 0 : -14);
            return true;
        }
        if (frame.rax == 62 || frame.rax == 200 || frame.rax == 234) {
            const auto target = static_cast<std::int32_t>(frame.rdi);
            const auto signal = static_cast<std::uint32_t>(frame.rax == 234 ? frame.rdx : frame.rsi);
            if (signal > 64) { result = -22; return true; }
            if ((target != static_cast<std::int32_t>(pid) && !(frame.rax == 62 && target == 0)) ||
                (frame.rax == 234 && static_cast<std::uint32_t>(frame.rsi) != pid)) { result = -3; return true; }
            if (signal >= 32 || (signal >= 18 && signal <= 22)) { result = -95; return true; }
            if (signal && (Actions()[signal-1].handler != 1 || (mask & Bit(signal)))) {
                QueueSignal(signal,ProcessId(),uid,frame.rax==62?0:-6,frame.rax==62);
            }
            result = 0; return true;
        }
        return false;
    }
};
} }
