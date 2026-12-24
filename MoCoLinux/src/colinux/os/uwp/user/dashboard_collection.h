/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include "process_diagnostics.h"
#include "diagnostic_files.h"
namespace moco { namespace uwp {
inline bool CollectDashboard(const std::wstring& local,const std::wstring& target,const ProcessDiagnostics& trace) {
    if(!CreateDirectoryFromAppW(target.c_str(),nullptr)) return false;
    const auto view=trace.State();const auto begin=GetTickCount64();
    const std::string previous=view.previous.runId.empty()?"legacy-"+view.current.runId:view.previous.runId;
    WIN32_FIND_DATAW data{};HANDLE search=FindFirstFileExFromAppW((local+L"\\*").c_str(),FindExInfoBasic,&data,FindExSearchNameMatch,nullptr,0);
    if(search==INVALID_HANDLE_VALUE)return false;
    std::string files="[";bool comma=false,ok=true;unsigned count=0;std::size_t total=0;
    do {
        if(data.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)continue;
        const std::wstring wide=data.cFileName;std::string name;bool ascii=true;
        for(auto ch:wide) {if(ch>127){ascii=false;break;}name+=static_cast<char>(ch);}
        if(!ascii || name.find(".tmp")!=std::string::npos)continue;
        bool selected=false;
        for(const auto* base:{"m9-recovery.json","m9-acceptance.json","m9-continuity.json","m9-continuity.state","linux-runtime.jsonl"}) {
            if(name==base || name==std::string(base)+"."+view.current.runId || name==std::string(base)+"."+previous)selected=true;
        }
        if(name=="m95-framebuffer.bgra" || name=="m95-gpu.bmp")selected=true;
        if(name=="linux-runtime-"+view.current.runId+".jsonl" || name=="m9-framebuffer.bgra" || name=="m9-framebuffer.bgra.resumed1.bgra" || name=="m9-framebuffer.bgra.terminal-utf8.bgra" || name=="m9-pty-gpu.bmp" || name=="m9-gpu.bmp")selected=true;
        if(!selected)continue;
        const std::uint64_t size=(std::uint64_t(data.nFileSizeHigh)<<32)|data.nFileSizeLow;
        if(count>=32 || size>64*1024*1024 || total+size>96*1024*1024) {ok=false;continue;}
        std::string bytes;bool read=false;
        if(name.find("linux-runtime")==0) {auto& log=diagnostics::Shared();std::lock_guard<std::mutex> lock(log.mutex);read=diagnostics::ReadBounded(local+L"\\"+wide,bytes,64*1024*1024);}
        else read=diagnostics::ReadBounded(local+L"\\"+wide,bytes,64*1024*1024);
        const bool copied=read && diagnostics::WriteAtomic(target+L"\\"+wide,bytes,false);
        if(!copied)ok=false;
        if(comma)files+=",";comma=true;
        files+="{\"name\":"+diagnostics::Json(name)+",\"bytes\":"+std::to_string(bytes.size())+",\"copied\":"+(copied?"true":"false")+"}";
        ++count;total+=bytes.size();
    }while(FindNextFileW(search,&data));
    const auto enumerationError=GetLastError();FindClose(search);if(enumerationError!=ERROR_NO_MORE_FILES)ok=false;
    const auto json="{\"schema\":\"moco-m93-collection-v1\",\"runId\":"+diagnostics::Json(view.current.runId)+",\"pid\":"+std::to_string(view.current.pid)+",\"nonce\":"+diagnostics::Json(view.current.nonce)+",\"previousRunId\":"+diagnostics::Json(view.previous.runId)+",\"dashboardOutcome\":"+diagnostics::Json(trace.DashboardStatus())+",\"snapshotOnly\":true,\"complete\":"+(ok && count?"true":"false")+",\"startedTicks\":"+std::to_string(begin)+",\"finishedTicks\":"+std::to_string(GetTickCount64())+",\"files\":"+files+"]}\n";
    return diagnostics::WriteAtomic(target+L"\\collection.json",json,false) && ok && count;
}
} }
