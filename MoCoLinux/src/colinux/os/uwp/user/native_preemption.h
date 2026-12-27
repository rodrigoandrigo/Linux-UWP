/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include <windows.h>
#include <memoryapi.h>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <vector>
#include <stdexcept>
#include <cstdint>
#include "diagnostic_log.h"

namespace moco { namespace uwp {
// The controller supplies only immutable, registered Linux RX spans. Revocation
// removes execute permission, preserving code reads and unwind metadata. Neither
// code bytes nor the logical mapping/protection inventory are changed.
class NativePreemptionClock {
public:
    using Time=std::chrono::steady_clock;
    using Range=std::pair<std::uintptr_t,std::size_t>;
    static constexpr unsigned QuantumMs=8;
private:
    struct Span {Range range;DWORD previous=0;bool changed=false;};
    std::mutex mutex_;std::condition_variable changed_;
    bool shutdown_=false,armed_=false,working_=false;
    std::uint64_t generation_=0;
    Time::time_point deadline_;std::vector<Span> spans_;
    std::atomic<bool> revoked_{false};DWORD error_=0;
    std::thread timer_;
    void Run() {
        std::unique_lock<std::mutex> lock(mutex_);
        for(;;){
            changed_.wait(lock,[&]{return shutdown_||armed_;});
            if(shutdown_)return;
            const auto generation=generation_;
            if(changed_.wait_until(lock,deadline_,[&]{return shutdown_||!armed_||generation_!=generation;}))continue;
            armed_=false;working_=true;revoked_.store(true,std::memory_order_release);
            lock.unlock();
            for(auto& s:spans_){
                if(VirtualProtectFromApp(reinterpret_cast<void*>(s.range.first),s.range.second,PAGE_READONLY,&s.previous))s.changed=true;
                else {
                    error_=GetLastError();
                    diagnostics::Emit("preemption","execute revocation failed; error="+std::to_string(error_));
                    // A CPU-only worker cannot be safely joined if the host
                    // refuses revocation. Do not leave a half-armed VM running.
                    RaiseFailFastException(nullptr,nullptr,0);
                }
            }
            lock.lock();working_=false;changed_.notify_all();
        }
    }
public:
    NativePreemptionClock():timer_([this]{Run();}){}
    NativePreemptionClock(const NativePreemptionClock&)=delete;
    NativePreemptionClock& operator=(const NativePreemptionClock&)=delete;
    DWORD Stop() {
        std::unique_lock<std::mutex> lock(mutex_);armed_=false;++generation_;changed_.notify_all();
        changed_.wait(lock,[&]{return !working_;});
        for(auto& s:spans_)if(s.changed){
            DWORD old=0;
            if(!VirtualProtectFromApp(reinterpret_cast<void*>(s.range.first),s.range.second,s.previous,&old)){
                // Continuing with a partially restored instruction mapping is unsafe.
                diagnostics::Emit("preemption","execute restoration failed; error="+std::to_string(GetLastError()));
                RaiseFailFastException(nullptr,nullptr,0);
            }
        }
        spans_.clear();revoked_.store(false,std::memory_order_release);
        const auto error=error_;error_=0;return error;
    }
    void Arm(const std::vector<Range>& ranges,Time::time_point deadline) {
        if(Stop())throw std::runtime_error("Linux execute revocation failed");
        std::lock_guard<std::mutex> lock(mutex_);
        for(const auto& r:ranges){
            if(!r.first||!r.second||r.first%4096||r.second%4096||r.second>UINTPTR_MAX-r.first)throw std::invalid_argument("Linux preemption range");
            spans_.push_back({r,0,false});
        }
        deadline_=deadline;armed_=!spans_.empty();changed_.notify_all();
    }
    bool Owns(const EXCEPTION_RECORD& e,const CONTEXT& c) const {
        if(e.ExceptionCode!=EXCEPTION_ACCESS_VIOLATION||e.NumberParameters<2||e.ExceptionInformation[0]!=8||!revoked_.load(std::memory_order_acquire))return false;
        bool pc=false,fetch=false;
        for(const auto& s:spans_){pc|=c.Rip>=s.range.first&&c.Rip-s.range.first<s.range.second;const auto address=e.ExceptionInformation[1];fetch|=address>=s.range.first&&address-s.range.first<s.range.second;}
        return pc&&fetch; // An instruction fetch may cross into the next page.
    }
    ~NativePreemptionClock(){Stop();{std::lock_guard<std::mutex> lock(mutex_);shutdown_=true;changed_.notify_all();}timer_.join();}
};
} }
