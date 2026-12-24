/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include "session_lifecycle.h"
#include "diagnostic_log.h"
#include "process_diagnostics.h"
#include <functional>
namespace moco { namespace uwp {
// Evidence for one externally triggered lifecycle cycle. It never pauses the guest.
class LifecycleAcceptance {
public:
    struct Evidence {
        bool armed=false,complete=false,passed=false,checkpoint=false,returned=false;
        std::string phase="preparing",error;
        std::uint64_t generation=0,pausedFrame=0,resumedFrame=0,boots=0,pauses=0,resumes=0;
        unsigned required=0,acknowledged=0,suspendHooks=0,resumeHooks=0;
        bool samePidsTls=false,gpu=false,input=false;
        bool functional=false,consoleUtf8=false,desktopOpened=false,ptyUtf8=false,mouseFocus=false,cancelled=false;
        std::string functionalStage="not-requested";
        std::array<unsigned,5> pids{};
    };
    LifecycleAcceptance(std::string nonce,std::string family,bool uwpHooks,std::function<bool(const std::string&)> save)
        :nonce_(std::move(nonce)),family_(std::move(family)),uwpHooks_(uwpHooks),save_(std::move(save)) {
        if(const auto& trace=SharedProcessDiagnostics()) {const auto s=trace->State();runId_=s.current.runId;pid_=s.current.pid;trace->Correlate(nonce_);}
        Publish();
    }
    Evidence State() const {std::lock_guard<std::mutex> lock(mutex_);return state_;}
    void BeginFunctional() {std::lock_guard<std::mutex> lock(mutex_);state_.functional=true;state_.functionalStage="console";Publish();}
    bool FunctionalStep(const std::string& step) {
        std::lock_guard<std::mutex> lock(mutex_);if(!state_.functional || state_.complete)return false;
        bool valid=false;
        if(step=="console-utf8" && !state_.consoleUtf8) {state_.consoleUtf8=true;state_.functionalStage="open-desktop";valid=true;}
        else if(step=="desktop-opened" && state_.consoleUtf8 && !state_.desktopOpened) {state_.desktopOpened=true;state_.functionalStage="pty-utf8";valid=true;}
        else if(step=="pty-utf8" && state_.desktopOpened && !state_.ptyUtf8) {state_.ptyUtf8=true;state_.functionalStage="mouse-focus";valid=true;}
        else if(step=="mouse-focus" && state_.ptyUtf8 && !state_.mouseFocus) {state_.mouseFocus=true;state_.functionalStage="ready-for-dashboard";valid=true;}
        if(!valid) {FailLocked("functional stage out of order: "+step);return false;}Publish();return true;
    }
    bool CancelWait() {
        std::lock_guard<std::mutex> lock(mutex_);
        if(!state_.functional || state_.complete || state_.phase!="armed")return false;
        state_.cancelled=state_.complete=true;state_.passed=false;state_.phase="cancelled";state_.error="dashboard wait cancelled; desktop remains interactive";Publish();return true;
    }
    void Arm(const std::array<unsigned,5>& pids,const SessionLifecycle::Snapshot& s) {
        std::lock_guard<std::mutex> lock(mutex_);if(state_.complete) return;
        bool valid=s.active && s.phase==SessionLifecycle::Phase::Running && s.registered==31 && s.boots==1 && !s.pauses && !s.resumes;
        if(state_.functional && !(state_.consoleUtf8 && state_.desktopOpened && state_.ptyUtf8 && state_.mouseFocus))valid=false;
        for(auto pid:pids) if(!pid) valid=false;
        if(!valid) {FailLocked("desktop participants not ready or lifecycle already changed");return;}
        state_.pids=pids;state_.boots=s.boots;state_.armed=true;state_.phase="armed";Publish();
    }
    void Suspending(std::uint64_t generation,const SessionLifecycle::Snapshot& s) {
        std::lock_guard<std::mutex> lock(mutex_);if(state_.complete) return;
        ++state_.suspendHooks;
        if(!state_.armed || !generation || !s.active || s.generation!=generation || state_.suspendHooks!=1) {FailLocked("suspension occurred without the armed active desktop");return;}
        state_.generation=generation;state_.phase="suspending";Publish();
    }
    void Checkpoint(std::uint64_t generation,const SessionLifecycle::Snapshot& s,std::uint64_t frame) {
        std::lock_guard<std::mutex> lock(mutex_);if(state_.complete) return;
        state_.required=s.required;state_.acknowledged=s.acknowledged;state_.pauses=s.pauses;
        if(state_.phase!="suspending" || !generation || generation!=state_.generation || s.generation!=generation || !s.active || s.phase!=SessionLifecycle::Phase::Paused || s.error || s.required!=31 || s.acknowledged!=31 || s.boots!=1 || s.pauses!=1 || !frame) {FailLocked("active desktop checkpoint incomplete, timed out or failed");return;}
        state_.checkpoint=true;state_.pausedFrame=frame;state_.phase="paused";Publish();
    }
    void Resuming(const SessionLifecycle::Snapshot& s) {
        std::lock_guard<std::mutex> lock(mutex_);if(state_.complete) return;
        ++state_.resumeHooks;state_.resumes=s.resumes;
        if(!state_.checkpoint || state_.resumeHooks!=1 || !s.active || s.phase!=SessionLifecycle::Phase::Running || s.generation!=state_.generation || s.resumed!=state_.generation || s.boots!=1 || s.pauses!=1 || s.resumes!=1) {FailLocked("resume without the matching active desktop checkpoint");return;}
        state_.returned=true;state_.phase="verifying";Publish();
    }
    void Verify(bool samePidsTls,bool gpu,bool input,std::uint64_t frame,const SessionLifecycle::Snapshot& s) {
        std::lock_guard<std::mutex> lock(mutex_);if(state_.complete) return;
        state_.samePidsTls=samePidsTls;state_.gpu=gpu;state_.input=input;state_.resumedFrame=frame;
        if(!state_.returned || !samePidsTls || !gpu || !input || frame<=state_.pausedFrame || !s.active || s.boots!=1 || s.pauses!=1 || s.resumes!=1 || s.resumed!=state_.generation || s.registered!=31 || s.error) {FailLocked("resumed PIDs/TLS, frame, input or session continuity failed");return;}
        state_.complete=state_.passed=true;state_.phase="passed";Publish();
    }
    void Fail(const std::string& error) {std::lock_guard<std::mutex> lock(mutex_);if(!state_.complete) FailLocked(error);}
private:
    void FailLocked(const std::string& error) {state_.complete=true;state_.passed=false;state_.phase="failed";state_.error=error;Publish();}
    void Publish() {
        auto b=[](bool value){return value?"true":"false";};const auto& s=state_;
        std::string pids="[";for(unsigned i=0;i<5;++i) {if(i) pids+=",";pids+=std::to_string(s.pids[i]);}pids+="]";
        const auto json="{\"schema\":\"moco-m9-acceptance-v1\",\"milestone\":\"M9.1\",\"nonce\":"+diagnostics::Json(nonce_)+",\"deviceFamily\":"+diagnostics::Json(family_)+",\"source\":"+diagnostics::Json(uwpHooks_?"uwp-hooks":"script")+
            ",\"diagnosticVersion\":\"M9.2\",\"runId\":"+diagnostics::Json(runId_)+",\"processId\":"+std::to_string(pid_)+",\"phase\":"+diagnostics::Json(s.phase)+",\"armed\":"+b(s.armed)+",\"complete\":"+b(s.complete)+",\"passed\":"+b(s.passed)+",\"hardwarePassed\":"+b(s.passed && uwpHooks_ && family_=="Windows.Xbox")+
            ",\"generation\":"+std::to_string(s.generation)+",\"checkpointPassed\":"+b(s.checkpoint)+",\"resumeObserved\":"+b(s.returned)+",\"required\":"+std::to_string(s.required)+",\"acknowledged\":"+std::to_string(s.acknowledged)+
            ",\"suspendHooks\":"+std::to_string(s.suspendHooks)+",\"resumeHooks\":"+std::to_string(s.resumeHooks)+",\"boots\":"+std::to_string(s.boots)+",\"pauses\":"+std::to_string(s.pauses)+",\"resumes\":"+std::to_string(s.resumes)+
            ",\"pids\":"+pids+",\"samePidsAndTls\":"+b(s.samePidsTls)+",\"gpuPassed\":"+b(s.gpu)+",\"inputPassed\":"+b(s.input)+",\"pausedFrame\":"+std::to_string(s.pausedFrame)+",\"resumedFrame\":"+std::to_string(s.resumedFrame)+
            ",\"logFile\":\"linux-runtime.jsonl\",\"error\":"+diagnostics::Json(s.error)+"}\n";
        const auto functional=",\"functional\":{\"enabled\":"+std::string(b(s.functional))+",\"stage\":"+diagnostics::Json(s.functionalStage)+",\"consoleUtf8\":"+b(s.consoleUtf8)+",\"openDesktop\":"+b(s.desktopOpened)+",\"ptyUtf8\":"+b(s.ptyUtf8)+",\"mouseFocus\":"+b(s.mouseFocus)+",\"cancelled\":"+b(s.cancelled)+"}";
        auto report=json;report.insert(report.size()-2,functional);
        if(save_ && !save_(report)) {state_.complete=true;state_.passed=false;state_.phase="failed";state_.error="acceptance report write failed";diagnostics::Emit("m9","M9.1 report write FAILED");}
        if(const auto& trace=SharedProcessDiagnostics()) trace->Acceptance(state_.phase,state_.passed);
        diagnostics::Emit("m9","M9.1 phase="+state_.phase+"; generation="+std::to_string(state_.generation));diagnostics::Flush();
    }
    mutable std::mutex mutex_;Evidence state_;std::string nonce_,family_;bool uwpHooks_;std::function<bool(const std::string&)> save_;
    std::string runId_;unsigned pid_=0;
};
} }
