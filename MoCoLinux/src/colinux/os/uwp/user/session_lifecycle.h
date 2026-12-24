/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>
namespace moco { namespace uwp {
constexpr std::uint64_t LifecycleCall=0x4d4f4302;
class SessionLifecycle {
public:
    enum class Phase {Idle,Running,Preparing,Flushing,Paused,Failed};
    struct Snapshot {
        bool active=false;Phase phase=Phase::Idle;
        std::uint64_t generation=0,resumed=0,pauses=0,resumes=0,boots=0;
        unsigned registered=0,required=0,acknowledged=0;std::int64_t error=0;
    };
    Snapshot State() const {std::lock_guard<std::mutex> lock(mutex_);auto s=state_;s.registered=Registered();return s;}
    void Begin() {std::lock_guard<std::mutex> lock(mutex_);state_.active=true;state_.phase=Phase::Running;++state_.boots;owners_.fill(0);state_.required=state_.acknowledged=0;ready_=false;}
    void End() {std::lock_guard<std::mutex> lock(mutex_);state_.active=false;state_.phase=Phase::Idle;owners_.fill(0);ready_=false;changed_.notify_all();}
    bool Register(unsigned role,std::uint32_t pid) {
        std::lock_guard<std::mutex> lock(mutex_);if(!Role(role) || !pid || !state_.active) return false;
        for(unsigned i=0;i<5;++i) if(role==(1u<<i)) {if(owners_[i]!=pid) state_.acknowledged&=~role;owners_[i]=pid;}
        if(state_.phase==Phase::Preparing) state_.required|=role;Refresh();return true;
    }
    void Unregister(std::uint32_t pid) {
        std::lock_guard<std::mutex> lock(mutex_);
        for(unsigned i=0;i<5;++i) if(owners_[i]==pid) {owners_[i]=0;state_.required&=~(1u<<i);state_.acknowledged&=~(1u<<i);}
        Refresh();
    }
    std::uint64_t Request() {
        std::lock_guard<std::mutex> lock(mutex_);if(!state_.active) return 0;
        if(state_.phase==Phase::Preparing || state_.phase==Phase::Flushing || state_.phase==Phase::Paused) return state_.generation;
        ++state_.generation;state_.phase=Phase::Preparing;state_.required=Registered();state_.acknowledged=0;state_.error=0;Refresh();return state_.generation;
    }
    std::uint64_t Poll(unsigned role,std::uint32_t pid) const {
        std::lock_guard<std::mutex> lock(mutex_);
        return Owns(role,pid) && state_.phase==Phase::Preparing && !(state_.acknowledged&role)?state_.generation:0;
    }
    bool Ack(unsigned role,std::uint32_t pid,std::uint64_t generation,std::int64_t error) {
        std::lock_guard<std::mutex> lock(mutex_);
        if(!Owns(role,pid) || state_.phase!=Phase::Preparing || generation!=state_.generation) return false;
        if(error) {state_.error=error;state_.phase=Phase::Failed;}else state_.acknowledged|=role;
        Refresh();changed_.notify_all();return true;
    }
    bool Ready() const {return ready_.load();}
    bool AcceptInput() const {std::lock_guard<std::mutex> lock(mutex_);return state_.phase==Phase::Running || state_.phase==Phase::Idle;}
    bool Wait(std::uint64_t generation,unsigned timeoutMs) {
        std::unique_lock<std::mutex> lock(mutex_);if(!generation) return !state_.active;
        changed_.wait_for(lock,std::chrono::milliseconds(timeoutMs),[&] {return !state_.active || state_.generation!=generation || state_.phase==Phase::Paused || state_.phase==Phase::Failed || state_.resumed>=generation;});
        return state_.active && state_.generation==generation && state_.phase==Phase::Paused && !state_.error;
    }
    void Resume(std::uint64_t generation=0) {
        std::lock_guard<std::mutex> lock(mutex_);if(generation && generation!=state_.generation) return;
        if(state_.phase==Phase::Paused) ++state_.resumes;
        if(state_.phase!=Phase::Idle && state_.phase!=Phase::Running) {state_.resumed=state_.generation;state_.phase=Phase::Running;}
        ready_=false;changed_.notify_all();
    }
    std::uint64_t Resumed() const {std::lock_guard<std::mutex> lock(mutex_);return state_.resumed;}
    // Called only by the existing native scheduler, outside exception dispatch.
    template<class Flush> void Service(Flush flush) {
        if(!Ready()) return;
        std::unique_lock<std::mutex> lock(mutex_);
        if(state_.phase!=Phase::Preparing || (state_.acknowledged&state_.required)!=state_.required) return;
        const auto generation=state_.generation;state_.phase=Phase::Flushing;ready_=false;lock.unlock();
        std::int64_t error=-5;try {error=flush();}catch(...) {}
        lock.lock();
        if(state_.generation!=generation || state_.phase!=Phase::Flushing) return;
        state_.error=error;state_.phase=error?Phase::Failed:Phase::Paused;if(!error) ++state_.pauses;changed_.notify_all();
        changed_.wait(lock,[&] {return !state_.active || state_.phase!=Phase::Paused || state_.generation!=generation;});
    }
private:
    static bool Role(unsigned role) {return role && role<=16 && !(role&(role-1));}
    unsigned Registered() const {unsigned mask=0;for(unsigned i=0;i<5;++i) if(owners_[i]) mask|=1u<<i;return mask;}
    bool Owns(unsigned role,std::uint32_t pid) const {for(unsigned i=0;i<5;++i) if(role==(1u<<i)) return owners_[i]==pid;return false;}
    void Refresh() {ready_=state_.phase==Phase::Preparing && (state_.acknowledged&state_.required)==state_.required;}
    mutable std::mutex mutex_;std::condition_variable changed_;std::array<std::uint32_t,5> owners_{};Snapshot state_;std::atomic<bool> ready_{false};
};
} }
