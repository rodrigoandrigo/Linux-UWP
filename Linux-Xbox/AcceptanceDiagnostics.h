/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include "../MoCoLinux/src/colinux/os/uwp/user/diagnostic_log.h"
#include <atomic>
#include "../MoCoLinux/src/colinux/os/uwp/user/diagnostic_files.h"
#include "../MoCoLinux/src/colinux/os/uwp/user/process_diagnostics.h"
namespace Linux_Xbox {
struct DiagnosticUiState {std::mutex mutex;std::string pending;std::atomic<unsigned> lifecycle{0};std::wstring acceptancePath,recoveryPath;};
inline DiagnosticUiState& DiagnosticUi() {static DiagnosticUiState state;return state;}
inline void InitializeDiagnosticLog(const std::wstring& local) {
    using namespace moco::uwp;
    GUID id{};wchar_t text[40]{};std::string run;
    if(SUCCEEDED(CoCreateGuid(&id)) && StringFromGUID2(id,text,40)) for(unsigned i=1;i<37;++i) run+=char(text[i]);
    if(run.empty()) {FILETIME now{};GetSystemTimeAsFileTime(&now);run=std::to_string(GetCurrentProcessId())+"-"+std::to_string(now.dwHighDateTime)+"-"+std::to_string(now.dwLowDateTime);}
    std::string previous;diagnostics::ReadBounded(local+L"\\m9-continuity.state",previous);
    const auto old=ProcessDiagnostics::Parse(previous);
    const auto archiveId=old.pid?old.runId:"legacy-"+run;
    const std::wstring suffix(archiveId.begin(),archiveId.end());
    bool archived=true;
    for(const auto& name:{L"linux-runtime.jsonl",L"m9-acceptance.json",L"m9-continuity.json",L"m9-recovery.json"})
        if(!diagnostics::Archive(local+L"\\"+name,local+L"\\"+name+L"."+suffix)) archived=false;
    moco::uwp::diagnostics::SetCallback([](const std::string& record) {
        auto& ui=DiagnosticUi();std::lock_guard<std::mutex> lock(ui.mutex);ui.pending+=record;
        if(ui.pending.size()>16384) ui.pending.erase(0,ui.pending.size()-16384);
    });
    const std::string logName=archived?"linux-runtime.jsonl":"linux-runtime-"+run+".jsonl";
    const auto logPath=local+L"\\"+std::wstring(logName.begin(),logName.end());
    const auto extra=archived?L"":L"."+std::wstring(run.begin(),run.end());
    DiagnosticUi().recoveryPath=local+L"\\m9-recovery.json"+extra;
    DiagnosticUi().acceptancePath=local+L"\\m9-acceptance.json"+extra;
    moco::uwp::diagnostics::Open(logPath.c_str());
    SharedProcessDiagnostics()=std::make_shared<ProcessDiagnostics>(GetCurrentProcessId(),run,GetTickCount64(),previous,[local,extra](const std::string& state,const std::string& json) {
        return diagnostics::WriteAtomic(local+L"\\m9-continuity.state"+extra,state) && diagnostics::WriteAtomic(local+L"\\m9-continuity.json"+extra,json);
    },"uwp-hooks");
    TraceProcess("diagnostics.ready",std::string("archives=")+(archived?"preserved":"FAILED; existing runtime log preserved; using alternate log")+"; log="+logName);
    moco::uwp::diagnostics::Emit("app","diagnostics initialized in ApplicationData.LocalFolder");
}
inline std::string TakeDiagnosticUi() {auto& ui=DiagnosticUi();std::lock_guard<std::mutex> lock(ui.mutex);std::string out;out.swap(ui.pending);return out;}
}
