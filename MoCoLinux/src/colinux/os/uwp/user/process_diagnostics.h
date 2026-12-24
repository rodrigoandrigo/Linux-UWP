/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include "diagnostic_log.h"
#include "session_lifecycle.h"
#include <memory>
#include <sstream>
#include <vector>
#include <atomic>
namespace moco { namespace uwp {
class ProcessDiagnostics {
public:
    struct Record {
        unsigned pid=0;std::string runId,nonce="-",stage="process.start";
        std::uint64_t started=0,generation=0;
        bool checkpoint=false,resumeEntered=false,verified=false;
        bool departure=false,returned=false;
    };
    struct View {
        Record current,previous;std::string previousOutcome="unavailable";
        bool storageHealthy=true,resumeExited=false,schedulerAwake=false,graphicsReady=false,presentObserved=false,gpuReadback=false;
        bool armed=false,hidden=false,visibleAgain=false;
    };
    using Save=std::function<bool(const std::string&,const std::string&)>;
    static bool Token(const std::string& value) {
        return !value.empty() && value.size()<=96 && std::all_of(value.begin(),value.end(),[](unsigned char c){return (c>='a'&&c<='z') || (c>='A'&&c<='Z') || (c>='0'&&c<='9') || c=='-' || c=='.' || c=='_';});
    }
    static Record Parse(const std::string& bytes) {
        Record r;std::string magic,extra;unsigned checkpoint=0,resumed=0,verified=0;std::istringstream in(bytes);
        if(!(in>>magic>>r.pid>>r.runId>>r.started>>r.generation>>checkpoint>>resumed>>verified>>r.stage>>r.nonce) || (magic!="MOCO_M92_STATE_V1" && magic!="MOCO_M93_STATE_V2") || !r.pid || !Token(r.runId) || !Token(r.stage) || !Token(r.nonce) || checkpoint>1 || resumed>1 || verified>1) return {};
        if(magic=="MOCO_M93_STATE_V2") {unsigned departure=0,returned=0;if(!(in>>departure>>returned) || departure>1 || returned>1) return {};r.departure=departure!=0;r.returned=returned!=0;}
        if(in>>extra)return {};
        r.checkpoint=checkpoint!=0;r.resumeEntered=resumed!=0;r.verified=verified!=0;return r;
    }
    ProcessDiagnostics(unsigned pid,std::string runId,std::uint64_t started,const std::string& previous,Save save,std::string source="script")
        :save_(std::move(save)),source_(std::move(source)) {
        state_.current.pid=pid;state_.current.runId=std::move(runId);state_.current.started=started;
        state_.previous=Parse(previous);
        const auto& p=state_.previous;
        if(p.pid) state_.previousOutcome=p.verified?"previous-session-verified":p.checkpoint?(p.resumeEntered?"process-restarted-during-resume":"process-restarted-before-resume"):"previous-process-no-active-checkpoint";
        Step("process.start",state_.previousOutcome);
    }
    View State() const {std::lock_guard<std::mutex> lock(mutex_);return state_;}
    void Correlate(const std::string& nonce) {std::lock_guard<std::mutex> lock(mutex_);if(Token(nonce)) state_.current.nonce=nonce;Add("acceptance.begin",nonce);}
    void Step(const std::string& stage,const std::string& detail="") {
        std::lock_guard<std::mutex> lock(mutex_);
        if(stage=="resume.hook.enter") {state_.current.resumeEntered=true;state_.resumeExited=false;state_.schedulerAwake=false;state_.graphicsReady=false;state_.presentObserved=false;state_.gpuReadback=false;wantPresent_=true;}
        if(stage=="resume.hook.exit") state_.resumeExited=true;
        if(stage=="scheduler.awake") state_.schedulerAwake=true;
        if(stage=="graphics.validate.exit") state_.graphicsReady=true;
        if(stage=="gpu.readback.pass") state_.gpuReadback=true;
        if(stage=="window.visibility" && state_.current.departure) {if(detail=="visible=0")state_.hidden=true;else if(detail=="visible=1" && state_.hidden)state_.visibleAgain=true;}
        Add(stage,detail);
    }
    void Checkpoint(const SessionLifecycle::Snapshot& s) {
        std::lock_guard<std::mutex> lock(mutex_);auto& c=state_.current;
        c.generation=s.generation;c.checkpoint=s.active && s.phase==SessionLifecycle::Phase::Paused && !s.error;
        c.resumeEntered=c.verified=false;state_.resumeExited=state_.schedulerAwake=state_.graphicsReady=state_.gpuReadback=false;
        Add(c.checkpoint?"checkpoint.paused":"checkpoint.incomplete","active="+std::to_string(s.active)+"; required="+std::to_string(s.required)+"; acknowledged="+std::to_string(s.acknowledged));
    }
    void Acceptance(const std::string& phase,bool passed) {
        std::lock_guard<std::mutex> lock(mutex_);state_.current.verified=passed && state_.current.checkpoint && state_.current.resumeEntered;
        state_.armed=phase=="armed";
        Add("acceptance."+phase,passed?"session verified by existing M9 acceptance":"pending or failed; no continuity approval");
    }
    bool PrepareDashboard() {
        std::lock_guard<std::mutex> lock(mutex_);
        if(!state_.armed || state_.current.departure) return false;
        state_.current.departure=true;state_.current.returned=false;state_.hidden=state_.visibleAgain=false;Add("dashboard.departure.requested","user marker; dashboard not opened automatically");return true;
    }
    void ConfirmDashboardReturn() {
        std::lock_guard<std::mutex> lock(mutex_);state_.current.returned=true;
        Add("dashboard.return.confirmed",DashboardOutcome());
    }
    std::string DashboardStatus() const {std::lock_guard<std::mutex> lock(mutex_);return DashboardOutcome();}
    void Watchdog() {
        std::lock_guard<std::mutex> lock(mutex_);
        if(state_.current.resumeEntered && (!state_.resumeExited || (state_.current.checkpoint && (!state_.schedulerAwake || !state_.graphicsReady || !state_.presentObserved))))
            Add("resume.watchdog","hookExited="+std::to_string(state_.resumeExited)+"; schedulerAwake="+std::to_string(state_.schedulerAwake)+"; graphicsReady="+std::to_string(state_.graphicsReady));
    }
    void Presented() {if(wantPresent_.exchange(false)) {std::lock_guard<std::mutex> lock(mutex_);state_.presentObserved=true;Add("graphics.present","Present returned after resume hook entry");}}
private:
    std::string DashboardOutcome() const {
        const auto& c=state_.current;
        if(!c.departure && state_.previous.departure) return "new-process-after-dashboard-request";
        if(c.departure && !c.returned) return "awaiting-return-confirmation";
        if(c.departure && c.returned) {
            if(c.checkpoint && c.resumeEntered) return "same-process-resume-observed";
            if(state_.hidden && state_.visibleAgain) return "same-process-visibility-only";
            return "same-process-return-no-suspend-hook";
        }
        return "no-dashboard-departure-marker";
    }
    struct Event {std::uint64_t sequence,ticks;unsigned thread;std::string stage,detail;};
    void Add(const std::string& stage,const std::string& detail) {
        state_.current.stage=stage;events_.push_back({++sequence_,GetTickCount64(),GetCurrentThreadId(),stage,detail.substr(0,1024)});
        if(events_.size()>96) events_.erase(events_.begin());
        const auto& c=state_.current;
        std::ostringstream record;record<<"MOCO_M93_STATE_V2\n"<<c.pid<<' '<<c.runId<<' '<<c.started<<' '<<c.generation<<' '<<c.checkpoint<<' '<<c.resumeEntered<<' '<<c.verified<<' '<<c.stage<<' '<<c.nonce<<' '<<c.departure<<' '<<c.returned<<'\n';
        const auto json=Json();
        try {if(save_ && !save_(record.str(),json)) state_.storageHealthy=false;}catch(...) {state_.storageHealthy=false;}
        diagnostics::Emit("continuity","M9.2 run="+c.runId+"; pid="+std::to_string(c.pid)+"; stage="+stage+"; "+detail+(state_.storageHealthy?"":"; diagnostic storage FAILED"));diagnostics::Flush();
    }
    std::string Json() const {
        const auto& c=state_.current;const auto& p=state_.previous;auto b=[](bool v){return v?"true":"false";};
        std::string out="{\"schema\":\"moco-m9-continuity-v1\",\"milestone\":\"M9.3\",\"dashboardOutcome\":"+diagnostics::Json(DashboardOutcome())+",\"departureRequested\":"+b(c.departure)+",\"returnConfirmed\":"+b(c.returned)+",\"hiddenObserved\":"+b(state_.hidden)+",\"visibleAgain\":"+b(state_.visibleAgain)+",\"source\":"+diagnostics::Json(source_)+",\"pid\":"+std::to_string(c.pid)+",\"runId\":"+diagnostics::Json(c.runId)+",\"startedTicks\":"+std::to_string(c.started)+",\"nonce\":"+diagnostics::Json(c.nonce)+",\"lastStage\":"+diagnostics::Json(c.stage)+
            ",\"generation\":"+std::to_string(c.generation)+",\"activeCheckpoint\":"+b(c.checkpoint)+",\"resumeHookEntered\":"+b(c.resumeEntered)+",\"resumeHookExited\":"+b(state_.resumeExited)+",\"sameProcessResume\":"+b(c.checkpoint && c.resumeEntered)+",\"schedulerAwake\":"+b(state_.schedulerAwake)+",\"graphicsReady\":"+b(state_.graphicsReady)+",\"presentObserved\":"+b(state_.presentObserved)+",\"gpuReadback\":"+b(state_.gpuReadback)+",\"sessionVerified\":"+b(c.verified)+",\"storageHealthy\":"+b(state_.storageHealthy)+
            ",\"previous\":{\"pid\":"+std::to_string(p.pid)+",\"runId\":"+diagnostics::Json(p.runId)+",\"nonce\":"+diagnostics::Json(p.nonce)+",\"lastStage\":"+diagnostics::Json(p.stage)+",\"outcome\":"+diagnostics::Json(state_.previousOutcome)+"},\"events\":[";
        bool comma=false;for(const auto& e:events_) {if(comma)out+=",";comma=true;out+="{\"sequence\":"+std::to_string(e.sequence)+",\"ticksMs\":"+std::to_string(e.ticks)+",\"threadId\":"+std::to_string(e.thread)+",\"stage\":"+diagnostics::Json(e.stage)+",\"detail\":"+diagnostics::Json(e.detail)+"}";}
        return out+"]}\n";
    }
    mutable std::mutex mutex_;View state_;Save save_;std::vector<Event> events_;std::uint64_t sequence_=0;
    std::atomic<bool> wantPresent_{false};
    std::string source_;
};
inline std::shared_ptr<ProcessDiagnostics>& SharedProcessDiagnostics() {static std::shared_ptr<ProcessDiagnostics> instance;return instance;}
// Installed before boot; retained for the entire process lifetime.
inline void TraceProcess(const std::string& stage,const std::string& detail="") {const auto& trace=SharedProcessDiagnostics();if(trace)trace->Step(stage,detail);}
} }
