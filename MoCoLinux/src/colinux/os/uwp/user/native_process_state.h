/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include "user_syscalls.h"
#include "native_signal_abi.h"
#include <deque>
#include <vector>
#include <array>
#include <memory>
#include <atomic>
#include <string>
namespace moco { namespace uwp {
// Cooperative process identity/signal state, retained across exec.
// It is not a Windows PID or an LKL host-task signal table.
struct NativeProcessState {
    struct Job {bool stopped=false;unsigned stopSignal=0;std::uint32_t event=0;std::uint64_t generation=0,notified=0;};
    std::shared_ptr<Job> job=std::make_shared<Job>();
    struct Terminal {std::uint64_t device=0;std::uint32_t session=0,foreground=0;};
    std::shared_ptr<Terminal> controllingTerminal;
    struct Action { std::uint64_t handler = 0, flags = 0, restorer = 0, mask = 0; };
    static_assert(sizeof(Action) == 32, "Linux x86-64 kernel sigaction ABI");
    std::array<Action, 64> actions{};
    std::shared_ptr<std::array<Action,64>> sharedActions;
    std::shared_ptr<std::uint64_t> groupPending=std::make_shared<std::uint64_t>(0);
    using SignalInfo=NativeSignalInfo;
    struct SignalBudget {std::size_t count=0;};
    static constexpr std::size_t SignalQueueLimit=256;
    struct RealtimeQueue {
        std::shared_ptr<SignalBudget> budget;
        std::deque<NativeSignalEvent> events;
        explicit RealtimeQueue(std::shared_ptr<SignalBudget> b):budget(std::move(b)){}
        ~RealtimeQueue(){budget->count-=events.size();}
        void Clear(unsigned signal=0){for(auto i=events.begin();i!=events.end();)if(!signal||i->signal==signal){i=events.erase(i);--budget->count;}else ++i;}
        std::uint64_t Mask()const {std::uint64_t bits=0;for(const auto& e:events)bits|=std::uint64_t(1)<<(e.signal-1);return bits;}
    };
    std::shared_ptr<SignalBudget> signalBudget=std::make_shared<SignalBudget>();
    std::shared_ptr<RealtimeQueue> realtime=std::make_shared<RealtimeQueue>(signalBudget),groupRealtime=std::make_shared<RealtimeQueue>(signalBudget);
    NativeSignalStack altStack;
    std::uint64_t userStackPointer=0;
    bool OnAltStack(std::uint64_t sp)const {return !(altStack.flags&2)&&sp>=altStack.address&&sp-altStack.address<altStack.size;}
    void ResetSignals(bool thread){pending=0;signalInfo={};realtime=std::make_shared<RealtimeQueue>(signalBudget);if(thread){altStack={};return;}signalBudget=std::make_shared<SignalBudget>();groupPending=std::make_shared<std::uint64_t>(0);groupSignalInfo=std::make_shared<std::array<SignalInfo,64>>();realtime=std::make_shared<RealtimeQueue>(signalBudget);groupRealtime=std::make_shared<RealtimeQueue>(signalBudget);}
    void DiscardSignal(unsigned signal){pending&=~Bit(signal);if(groupPending)*groupPending&=~Bit(signal);realtime->Clear(signal);groupRealtime->Clear(signal);}
    void ClearPending(bool group=false){pending=0;realtime->Clear();if(group){if(groupPending)*groupPending=0;groupRealtime->Clear();}}

    std::array<SignalInfo,64> signalInfo{};
    std::shared_ptr<std::array<SignalInfo,64>> groupSignalInfo=std::make_shared<std::array<SignalInfo,64>>();
    std::uint32_t uid=0;
    std::string comm;
    auto& Actions() { return sharedActions ? *sharedActions : actions; }
    const auto& Actions() const { return sharedActions ? *sharedActions : actions; }
    std::uint32_t tgid=0;
    std::uint32_t ProcessId() const { return tgid ? tgid : pid; }
    std::uint64_t PrivatePending()const{return pending|realtime->Mask();}
    std::uint64_t SharedPending()const{return (groupPending?*groupPending:0)|groupRealtime->Mask();}
    std::uint64_t AllPending() const { return PrivatePending()|SharedPending(); }
    unsigned NextSignal(std::uint64_t allowed=UINT64_MAX)const {if(AllPending()&allowed&Bit(9))return 9;auto ready=PrivatePending()&allowed;if(!ready)ready=SharedPending()&allowed;for(unsigned n=1;n<=64;++n)if(ready&Bit(n))return n;return 0;}
    void ConsumeSignal(std::uint64_t bit) {
        unsigned n=1;while(n<64&&!(bit&Bit(n)))++n;
        if(pending&bit){pending&=~bit;return;}
        if(n<32){if(pending&bit)pending&=~bit;else if(groupPending)*groupPending&=~bit;return;}
        auto& queue=(PrivatePending()&bit)?realtime:groupRealtime;for(auto i=queue->events.begin();i!=queue->events.end();++i)if(i->signal==n){queue->events.erase(i);--queue->budget->count;break;}
    }
    std::int64_t QueueInfo(unsigned signal,SignalInfo info,bool group=false){
        if(!signal||signal>64)return -22;
        if(signal==18){pending&=~(Bit(19)|Bit(20)|Bit(21)|Bit(22));if(groupPending)*groupPending&=~(Bit(19)|Bit(20)|Bit(21)|Bit(22));if(job->stopped){job->stopped=false;job->stopSignal=0;job->event=0xffff;++job->generation;}}
        else if(StopDefault(signal)){pending&=~Bit(18);if(groupPending)*groupPending&=~Bit(18);}
        if(signal>=32){auto& queue=group?groupRealtime:realtime;if(signalBudget->count>=SignalQueueLimit)return -11;try{queue->events.push_back({signal,std::move(info)});++signalBudget->count;}catch(...){return -11;}return 0;}
        auto& queue=group&&groupPending?*groupPending:pending;auto& data=group&&groupSignalInfo?*groupSignalInfo:signalInfo;const auto bit=Bit(signal);if(!(queue&bit))data[signal-1]=std::move(info);queue|=bit;return 0;
    }
    std::int64_t QueueSignal(unsigned signal,std::uint32_t sender,std::uint32_t senderUid,std::int32_t code,bool group=false,std::int32_t status=0){SignalInfo info;info.pid=sender;info.uid=senderUid;info.code=code;info.status=status;return QueueInfo(signal,info,group);}
    SignalInfo PendingInfo(unsigned signal) const {
        const bool directed=(PrivatePending()&Bit(signal))!=0;
        if(signal>=32){const auto& queue=directed?realtime:groupRealtime;for(const auto& e:queue->events)if(e.signal==signal)return e.info;return {};}
        return directed||!groupSignalInfo?signalInfo[signal-1]:(*groupSignalInfo)[signal-1];
    }
    std::vector<NativeSignalEvent> PendingBatch(std::uint64_t allowed,std::size_t limit)const {
        std::vector<NativeSignalEvent> out;
        for(bool group:{false,true})for(unsigned n=1;n<=64&&out.size()<limit;++n)if(allowed&Bit(n)){
            if(n<32){const auto bits=group?(groupPending?*groupPending:0):pending;if(bits&Bit(n))out.push_back({n,group&&groupSignalInfo?(*groupSignalInfo)[n-1]:signalInfo[n-1]});}
            else for(const auto& e:(group?groupRealtime:realtime)->events)if(e.signal==n&&out.size()<limit)out.push_back(e);
        }return out;
    }
    std::uint64_t mask = 0, pending = 0, clearTid = 0;
    std::uint32_t pid = 1000;
    std::uint32_t parentPid = 0, groupId=1000, sessionId=1000;
    bool sessionLeader=true, execed=false;
    std::shared_ptr<bool> membarrierRegistered=std::make_shared<bool>(false);
    static std::uint64_t Bit(unsigned signal) { return std::uint64_t(1) << (signal - 1); }
    static std::uint64_t Blockable(std::uint64_t value) { return value & ~Bit(9) & ~Bit(19); }
    static bool StopDefault(unsigned signal){return signal>=19 && signal<=22;}
    void Stop(unsigned signal){if(!job->stopped){job->stopped=true;job->stopSignal=signal;job->event=(signal<<8)|0x7f;++job->generation;}}
    static bool IgnoredDefault(unsigned signal) { return signal == 17 || signal == 18 || signal == 23 || signal == 28; }
    void OnExec() {
        comm.clear();altStack={};
        *membarrierRegistered=false;
        execed=true;
        for (auto& action : Actions()) if (action.handler != 1) action = {};
        clearTid = 0;
    }
    bool Invoke(const X64SyscallFrame& frame, UserAddressSpace& memory, std::int64_t& result) {
        if(frame.rax==157 && (frame.rdi==15 || frame.rdi==16)) {
            if(frame.rdi==15){std::string name;for(unsigned i=0;i<15;++i){char c=0;if(!memory.CopyIn(&c,frame.rsi+i,1)){result=-14;return true;}if(!c)break;name+=c;}comm=std::move(name);result=0;}
            else {char name[16]{};for(std::size_t i=0;i<comm.size()&&i<15;++i)name[i]=comm[i];result=memory.CopyOut(frame.rsi,name,sizeof name)?0:-14;}
            return true;
        }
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
            // Native Linux actions share dispositions, but masks/alt stacks are per thread.
            if (frame.rsi && (action.flags & ~0xdc000007ULL)) { result = -95; return true; }
            if (frame.rsi && action.handler > 1 && (!(action.flags & 0x04000000) || !action.restorer)) { result = -95; return true; }
            if (frame.rdx && !memory.CopyOut(frame.rdx, &Actions()[signal-1], sizeof(Action))) { result = -14; return true; }
            if (frame.rsi) {
                action.mask = Blockable(action.mask); Actions()[signal-1] = action;
                if (action.handler == 1 || (!action.handler && IgnoredDefault(signal))) {
                    DiscardSignal(signal);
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
            if (signal && (signal==18 || Actions()[signal-1].handler != 1 || (mask & Bit(signal)))) {
                result=QueueSignal(signal,ProcessId(),uid,frame.rax==62?0:-6,frame.rax==62);return true;
            }
            result = 0; return true;
        }
        return false;
    }
};
} }
