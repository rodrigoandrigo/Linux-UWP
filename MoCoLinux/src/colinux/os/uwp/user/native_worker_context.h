/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include <windows.h>
#include <condition_variable>
#include <mutex>
#include <stdexcept>
#include <atomic>
#include <array>
#include "native_region.h"
#include "native_process_state.h"
#include "native_signal_context.h"
#include "native_elf.h"
#include "native_image_region.h"
#include "native_mappings.h"
#include "native_service_gate.h"
#include <new>
namespace moco { namespace uwp {
// Two readers in one VM; queued mutations prevent admission of new readers.
// A reader must leave at a safe point before requesting mutation (no upgrade).
class NativeVmBarrier {
    std::mutex mutex_;std::condition_variable changed_;unsigned readers_=0,writers_=0;bool writing_=false;
public:
    class Lease {
        NativeVmBarrier* gate_;bool exclusive_,active_=true;
    public:
        Lease(NativeVmBarrier& g,bool exclusive):gate_(&g),exclusive_(exclusive){std::unique_lock<std::mutex> lock(g.mutex_);if(exclusive){++g.writers_;g.changed_.wait(lock,[&]{return !g.writing_&&!g.readers_;});--g.writers_;g.writing_=true;}else{g.changed_.wait(lock,[&]{return !g.writing_&&!g.writers_&&g.readers_<2;});++g.readers_;}}
        Lease(const Lease&)=delete;Lease& operator=(const Lease&)=delete;
        bool Park(){if(exclusive_)throw std::logic_error("cannot park mutation lease");std::lock_guard<std::mutex> lock(gate_->mutex_);if(!active_)return false;--gate_->readers_;active_=false;gate_->changed_.notify_all();return true;}
        void Resume(){if(exclusive_)throw std::logic_error("cannot resume mutation lease");std::unique_lock<std::mutex> lock(gate_->mutex_);if(active_)return;gate_->changed_.wait(lock,[&]{return !gate_->writing_&&!gate_->writers_&&gate_->readers_<2;});++gate_->readers_;active_=true;}
        ~Lease(){std::lock_guard<std::mutex> lock(gate_->mutex_);if(active_){if(exclusive_)gate_->writing_=false;else --gate_->readers_;}gate_->changed_.notify_all();}
    };
    unsigned Readers(){std::lock_guard<std::mutex> lock(mutex_);return readers_;}
};
struct NativeEntryState {
    unsigned long long savedStack=0,argv0=0,initialStack=0,initialWords=0,wordCount=0;
    CONTEXT* resumeContext=nullptr;const unsigned char* resumeBytes=nullptr;
    unsigned long long resumeLow=0,resumeSize=0,resumeFs=0,fsEnabled=0,resumeError=0;
    unsigned long long stackBytes=8*1024*1024,hostBase=0,hostLimit=0,guestBase=0,guestLimit=0,mainBase=0,mainLimit=0,dispatchTop=0,dispatchFunction=0;
};
struct NativeWorkerContext {
NativeEntryState state;CONTEXT continuation{};
NativeVmBarrier::Lease* executionLease=nullptr;unsigned serviceDepth=0;bool parallelTurn=false;
NativeRegion mainStack,dispatchStack,workerTrampolines;
std::uint64_t normalBase=0,normalLimit=0;
NativeProcessState localProcess;NativeProcessState* process=nullptr;
NativeElfResult result;
    struct SignalFrame {CONTEXT context{};std::uint64_t mask=0,address=0,runBase=0,runLimit=0;NativeSignalStack oldAlt;std::array<unsigned char,NativeSignalFrameBytes> bytes{};};
    std::array<SignalFrame, NativeSignalDepth> signalFrames{};
    std::size_t signalDepth = 0;
    std::uint64_t signalThunk = 0,signalReturnThunk=0;
    std::uint64_t tlsThunk = 0, tlsData = 0;
    std::uint64_t fsRepairHash=0, fsRepairTick=0;
    unsigned fsRepairRepeats=0;
    bool fsEnabled = false;
    std::uint64_t hostFs = 0, guestFs = 0;


    bool yielded = false, exitGroup=false, grouped=false;
    unsigned request = 0;
    std::uint64_t signalCall=0, suspendMask=0, clearedTid=0;
    bool waitMaskActive=false;
    std::uint64_t waitMask=0;
    std::int32_t waitPid = -1;
    std::uint64_t waitStatus = 0, waitOptions = 0, waitUsage = 0;
    bool peers = false;
    unsigned dispatchCalls=0;
};

class NativeDispatchRouter {
public:
    struct Slot {std::atomic<unsigned long long> owner{0};std::atomic<NativeWorkerContext*> context{nullptr};};
    Slot slots[2];
    NativeWorkerContext* Current()const {const auto id=GetCurrentThreadId();for(const auto& s:slots)if(s.owner.load(std::memory_order_acquire)==id)return s.context.load(std::memory_order_acquire);return nullptr;}
    class Binding {
        Slot* slot_=nullptr;
    public:
        Binding(NativeDispatchRouter& r,NativeWorkerContext& c){const auto id=GetCurrentThreadId();for(auto& s:r.slots)if(s.owner.load()==id)throw std::logic_error("nested native worker binding");for(auto& s:r.slots){unsigned long long empty=0;if(s.owner.compare_exchange_strong(empty,id)){slot_=&s;s.context.store(&c,std::memory_order_release);return;}}throw std::runtime_error("native worker limit");}
        Binding(const Binding&)=delete;Binding& operator=(const Binding&)=delete;
        ~Binding(){slot_->context.store(nullptr,std::memory_order_release);slot_->owner.store(0,std::memory_order_release);}
    };
};
static_assert(sizeof(NativeDispatchRouter::Slot)==16 && offsetof(NativeDispatchRouter::Slot,context)==8,"assembly worker routing ABI");

// VM ownership outlives any individual worker, including its registration cookie.
struct NativeSharedVm {
 NativeImageRegion region;NativeMappings mappings;NativeVmBarrier barrier;NativeDispatchRouter dispatch;
};
// Lock order: park guest reader, global services, exclusive VM; reverse to resume.
class NativeWorkerService {
 NativeWorkerContext& worker_;bool outer_,parked_=false;
 std::unique_lock<std::recursive_mutex> service_{NativeServicesMutex(),std::defer_lock};
 using Mutation=NativeVmBarrier::Lease;
 alignas(Mutation) unsigned char mutationStorage_[sizeof(Mutation)];Mutation* mutation_=nullptr;
public:
 NativeWorkerService(NativeWorkerContext& w,NativeVmBarrier& gate,bool mutate=true):worker_(w),outer_(w.serviceDepth++==0){
  if(!outer_)return;
  try{parked_=w.executionLease&&w.executionLease->Park();service_.lock();mutation_=new(mutationStorage_) Mutation(gate,mutate);}
  catch(...){if(service_.owns_lock())service_.unlock();if(parked_)w.executionLease->Resume();--w.serviceDepth;throw;}
 }
 NativeWorkerService(const NativeWorkerService&)=delete;NativeWorkerService& operator=(const NativeWorkerService&)=delete;
 ~NativeWorkerService(){if(outer_){if(mutation_){mutation_->~Mutation();mutation_=nullptr;}service_.unlock();if(parked_)worker_.executionLease->Resume();}--worker_.serviceDepth;}
};
class NativeExecutionBinding {
 NativeWorkerContext& worker_;NativeVmBarrier::Lease lease_;
public:
 NativeExecutionBinding(NativeWorkerContext& w,NativeVmBarrier& gate):worker_(w),lease_(gate,false){if(w.executionLease)throw std::logic_error("nested native execution");w.executionLease=&lease_;}
 ~NativeExecutionBinding(){worker_.executionLease=nullptr;}
 NativeExecutionBinding(const NativeExecutionBinding&)=delete;NativeExecutionBinding& operator=(const NativeExecutionBinding&)=delete;
};
} }
