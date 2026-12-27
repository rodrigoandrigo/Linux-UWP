/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include "native_region.h"
#include "native_fs_probe.h"
#include "diagnostic_files.h"
#include "diagnostic_log.h"
#include "programs/elf32_probe_image.h"
#include <cstring>
#include <functional>
#include <atomic>
namespace moco { namespace uwp {
struct Elf32ProbeState {
    std::uint32_t bridge=0;std::uint16_t hostCs=0,hostSs=0;
    std::uint64_t hostRsp=0,hostRip=0,stackBase=0,stackLimit=0,lowTop=0;
    std::uint32_t stage=0,cs=0,arithmetic=0,anchor=0,canary=0,observed=0,counter=0,unused=0;
    std::uint16_t code32=0,padding=0;std::uint32_t gs=0;
    std::uint64_t flags=0;std::uint32_t fault=0,faultCs=0;std::uint64_t faultIp=0,faultSp=0,unused2=0,lowLimit=0;
    std::uint64_t hostGsBase=0,guestGsBase=0;
};
static_assert(offsetof(Elf32ProbeState,stage)==48 && offsetof(Elf32ProbeState,canary)==64 && offsetof(Elf32ProbeState,code32)==80 && offsetof(Elf32ProbeState,flags)==88 && offsetof(Elf32ProbeState,lowLimit)==128,"ELF32 leaf ABI");
static_assert(offsetof(NT_TIB,ArbitraryUserPointer)==0x28,"Native GS anchor ABI");
extern "C" std::uint64_t Moco32Selector(unsigned);
extern "C" std::uint64_t Moco32Segments();
extern "C" void Moco32Enter(Elf32ProbeState*,std::uintptr_t);
extern "C" void Moco32EnterEnd();
extern "C" void Moco32GsSameBase(std::uint64_t*);
extern "C" void Moco32GsSameBaseEnd();
struct Elf32Phase {
    std::uint32_t stage=0,cs=0,value=0,anchor=0,canary=0,counter=0,exception=0,faultCs=0;
    std::uint64_t faultIp=0,faultSp=0;bool restored=false;
    std::string Json()const {
        return "{\"stage\":"+std::to_string(stage)+",\"cs\":"+std::to_string(cs)+",\"arithmetic\":"+std::to_string(value)+",\"tlsOffset\":"+std::to_string(anchor)+",\"tlsCanary\":"+std::to_string(canary)+",\"tlsCounter\":"+std::to_string(counter)+",\"exception\":"+std::to_string(exception)+",\"faultCs\":"+std::to_string(faultCs)+",\"faultIp\":"+std::to_string(faultIp)+",\"faultSp\":"+std::to_string(faultSp)+",\"hostRestored\":"+(restored?"true":"false")+"}";
    }
};
struct Elf32Worker {
    DWORD id=0,gsInstructionException=0;std::uint64_t gsBefore=0,gsAfter=0,gsInstructionBase=0;
    std::uint32_t address=0,expectedCanary=0;bool gsDescriptorUsable=false,gsSameBase=false;
    std::array<Elf32Phase,4> phases{};
    std::string Json()const {
        std::string j="{\"threadId\":"+std::to_string(id)+",\"stateAddress\":"+std::to_string(address)+",\"expectedCanary\":"+std::to_string(expectedCanary)+",\"gsBefore\":"+std::to_string(gsBefore)+",\"gsAfter\":"+std::to_string(gsAfter)+",\"gsDescriptorUsable\":"+(gsDescriptorUsable?"true":"false")+",\"gsSameBaseInstruction\":"+(gsSameBase?"true":"false")+",\"gsInstructionException\":"+std::to_string(gsInstructionException)+",\"gsInstructionBase\":"+std::to_string(gsInstructionBase)+",\"phases\":[";
        for(std::size_t i=0;i<phases.size();++i){if(i)j+=",";j+=phases[i].Json();}return j+"]}";
    }
};
struct Elf32ProbeResult {
    bool complete=false,assetsLoaded=false,attempted=false,collectionPassed=false,arithmeticSupported=false,hostGsTlsSupported=false,hostGuardPassed=false;
    std::uint64_t segments=0;unsigned selector=0;std::vector<std::pair<unsigned,std::uint64_t>> descriptors;
    FsProbeResult fs;std::array<Elf32Worker,2> workers{};std::string error;
    std::string Json(const std::string& family)const {
        const auto b=[](bool v){return v?"true":"false";};
        const auto logs=diagnostics::Snapshot();
        std::string j="{\"schema\":\"moco-elf32-probe-v1\",\"milestone\":\"M40\",\"deviceFamily\":"+diagnostics::Json(family)+",\"machineEmulation\":false,\"linuxSyscallsExecuted\":false,\"linuxI386Ready\":false,\"linuxGsTcbConfigured\":false,\"tlsContract\":\"Native GS:computed-offset -> private canary using low 32 host GS base bits; not Linux GS:0\",\"sameBaseGsInstructionOnly\":true,\"gsBaseModified\":false,\"i386ExceptionRecoveryValidated\":false,\"faultInjectionMode\":\"x64-only\",\"complete\":"+b(complete)+",\"assetsLoaded\":"+b(assetsLoaded)+",\"attempted\":"+b(attempted)+",\"collectionPassed\":"+b(collectionPassed)+",\"arithmeticSupported\":"+b(arithmeticSupported)+",\"hostGsTlsSupported\":"+b(hostGsTlsSupported)+",\"host64ExceptionGuardPassed\":"+b(hostGuardPassed)+",\"hardwareExecuted\":"+b(attempted&&family=="Windows.Xbox")+",\"hostSegments\":"+std::to_string(segments)+",\"code32Selector\":"+std::to_string(selector)+",\"nativeFsAvailable\":"+b(fs.available)+","+FsProbeMetadataJson(fs)+",\"descriptors\":[";
        for(std::size_t i=0;i<descriptors.size();++i){if(i)j+=",";j+="{\"selector\":"+std::to_string(descriptors[i].first)+",\"larAndLimit\":"+std::to_string(descriptors[i].second)+"}";}
        j+="],\"processId\":"+std::to_string(GetCurrentProcessId())+",\"logRecords\":"+std::to_string(logs.records)+",\"logCallbacks\":"+std::to_string(logs.callbacks)+",\"logErrors\":"+std::to_string(logs.errors)+",\"workers\":["+workers[0].Json()+","+workers[1].Json()+"],\"error\":"+diagnostics::Json(error)+"}\n";return j;
    }
};
inline bool Elf32FixtureValid(const std::string& bytes,std::uint32_t& offset,std::uint32_t& vaddr,std::uint32_t& count) {
    // Only our exact bounded fixture is executable; this is not a general ELF32 loader.
    if(bytes.size()!=sizeof(elf32fixture::Image)||std::memcmp(bytes.data(),elf32fixture::Image,bytes.size()))return false;
    const auto word=[&](std::size_t n){std::uint16_t v;std::memcpy(&v,bytes.data()+n,2);return v;};
    const auto dword=[&](std::size_t n){std::uint32_t v;std::memcpy(&v,bytes.data()+n,4);return v;};
    if(bytes.size()<84||std::memcmp(bytes.data(),"\177ELF\1\1\1",7)||word(16)!=2||word(18)!=3||word(40)!=52||word(42)!=32||word(44)!=1||dword(24)!=elf32fixture::probe32_entry)return false;
    const auto p=dword(28);if(p>bytes.size()-32||dword(p)!=1||dword(p+24)!=5)return false;
    offset=dword(p+4);vaddr=dword(p+8);count=dword(p+16);
    return vaddr==4096&&count>0&&count==dword(p+20)&&offset<=bytes.size()&&count<=bytes.size()-offset&&count<=4096&&elf32fixture::probe64_return>=vaddr&&elf32fixture::probe64_return<vaddr+count;
}
namespace elf32detail {
struct Active {Elf32ProbeState* state=nullptr;std::uintptr_t begin=0,end=0;bool allowCompatFault=false;void(*observe)(const EXCEPTION_RECORD*,const CONTEXT*)=nullptr;};
inline Active*& Current(){static thread_local Active* current=nullptr;return current;}
inline LONG CALLBACK Fault(EXCEPTION_POINTERS* info){
    const auto a=Current();if(!a||!a->state)return EXCEPTION_CONTINUE_SEARCH;
    auto& s=*a->state;const auto ip=info->ContextRecord->Rip;
    const bool guest=ip>=a->begin&&ip<a->end;
    const bool gate=ip>=reinterpret_cast<std::uintptr_t>(&Moco32Enter)&&ip<reinterpret_cast<std::uintptr_t>(&Moco32EnterEnd);
    const auto code=info->ExceptionRecord->ExceptionCode;
    if((!guest&&!gate)||!s.hostRsp||s.fault||(code!=EXCEPTION_ACCESS_VIOLATION&&code!=EXCEPTION_ILLEGAL_INSTRUCTION&&code!=EXCEPTION_PRIV_INSTRUCTION))return EXCEPTION_CONTINUE_SEARCH;
    // Windows x64 exception dispatch from a compatibility-mode CS is not
    // established. Never claim this native x64 router recovers i386 faults.
    if(info->ContextRecord->SegCs==s.code32&&!a->allowCompatFault)return EXCEPTION_CONTINUE_SEARCH;
    if(a->observe)a->observe(info->ExceptionRecord,info->ContextRecord);
    s.fault=code;s.faultCs=info->ContextRecord->SegCs;s.faultIp=ip;s.faultSp=info->ContextRecord->Rsp;
    auto& c=*info->ContextRecord;c.Rip=s.hostRip;c.Rsp=s.hostRsp;c.Rbx=reinterpret_cast<std::uintptr_t>(&s);c.SegCs=s.hostCs;c.SegSs=s.hostSs;c.EFlags=static_cast<DWORD>(s.flags);c.ContextFlags|=CONTEXT_CONTROL|CONTEXT_INTEGER;
    return EXCEPTION_CONTINUE_EXECUTION;
}
extern "C" inline EXCEPTION_DISPOSITION Moco32ProbeException(EXCEPTION_RECORD* record,void*,CONTEXT* context,DISPATCHER_CONTEXT*) {
    if(record->ExceptionFlags&EXCEPTION_UNWINDING)return ExceptionContinueSearch;
    EXCEPTION_POINTERS info{record,context};return Fault(&info)==EXCEPTION_CONTINUE_EXECUTION?ExceptionContinueExecution:ExceptionContinueSearch;
}
inline void GsLeaf(Elf32Worker* r){
    __try{Moco32GsSameBase(&r->gsInstructionBase);r->gsSameBase=true;}
    __except((reinterpret_cast<std::uintptr_t>(GetExceptionInformation()->ExceptionRecord->ExceptionAddress)>=reinterpret_cast<std::uintptr_t>(&Moco32GsSameBase)&&reinterpret_cast<std::uintptr_t>(GetExceptionInformation()->ExceptionRecord->ExceptionAddress)<reinterpret_cast<std::uintptr_t>(&Moco32GsSameBaseEnd))?EXCEPTION_EXECUTE_HANDLER:EXCEPTION_CONTINUE_SEARCH){r->gsInstructionException=GetExceptionCode();}
}
inline bool AllocateLow(NativeRegion& r,std::size_t bytes){
    for(std::uintptr_t at=0x18000000;at<0x70000000;at+=0x1000000)if(r.Allocate(bytes,at))return true;return false;
}
inline void Worker(Elf32Worker& result,Elf32ProbeState& state,std::uintptr_t begin,std::uintptr_t end,unsigned selector,std::atomic<unsigned>& ready,std::atomic<bool>& go){
    result.id=GetCurrentThreadId();result.gsBefore=__readgsqword(0x30);GsLeaf(&result);
    result.address=static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(&state));result.expectedCanary=state.canary;
    auto tib=reinterpret_cast<NT_TIB*>(result.gsBefore);const auto anchor=tib->ArbitraryUserPointer;
    const auto oldBase=tib->StackBase;auto oldLimit=tib->StackLimit;MEMORY_BASIC_INFORMATION hostStack{};VirtualQuery(static_cast<unsigned char*>(oldBase)-1,&hostStack,sizeof hostStack);const auto oldSegments=Moco32Segments();
    const auto descriptor=Moco32Selector(static_cast<unsigned>(oldSegments>>48));
    const auto rights=static_cast<std::uint32_t>(descriptor);
    state.anchor=static_cast<std::uint32_t>(result.address+64-static_cast<std::uint32_t>(result.gsBefore));
    result.gsDescriptorUsable=(rights&0xfc00)==0xf000&&(descriptor>>32)==0xffffffff&&state.anchor<=0xfffffff7;
    if(result.gsSameBase&&result.gsInstructionBase!=result.gsBefore)result.gsDescriptorUsable=false;
    ready.fetch_add(1);while(!go.load())std::this_thread::yield();
    Active active{&state,begin,end};Current()=&active;
    for(unsigned i=0;i<4;++i){
        if(i>=2&&!result.gsDescriptorUsable)break;
        auto& p=result.phases[i];
        if(i==1){
            const auto injected=ProbeFsOnCurrentThread(1);
            p.exception=injected.exception;p.stage=injected.exception==EXCEPTION_ILLEGAL_INSTRUCTION?5:0;
            p.cs=p.faultCs=static_cast<std::uint32_t>(oldSegments&0xffff);
        }else{
            state.stage=state.fault=state.faultCs=0;state.faultIp=state.faultSp=0;state.code32=static_cast<std::uint16_t>(selector);
            diagnostics::Emit("elf32","worker="+std::to_string(result.id)+"; phase="+std::to_string(i)+"; armed");diagnostics::Flush();
            oldLimit=tib->StackLimit;
            Moco32Enter(&state,begin-4096+(i==0?elf32fixture::probe32_entry:elf32fixture::probe32_tls));
            p.stage=state.stage;p.cs=state.cs;p.value=state.arithmetic;p.anchor=state.anchor;p.canary=state.observed;p.counter=state.counter;p.exception=state.fault;p.faultCs=state.faultCs;p.faultIp=state.faultIp;p.faultSp=state.faultSp;
        }
        // The x64 SEH dispatcher may legitimately commit more of its own stack.
        if(i==1&&tib->StackBase==oldBase&&tib->StackLimit<=oldLimit&&tib->StackLimit>=hostStack.AllocationBase)oldLimit=tib->StackLimit;
        p.restored=__readgsqword(0x30)==result.gsBefore&&tib->StackBase==oldBase&&tib->StackLimit==oldLimit&&tib->ArbitraryUserPointer==anchor&&Moco32Segments()==oldSegments;
        if(!p.restored)diagnostics::Emit("elf32","restore detail; segments_before="+std::to_string(oldSegments)+"; after="+std::to_string(Moco32Segments())+"; stack="+std::to_string(tib->StackBase==oldBase&&tib->StackLimit==oldLimit)+"; anchor="+std::to_string(tib->ArbitraryUserPointer==anchor));
        diagnostics::Emit("elf32","worker="+std::to_string(result.id)+"; phase="+std::to_string(i)+"; exception="+std::to_string(p.exception)+"; stage="+std::to_string(p.stage)+"; restored="+std::to_string(p.restored));diagnostics::Flush();
        if(!p.restored)break;
        // Verify exception recovery before attempting the GS memory access.
        if(i==0&&(p.exception||p.stage!=2||p.cs!=selector||p.value!=0x12340001))break;
        if(i==1&&(p.exception!=EXCEPTION_ILLEGAL_INSTRUCTION||p.stage!=5||p.faultCs!=(oldSegments&0xffff)))break;
    }
    Current()=nullptr;result.gsAfter=__readgsqword(0x30);
}
}
inline Elf32ProbeResult RunElf32Probe(const std::wstring& fixture,const std::function<void(const Elf32ProbeResult&)>& checkpoint={},bool inspectOnly=false){
    Elf32ProbeResult r;const auto save=[&]{if(checkpoint)checkpoint(r);};save();
    std::string bytes;std::uint32_t offset=0,vaddr=0,count=0;
    if(!diagnostics::ReadBounded(fixture,bytes,65536)||!Elf32FixtureValid(bytes,offset,vaddr,count)){r.complete=true;r.error="ELF32 fixture rejected before execution";save();return r;}
    r.assetsLoaded=true;r.fs=ProbeNativeFs();r.segments=Moco32Segments();
    for(unsigned s=3;s<256;s+=8){const auto descriptor=Moco32Selector(s);r.descriptors.emplace_back(s,descriptor);const auto rights=static_cast<std::uint32_t>(descriptor);if(!r.selector&&(rights&0xfc00)==0xf800&&(rights&0x600000)==0x400000&&(descriptor>>32)==0xffffffff)r.selector=s;}
    save();
    if(inspectOnly){r.complete=true;r.collectionPassed=true;r.error="Metadata-only inspection; no compatibility-mode transfer attempted";save();return r;}
    if(!r.selector){r.complete=true;r.collectionPassed=true;r.error="No accessible ring-3 32-bit code descriptor; no far transfer attempted";save();return r;}
    NativeRegion code,data0,data1;
    if(!elf32detail::AllocateLow(code,65536)||!elf32detail::AllocateLow(data0,512*1024)||!elf32detail::AllocateLow(data1,512*1024)||!code.Write(vaddr,bytes.data()+offset,count)||!code.Protect(0,65536,NativeRegion::Access::None)||!code.Protect(vaddr,4096,NativeRegion::Access::ExecuteRead)){
        r.complete=true;r.error="Low-address reservation or W^X protection failed";save();return r;
    }
    NativeRegion* memory[]={&data0,&data1};Elf32ProbeState* states[2]{};
    for(unsigned i=0;i<2;++i){
        if(!memory[i]->Protect(0,4096,NativeRegion::Access::None)||!memory[i]->Protect(512*1024-4096,4096,NativeRegion::Access::None)){r.complete=true;r.error="Stack guard protection failed";save();return r;}
        states[i]=reinterpret_cast<Elf32ProbeState*>(static_cast<unsigned char*>(memory[i]->Base())+4096);new(states[i])Elf32ProbeState;
        states[i]->bridge=static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(code.Base())+elf32fixture::probe64_return);states[i]->lowTop=reinterpret_cast<std::uintptr_t>(memory[i]->Base())+512*1024-4096;states[i]->lowLimit=reinterpret_cast<std::uintptr_t>(memory[i]->Base())+8192;states[i]->canary=0x4d40a100+i*0x101;
    }
    FlushInstructionCache(GetCurrentProcess(),code.Base(),code.Size());
    if(!code.RegisterModule({{reinterpret_cast<std::uintptr_t>(code.Base())+vaddr,reinterpret_cast<std::uintptr_t>(code.Base())+vaddr+count}},8192,reinterpret_cast<void*>(&elf32detail::Moco32ProbeException),&r)){r.complete=true;r.error="Existing native unwind router registration failed";save();return r;}
    r.attempted=true;save();diagnostics::Emit("elf32","native leaf armed; two workers; no Linux kernel boot or disk mutation");diagnostics::Flush();
    std::atomic<unsigned> ready{0};std::atomic<bool> go{false};std::vector<std::thread> threads;
    try{for(unsigned i=0;i<2;++i)threads.emplace_back([&,i]{elf32detail::Worker(r.workers[i],*states[i],reinterpret_cast<std::uintptr_t>(code.Base())+vaddr,reinterpret_cast<std::uintptr_t>(code.Base())+vaddr+count,r.selector,ready,go);});while(ready.load()<2)std::this_thread::yield();}
    catch(...){r.error="Worker creation failed";}
    go=true;for(auto& thread:threads)thread.join();
    r.arithmeticSupported=r.hostGuardPassed=r.hostGsTlsSupported=threads.size()==2;
    r.collectionPassed=threads.size()==2;
    for(const auto& w:r.workers){
        r.arithmeticSupported=r.arithmeticSupported&&w.phases[0].stage==2&&!w.phases[0].exception&&w.phases[0].cs==r.selector&&w.phases[0].value==0x12340001;
        r.hostGuardPassed=r.hostGuardPassed&&w.phases[1].stage==5&&w.phases[1].exception==EXCEPTION_ILLEGAL_INSTRUCTION&&w.phases[1].faultCs==(r.segments&0xffff);
        for(unsigned i=0;i<4;++i)if(w.phases[i].stage)r.collectionPassed=r.collectionPassed&&w.phases[i].restored;
        for(unsigned i=2;i<4;++i)r.hostGsTlsSupported=r.hostGsTlsSupported&&w.phases[i].stage==4&&!w.phases[i].exception&&w.phases[i].canary==w.expectedCanary&&w.phases[i].anchor==static_cast<std::uint32_t>(w.address+64-static_cast<std::uint32_t>(w.gsBefore))&&w.phases[i].counter==i-1;
        r.collectionPassed=r.collectionPassed&&w.gsBefore==w.gsAfter;
    }
    r.collectionPassed=r.collectionPassed&&r.workers[0].gsBefore!=r.workers[1].gsBefore;
    if(r.error.empty()&&!r.hostGsTlsSupported)r.error="Compatibility GS canary failed or unavailable; consult per-worker exception. Linux GS:0 TLS remains unconfigured.";
    r.complete=true;save();diagnostics::Emit("elf32","collection="+std::to_string(r.collectionPassed)+"; arithmetic="+std::to_string(r.arithmeticSupported)+"; hostGS="+std::to_string(r.hostGsTlsSupported)+"; Linux GS:0 not configured");return r;
}
} }
