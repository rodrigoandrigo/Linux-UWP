/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include "elf32_probe.h"
#include "process_diagnostics.h"
#include "programs/m41_probe_image.h"
#include <sstream>
#include <cstdio>
#include <objbase.h>
namespace moco { namespace uwp {
static_assert(offsetof(Elf32ProbeState,hostGsBase)==136&&offsetof(Elf32ProbeState,guestGsBase)==144,"M41 GS leaf ABI");
struct M41TlsWorker {
    unsigned cs=0,stage=0,tid=0,self=0,observedSelf=0,canary=0,observedCanary=0,counter=0,exception=0;
    std::uint64_t before=0,after=0;bool restored=false,attempted=false;
    std::string Json()const{return "{\"cs\":"+std::to_string(cs)+",\"stage\":"+std::to_string(stage)+",\"threadId\":"+std::to_string(tid)+",\"tcb\":"+std::to_string(self)+",\"observedSelf\":"+std::to_string(observedSelf)+",\"canary\":"+std::to_string(canary)+",\"observedCanary\":"+std::to_string(observedCanary)+",\"counter\":"+std::to_string(counter)+",\"instructionException\":"+std::to_string(exception)+",\"gsBefore\":"+std::to_string(before)+",\"gsAfter\":"+std::to_string(after)+",\"attempted\":"+(attempted?"true":"false")+",\"hostRestored\":"+(restored?"true":"false")+"}";}
};
struct M41Result {
    unsigned ownerPid=0,collectorPid=0,selector=0;std::string runId,processRun,collectorRun="-",family="unknown",phase="created",tls="not-tested",exception="not-requested",error="none";
    bool complete=false,baseline=false,recovered=false,collected=false,traceSeen=false,traceValid=false,forcedTlsPolicy=false;
    std::uint64_t faultCode=0,faultCs=0,faultIp=0,faultSp=0,expectedIp=0,stackLow=0,stackHigh=0;std::array<M41TlsWorker,2> workers{};
    std::string State()const{
        std::ostringstream s;s<<"MOCO_M41_STATE_V1 "<<ownerPid<<' '<<collectorPid<<' '<<runId<<' '<<processRun<<' '<<collectorRun<<' '<<family<<' '<<phase<<' '<<tls<<' '<<exception<<' '<<error<<' '<<selector<<' '<<complete<<' '<<baseline<<' '<<recovered<<' '<<collected<<' '<<traceSeen<<' '<<traceValid<<' '<<faultCode<<' '<<faultCs<<' '<<faultIp<<' '<<faultSp<<' '<<expectedIp<<' '<<stackLow<<' '<<stackHigh<<' '<<forcedTlsPolicy;
        for(const auto& w:workers)s<<' '<<w.cs<<' '<<w.stage<<' '<<w.tid<<' '<<w.self<<' '<<w.observedSelf<<' '<<w.canary<<' '<<w.observedCanary<<' '<<w.counter<<' '<<w.exception<<' '<<w.before<<' '<<w.after<<' '<<w.restored<<' '<<w.attempted;
        return s.str()+"\n";
    }
    static bool Parse(const std::string& bytes,M41Result& out){
        if(bytes.size()>8192)return false;M41Result r;std::string magic,extra;std::istringstream s(bytes);
        if(!(s>>magic>>r.ownerPid>>r.collectorPid>>r.runId>>r.processRun>>r.collectorRun>>r.family>>r.phase>>r.tls>>r.exception>>r.error>>r.selector>>r.complete>>r.baseline>>r.recovered>>r.collected>>r.traceSeen>>r.traceValid>>r.faultCode>>r.faultCs>>r.faultIp>>r.faultSp>>r.expectedIp>>r.stackLow>>r.stackHigh>>r.forcedTlsPolicy)||magic!="MOCO_M41_STATE_V1"||!r.ownerPid)return false;
        for(const auto* token:{&r.runId,&r.processRun,&r.collectorRun,&r.family,&r.phase,&r.tls,&r.exception,&r.error})if(!ProcessDiagnostics::Token(*token))return false;
        if(r.phase!="created"&&r.phase!="tls-gs0-armed"&&r.phase!="tls-gs0-complete"&&r.phase!="exception-i386-armed"&&r.phase!="complete"&&r.phase!="collected-new-opening")return false;
        if(r.collected&&(!r.complete||r.collectorRun=="-"||r.collectorRun==r.processRun))return false;
        for(auto& w:r.workers)if(!(s>>w.cs>>w.stage>>w.tid>>w.self>>w.observedSelf>>w.canary>>w.observedCanary>>w.counter>>w.exception>>w.before>>w.after>>w.restored>>w.attempted))return false;
        if(s>>extra)return false;if(r.recovered&&(!r.complete||r.collected||r.faultCode!=EXCEPTION_ILLEGAL_INSTRUCTION||r.faultCs!=r.selector||!r.traceSeen||!r.traceValid))return false;out=r;return true;
    }
    std::string Json()const{
        const auto b=[](bool v){return v?"true":"false";};const auto log=diagnostics::Snapshot();
        return "{\"schema\":\"moco-m41-probe-v1\",\"milestone\":\"M41\",\"ownerPid\":"+std::to_string(ownerPid)+",\"collectorPid\":"+std::to_string(collectorPid)+",\"runId\":"+diagnostics::Json(runId)+",\"ownerProcessRun\":"+diagnostics::Json(processRun)+",\"collectorProcessRun\":"+diagnostics::Json(collectorRun)+",\"deviceFamily\":"+diagnostics::Json(family)+",\"phase\":"+diagnostics::Json(phase)+",\"complete\":"+b(complete)+",\"baselinePassed\":"+b(baseline)+",\"collectedAfterNewOpening\":"+b(collected)+",\"sameProcessRecovery\":"+b(recovered&&!collected)+",\"linuxI386Ready\":false,\"machineEmulation\":false,\"kernelBooted\":false,\"disksModified\":false,\"hardwareExecuted\":"+b(baseline&&family=="Windows.Xbox")+",\"tlsGs0Outcome\":"+diagnostics::Json(tls)+",\"forcedTlsPolicy\":"+b(forcedTlsPolicy)+",\"linuxGsTcbProbePassed\":"+b(tls=="passed")+",\"glibcTlsIntegrated\":false,\"exceptionOutcome\":"+diagnostics::Json(exception)+",\"i386ExceptionRecoveryValidated\":"+b(recovered)+",\"handlerEntryObserved\":"+b(traceSeen)+",\"handlerTraceValid\":"+b(traceValid)+",\"faultCode\":"+std::to_string(faultCode)+",\"faultCs\":"+std::to_string(faultCs)+",\"faultIp\":"+std::to_string(faultIp)+",\"faultSp\":"+std::to_string(faultSp)+",\"code32Selector\":"+std::to_string(selector)+",\"workers\":["+workers[0].Json()+","+workers[1].Json()+"],\"logCallbacks\":"+std::to_string(log.callbacks)+",\"logErrors\":"+std::to_string(log.errors)+",\"error\":"+diagnostics::Json(error)+"}\n";
    }
};
namespace m41detail {
inline std::string RunId(){GUID id{};if(FAILED(CoCreateGuid(&id)))return {};char text[48]{};std::snprintf(text,sizeof text,"%08lx-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x",id.Data1,id.Data2,id.Data3,id.Data4[0],id.Data4[1],id.Data4[2],id.Data4[3],id.Data4[4],id.Data4[5],id.Data4[6],id.Data4[7]);return text;}
inline const std::string& ProcessRun(){static const auto id=RunId();return id;}
inline bool Save(const std::wstring& path,const M41Result& r){const bool ok=diagnostics::WriteAtomic(path+L".json",r.Json())&&diagnostics::WriteAtomic(path+L".state",r.State());diagnostics::Flush();return ok;}
// Correlation checksum, not a security primitive.
inline std::uint64_t Tag(const std::string& text){std::uint64_t n=14695981039346656037ULL;for(unsigned char c:text){n^=c;n*=1099511628211ULL;}return n;}
inline bool Preserve(const std::wstring& path,const std::wstring& suffix){
    std::string bytes;if(!diagnostics::ReadBounded(path,bytes,1024*1024))return GetLastError()==ERROR_FILE_NOT_FOUND||GetLastError()==ERROR_PATH_NOT_FOUND;
    const auto target=path+L"."+suffix+L"."+std::to_wstring(Tag(bytes));std::string existing;
    if(diagnostics::ReadBounded(target,existing,1024*1024))return bytes==existing;
    return diagnostics::WriteAtomic(target,bytes,false);
}
struct Trace {std::uint64_t magic=0x4d34314558434550ULL,version=1,pid=0,tag=0,tid=0,code=0,cs=0,ip=0,sp=0;};
struct Sink {HANDLE file=INVALID_HANDLE_VALUE;Trace trace;};
inline Sink*& CurrentSink(){static thread_local Sink* sink=nullptr;return sink;}
inline void Observe(const EXCEPTION_RECORD* e,const CONTEXT* c){
    auto s=CurrentSink();if(!s||s->file==INVALID_HANDLE_VALUE||s->trace.code)return;
    s->trace.tid=GetCurrentThreadId();s->trace.code=e->ExceptionCode;s->trace.cs=c->SegCs;s->trace.ip=c->Rip;s->trace.sp=c->Rsp;
    DWORD n=0;WriteFile(s->file,&s->trace,sizeof s->trace,&n,nullptr);FlushFileBuffers(s->file);
}
inline bool TraceRead(const std::wstring& path,M41Result& r){
    std::string bytes;if(!diagnostics::ReadBounded(path+L".trace",bytes,sizeof(Trace)))return false;
    if(bytes.empty()){r.traceValid=true;return true;}
    if(bytes.size()!=sizeof(Trace))return false;Trace t;std::memcpy(&t,bytes.data(),sizeof t);
    if(t.magic!=0x4d34314558434550ULL||t.version!=1||t.pid!=r.ownerPid||t.tag!=Tag(r.runId)||!t.tid||t.code!=EXCEPTION_ILLEGAL_INSTRUCTION||t.cs!=r.selector||t.ip!=r.expectedIp||t.sp<r.stackLow||t.sp>r.stackHigh)return false;
    r.traceSeen=r.traceValid=true;r.faultCode=t.code;r.faultCs=t.cs;r.faultIp=t.ip;r.faultSp=t.sp;return true;
}
inline bool Fixture(const std::string& data,unsigned& off,unsigned& size){
    if(data.size()!=sizeof(m41fixture::Image)||std::memcmp(data.data(),m41fixture::Image,data.size()))return false;
    unsigned ph=0;std::memcpy(&ph,data.data()+28,4);std::memcpy(&off,data.data()+ph+4,4);std::memcpy(&size,data.data()+ph+16,4);
    return ph<=data.size()-32&&off<=data.size()&&size<=data.size()-off&&size<=4096;
}
struct Arena {
    NativeRegion code,memory;Elf32ProbeState* state=nullptr;std::uintptr_t begin=0,end=0;
    bool Prepare(const std::string& data,unsigned off,unsigned size){
        if(!elf32detail::AllocateLow(code,65536)||!elf32detail::AllocateLow(memory,512*1024)||!code.Write(4096,data.data()+off,size)||!code.Protect(0,65536,NativeRegion::Access::None)||!code.Protect(4096,4096,NativeRegion::Access::ExecuteRead)||!memory.Protect(0,4096,NativeRegion::Access::None)||!memory.Protect(512*1024-4096,4096,NativeRegion::Access::None))return false;
        state=new(static_cast<unsigned char*>(memory.Base())+4096)Elf32ProbeState;
        state->lowLimit=reinterpret_cast<std::uintptr_t>(memory.Base())+8192;state->lowTop=reinterpret_cast<std::uintptr_t>(memory.Base())+512*1024-4096;
        state->bridge=static_cast<unsigned>(reinterpret_cast<std::uintptr_t>(code.Base())+m41fixture::m41_return);
        begin=reinterpret_cast<std::uintptr_t>(code.Base())+4096;end=begin+size;
        return code.RegisterModule({{begin,end}},8192,reinterpret_cast<void*>(&elf32detail::Moco32ProbeException),state);
    }
    std::uintptr_t Entry(unsigned value)const{return begin-4096+value;}
};
inline void TlsWorker(Arena& a,M41TlsWorker& r,unsigned selector,unsigned index,bool forceBlocked){
    r.tid=GetCurrentThreadId();r.before=__readgsqword(0x30);Elf32Worker ability;elf32detail::GsLeaf(&ability);r.exception=ability.gsInstructionException;
    r.self=static_cast<unsigned>(reinterpret_cast<std::uintptr_t>(a.memory.Base())+4608+index*128);r.canary=0x4d410100+index*0x101;
    const auto desc=Moco32Selector(static_cast<unsigned>(Moco32Segments()>>48));
    if((static_cast<unsigned>(desc)&0xfc00)!=0xf000||(desc>>32)!=0xffffffff)ability.gsSameBase=false;
    if(forceBlocked||!ability.gsSameBase||ability.gsInstructionBase!=r.before){r.after=__readgsqword(0x30);r.restored=r.after==r.before;return;}
    auto tcb=reinterpret_cast<unsigned*>(static_cast<std::uintptr_t>(r.self));tcb[0]=r.self;tcb[1]=0;tcb[2]=r.self;tcb[3]=1;tcb[16]=r.canary;tcb[17]=0;tcb[18]=r.tid;
    auto& s=*a.state;s.code32=static_cast<std::uint16_t>(selector);elf32detail::Active active{&s,a.begin,a.end};elf32detail::Current()=&active;
    const auto tib=reinterpret_cast<NT_TIB*>(r.before);const auto base=tib->StackBase;const auto segments=Moco32Segments();r.attempted=true;r.restored=true;
    for(unsigned round=0;round<2;++round){
        const auto limit=tib->StackLimit;s.guestGsBase=r.self;Moco32Enter(&s,a.Entry(m41fixture::m41_gs0));s.guestGsBase=0;
        r.cs=s.cs;r.stage=s.stage;r.observedSelf=s.unused;r.observedCanary=s.observed;r.counter=s.counter;
        r.restored=r.restored&&__readgsqword(0x30)==r.before&&tib->StackBase==base&&tib->StackLimit==limit&&Moco32Segments()==segments;
        if(!r.restored||s.stage!=7||s.cs!=selector||r.observedSelf!=r.self||r.observedCanary!=r.canary||r.counter!=round+1)break;
    }
    elf32detail::Current()=nullptr;r.after=__readgsqword(0x30);
}
}
// Collection never re-executes a pending probe or changes its originating family.
inline bool CollectM41(const std::wstring& path,const std::string& run,M41Result& r){
    std::string bytes;if(!diagnostics::ReadBounded(path+L".state",bytes)||!M41Result::Parse(bytes,r))return false;
    if(r.complete||(r.ownerPid==GetCurrentProcessId()&&r.processRun==run))return true;
    const std::wstring suffix(r.runId.begin(),r.runId.end());
    if(!m41detail::Preserve(path+L".state",suffix)||!m41detail::Preserve(path+L".json",suffix))return false;
    r.collectorPid=GetCurrentProcessId();r.collectorRun=run;r.collected=true;r.complete=true;r.recovered=false;
    if(r.phase=="exception-i386-armed"){
        r.traceValid=m41detail::TraceRead(path,r);r.exception=r.traceSeen?"handler-observed-no-return":"no-recovery-checkpoint";
        if(!r.traceValid)r.error="trace-missing-or-invalid";
    }else if(r.phase=="tls-gs0-armed"){r.tls="interrupted-no-return";r.error="tls-process-ended-before-return";}else{r.error="process-ended-before-probe-completion";}
    r.phase="collected-new-opening";diagnostics::Emit("m41","collected pending probe after new opening; cause of prior process end not inferred");return m41detail::Save(path,r);
}
inline M41Result RunM41(const std::wstring& m40Fixture,const std::wstring& fixture,const std::wstring& path,const std::string& family,bool injectException,bool forceTlsBlocked=false){
    M41Result r;r.ownerPid=GetCurrentProcessId();r.runId=m41detail::RunId();r.processRun=m41detail::ProcessRun();r.family=family;r.forcedTlsPolicy=forceTlsBlocked;
    std::string prior;if(diagnostics::ReadBounded(path+L".state",prior)){
        M41Result old;if(!M41Result::Parse(prior,old)||!old.complete){r.error="pending-or-invalid-state-preserved";return r;}
        const std::wstring suffix(old.runId.begin(),old.runId.end());
        if(!m41detail::Preserve(path+L".json",suffix)||!m41detail::Preserve(path+L".state",suffix)||!m41detail::Preserve(path+L".trace",suffix)||!m41detail::Preserve(path+L".baseline.json",suffix)){r.error="archive-failed";return r;}
    }
    if(r.runId.empty()||!m41detail::Save(path,r)){r.error="initial-report-not-persisted";return r;}
    std::string data;unsigned off=0,size=0;
    if(!diagnostics::ReadBounded(fixture,data,65536)||!m41detail::Fixture(data,off,size)){r.complete=true;r.error="fixture-rejected";m41detail::Save(path,r);return r;}
    const auto baseline=RunElf32Probe(m40Fixture,[&](const Elf32ProbeResult& b){diagnostics::WriteAtomic(path+L".baseline.json",b.Json(family));});
    r.baseline=baseline.complete&&baseline.collectionPassed&&baseline.arithmeticSupported;r.selector=baseline.selector;
    if(!r.baseline){r.complete=true;r.error="baseline-unavailable";m41detail::Save(path,r);return r;}
    m41detail::Arena a;if(!a.Prepare(data,off,size)){r.complete=true;r.error="native-regions-unavailable";m41detail::Save(path,r);return r;}
    r.phase="tls-gs0-armed";if(!m41detail::Save(path,r)){r.error="tls-checkpoint-failed";return r;}
    diagnostics::Emit("m41","GS:0 stage armed; native base control required; no emulation");diagnostics::Flush();
    for(unsigned i=0;i<2;++i){std::thread worker([&]{m41detail::TlsWorker(a,r.workers[i],r.selector,i,forceTlsBlocked);});worker.join();}
    r.tls="passed";
    for(const auto& w:r.workers){if(!w.attempted){if(r.tls!="failed")r.tls="blocked-native-gs-base";}else if(!w.restored||w.cs!=r.selector||w.stage!=7||w.self!=w.observedSelf||w.canary!=w.observedCanary||w.counter!=2)r.tls="failed";}
    if(r.tls=="blocked-native-gs-base"&&(r.workers[0].attempted||r.workers[1].attempted))r.tls="partial-native-gs-base";
    r.phase="tls-gs0-complete";if(!m41detail::Save(path,r)){r.error="tls-result-not-persisted";return r;}
    for(const auto& w:r.workers)if(!w.restored){r.complete=true;r.error="host-context-not-restored";m41detail::Save(path,r);return r;}
    if(!injectException){r.phase="complete";r.complete=true;m41detail::Save(path,r);return r;}
    m41detail::Sink sink;sink.trace.pid=r.ownerPid;sink.trace.tag=m41detail::Tag(r.runId);
    sink.file=CreateFileFromAppW((path+L".trace").c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL|FILE_FLAG_WRITE_THROUGH,nullptr);
    if(sink.file==INVALID_HANDLE_VALUE){r.complete=true;r.error="trace-open-failed";m41detail::Save(path,r);return r;}
    r.phase="exception-i386-armed";r.exception="armed";r.expectedIp=a.Entry(m41fixture::m41_ud2);r.stackLow=a.state->lowLimit;r.stackHigh=a.state->lowTop;
    if(!m41detail::Save(path,r)){CloseHandle(sink.file);r.error="exception-checkpoint-failed";return r;}
    diagnostics::Emit("m41","i386 UD2 armed after durable checkpoint; isolated process may end; no session or disks active");diagnostics::Flush();
    std::thread faultWorker([&]{
        auto& s=*a.state;s.guestGsBase=0;s.stage=s.fault=s.faultCs=0;s.code32=static_cast<std::uint16_t>(r.selector);
        elf32detail::Active active{&s,a.begin,a.end,true,m41detail::Observe};elf32detail::Current()=&active;m41detail::CurrentSink()=&sink;
        const auto gs=__readgsqword(0x30),segments=Moco32Segments();
        const auto tib=reinterpret_cast<NT_TIB*>(gs);const auto hostBase=tib->StackBase,hostLimit=tib->StackLimit;
        Moco32Enter(&s,a.Entry(m41fixture::m41_fault));
        r.recovered=s.stage==8&&s.fault==EXCEPTION_ILLEGAL_INSTRUCTION&&s.faultCs==r.selector&&s.faultIp==r.expectedIp&&s.faultSp>=r.stackLow&&s.faultSp<=r.stackHigh&&__readgsqword(0x30)==gs&&Moco32Segments()==segments&&tib->StackBase==hostBase&&tib->StackLimit==hostLimit;
        m41detail::CurrentSink()=nullptr;elf32detail::Current()=nullptr;
    });faultWorker.join();CloseHandle(sink.file);
    r.traceValid=m41detail::TraceRead(path,r);r.recovered=r.recovered&&r.traceSeen&&r.traceValid;
    r.exception=r.recovered?"recovered-same-process":"returned-without-recovery-proof";r.phase="complete";r.complete=true;m41detail::Save(path,r);return r;
}
} }
