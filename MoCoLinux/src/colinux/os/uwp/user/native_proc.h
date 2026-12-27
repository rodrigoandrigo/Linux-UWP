/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include "external_storage.h"
#include "native_proc_types.h"
#include "backend_inventory.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <functional>
#include <cmath>
#include <iomanip>
#include <map>
#include <mutex>
#include <sstream>
namespace moco { namespace uwp {
// Published only by the cooperative executor. The FUSE worker never traverses
// live task/VM objects and never calls the executor callback.
struct NativeProcTask {
    unsigned tid=0,tgid=0,parent=0,group=0,session=0,uid=0,threads=1,tty=0,exitCode=0;
    std::int32_t foreground=-1;
    char state='R';
    std::uint64_t dispatches=0,serviceCalls=0,cpu=0,retiredCpu=0,start=0,bytes=0,pages=0,peakKiB=0,childCpu=0,switches=0,retiredSwitches=0;
    std::string comm,cmdline,exe;
    std::shared_ptr<const NativeProcFiles> files;
    std::shared_ptr<const NativeProcMaps> maps;
};
struct NativeProcSnapshot {
    std::vector<NativeProcTask> tasks;
    std::uint64_t ticks=0,cpu=0,cpu1=0,bytes=0,birth=0;
    unsigned cpus=1;
    unsigned lastPid=0;
    double load[3]{};
};
class NativeProcView {
    mutable std::mutex mutex_;
    std::shared_ptr<const NativeProcSnapshot> snapshot_=std::make_shared<NativeProcSnapshot>();
    std::shared_ptr<const BackendInventory> backends_=std::make_shared<BackendInventory>();
    const std::uint64_t birth_=std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    const std::chrono::steady_clock::time_point origin_=std::chrono::steady_clock::now();
public:
    void PublishBackends(std::shared_ptr<const BackendInventory> value){std::lock_guard<std::mutex> lock(mutex_);backends_=std::move(value);}
    std::shared_ptr<const BackendInventory> Backends()const{std::lock_guard<std::mutex> lock(mutex_);return backends_;}
    // Callback has strictly scoped lifetime on the native worker, not FUSE.
    std::function<void()> collect;
    std::atomic<unsigned> caller{1000};
    unsigned detailsPid=0; // native worker only; FUSE reads published snapshots.
    std::uint64_t Ticks()const {return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-origin_).count()/10;}
    void Publish(NativeProcSnapshot value) {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto dt=double(value.ticks-snapshot_->ticks)/100;
        unsigned runnable=0;for(const auto& t:snapshot_->tasks)runnable+=t.state=='R';
        const double windows[]={60,300,900};
        for(unsigned i=0;i<3;++i){const auto decay=std::exp(-dt/windows[i]);value.load[i]=snapshot_->load[i]*decay+runnable*(1-decay);}
        value.birth=birth_;value.lastPid=snapshot_->lastPid;for(const auto& t:value.tasks)value.lastPid=(std::max)(value.lastPid,t.tid);
        snapshot_=std::make_shared<NativeProcSnapshot>(std::move(value));
    }
    std::shared_ptr<const NativeProcSnapshot> Snapshot()const {std::lock_guard<std::mutex> lock(mutex_);return snapshot_;}
    void Refresh(unsigned tid) {caller.store(tid);if(collect)collect();}
};
// Reuses the brokered namespace's VFS/FUSE transport. Inodes identify paths;
// content is immutable per open and directory cookies are handled by ExternalFuse.
class NativeProcStorage final:public ExternalStorage {
    std::shared_ptr<NativeProcView> view_;bool system_=false;
    std::map<std::uint64_t,std::string> paths_{{1,""}},handles_;
    std::map<std::string,std::uint64_t> nodes_{{"",1}};
    std::map<std::uint64_t,std::uint64_t> references_;
    std::uint64_t nextNode_=2,nextHandle_=1;
    struct File {bool directory=false,link=false;unsigned uid=0;std::string data;};
    static bool Number(const std::string& s,unsigned& n) {n=0;if(s.empty()||s.size()>10)return false;for(auto c:s){if(c<'0'||c>'9'||n>214748364)return false;n=n*10+c-'0';}return n!=0;}
    static std::string Name(const std::string& path){const auto p=path.rfind('/');return p==std::string::npos?path:path.substr(p+1);}
    std::string ResolveSelf(const std::string& path,const NativeProcSnapshot& s)const {
        const auto tid=view_->caller.load();unsigned tgid=tid;for(const auto& t:s.tasks)if(t.tid==tid){tgid=t.tgid;break;}
        if(path=="self")return std::to_string(tgid);
        if(path=="thread-self")return std::to_string(tgid)+"/task/"+std::to_string(tid);
        return {};
    }
    bool FileAt(const std::string& path,const NativeProcSnapshot& s,File& f)const {
        const auto inventory=view_->Backends();const auto found=inventory->entries.find(std::string(system_?"sys/":"proc/")+path);
        if(found!=inventory->entries.end()){const auto& e=found->second;f={};f.directory=e.directory;f.link=e.link;f.data=e.read?e.read():e.text;return true;}
        if(system_ && !path.empty())return false;
        f={};if(path.empty()){f.directory=true;return true;}
        if(path=="self"||path=="thread-self"){f.link=true;f.data=ResolveSelf(path,s);return true;}
        std::ostringstream o;
        if(path=="uptime"){o<<s.ticks/100<<'.'<<(s.ticks%100)/10<<" "<<(s.ticks>(s.cpu/100000)?s.ticks-s.cpu/100000:0)/100<<".00\n";}
        else if(path=="stat") {const auto cpu=s.cpu/100000,cpu1=s.cpu1/100000,cpu0=cpu>=cpu1?cpu-cpu1:0,idle0=s.ticks>cpu0?s.ticks-cpu0:0,idle1=s.cpus>1&&s.ticks>cpu1?s.ticks-cpu1:0;o<<"cpu  "<<cpu<<" 0 0 "<<idle0+idle1<<" 0 0 0 0 0 0\ncpu0 "<<cpu0<<" 0 0 "<<idle0<<" 0 0 0 0 0 0\n";if(s.cpus>1)o<<"cpu1 "<<cpu1<<" 0 0 "<<idle1<<" 0 0 0 0 0 0\n";o<<"btime "<<s.birth<<"\nprocs_running ";unsigned r=0;for(const auto& t:s.tasks)r+=t.state=='R';o<<r<<"\nprocs_blocked 0\n";}
        else if(path=="meminfo") {o<<"MemTotal:       524288 kB\nMemFree:        "<<(s.bytes<536870912?(536870912-s.bytes)/1024:0)<<" kB\nMemAvailable:   "<<(s.bytes<536870912?(536870912-s.bytes)/1024:0)<<" kB\nBuffers:        0 kB\nCached:         0 kB\nSwapTotal:      0 kB\nSwapFree:       0 kB\nShmem:          0 kB\nSReclaimable:   0 kB\n";}
        else if(path=="loadavg") {unsigned r=0;for(const auto& t:s.tasks)r+=t.state=='R';o<<std::fixed<<std::setprecision(2)<<s.load[0]<<' '<<s.load[1]<<' '<<s.load[2]<<' '<<r<<'/'<<s.tasks.size()<<' '<<s.lastPid<<"\n";}
        else if(path=="moco") {o<<"scope=native-preemptible-executor\nscheduler=round-robin-timed-and-safe-points\nsyscall_quantum=32\ntask_limit=64\nsnapshot_budget_bytes=536870912\npreemption=timed-execute-revocation\npreemption_quantum_ms=8\nclock_ticks=100\ncpus="<<s.cpus<<"\ncpu=worker-thread-cpu-100ns-including-synchronous-syscall-emulation\nmemory=logical-backed-guest-pages-not-host-working-set\nmemtotal=native-snapshot-budget-512MiB\nload_average=continuous-runnable-task-EMA\n";}
        else {
            const auto slash=path.find('/');unsigned id=0;if(!Number(path.substr(0,slash),id))return false;
            std::string leaf=slash==std::string::npos?"":path.substr(slash+1);bool thread=false;
            if(leaf.compare(0,5,"task/")==0){const auto end=leaf.find('/',5);unsigned tid=0;if(!Number(leaf.substr(5,end==std::string::npos?end:end-5),tid))return false;
                bool match=false;for(const auto& t:s.tasks)if(t.tid==tid&&t.tgid==id)match=true;if(!match)return false;id=tid;thread=true;leaf=end==std::string::npos?"":leaf.substr(end+1);}
            const NativeProcTask* task=nullptr;for(const auto& t:s.tasks)if(t.tid==id){task=&t;break;}if(!task)return false;
            auto t=*task;f.uid=t.uid;
            if(!thread&&t.tid==t.tgid){t.cpu=t.retiredCpu;t.switches=t.retiredSwitches;for(const auto& p:s.tasks)if(p.tgid==t.tgid){t.cpu+=p.cpu;t.switches+=p.switches;}}
            if(leaf.empty()||(!thread && leaf=="task")||((leaf=="fd"||leaf=="fdinfo")&&t.state!='Z')){f.directory=true;return true;}
            if(leaf=="cwd"||leaf=="root"){if(!t.files||t.state=='Z')return false;f.link=true;f.data=leaf=="cwd"?t.files->cwd:t.files->root;return !f.data.empty();}
            if(leaf.compare(0,3,"fd/")==0||leaf.compare(0,7,"fdinfo/")==0){
                const bool info=leaf.compare(0,7,"fdinfo/")==0;const auto text=leaf.substr(info?7:3);unsigned number=0;
                if(text=="0")number=0;else if(!Number(text,number))return false;
                if(!t.files||t.state=='Z')return false;const NativeProcFd* fd=nullptr;for(const auto& item:t.files->files)if(item.number==number){fd=&item;break;}if(!fd)return false;
                if(!info){f.link=true;f.data=fd->target;return !f.data.empty();}
                o<<"pos:\t"<<fd->position<<"\nflags:\t0"<<std::oct<<fd->flags<<std::dec<<"\nino:\t"<<fd->inode<<'\n';f.data=o.str();return true;
            }
            if(leaf=="maps"){
                if(t.maps&&t.state!='Z')for(const auto& m:*t.maps){
                    const auto major=((m.device>>8)&4095)|((m.device>>32)&~std::uint64_t(4095));const auto minor=(m.device&255)|((m.device>>12)&~std::uint64_t(255));
                    o<<std::hex<<std::setfill('0')<<std::setw(8)<<m.low<<'-'<<std::setw(8)<<m.high<<' '<<(m.protection&1?'r':'-')<<(m.protection&2?'w':'-')<<(m.protection&4?'x':'-')<<(m.shared?'s':'p')<<' '<<std::setw(8)<<m.offset<<' '<<std::setw(2)<<major<<':'<<std::setw(2)<<minor<<std::dec<<' '<<m.inode;
                    if(!m.path.empty()){o<<"    ";for(auto c:m.path)if(c=='\n')o<<"\\012";else o<<c;}o<<'\n';
                }
                f.data=o.str();return true;
            }
            if(leaf=="mounts"){const auto m=inventory->entries.find("proc/mounts");if(m==inventory->entries.end())return false;f.data=m->second.text;return true;}
            if(leaf=="comm")o<<t.comm<<'\n';
            else if(leaf=="cmdline"){f.data=t.state=='Z'?std::string():t.cmdline;return true;}
            else if(leaf=="exe"){if(t.state=='Z'||t.exe.empty())return false;f.link=true;f.data=t.exe;return true;}
            else if(leaf=="statm")o<<t.bytes/4096<<' '<<t.pages<<" 0 0 0 0 0\n";
            else if(leaf=="status") {o<<"MocoDispatches:\t"<<t.dispatches<<"\nMocoServiceCalls:\t"<<t.serviceCalls<<"\n";o<<"Name:\t"<<t.comm<<"\nState:\t"<<t.state<<"\nTgid:\t"<<t.tgid<<"\nPid:\t"<<t.tid<<"\nPPid:\t"<<t.parent<<"\nTracerPid:\t0\nUid:\t"<<t.uid<<'\t'<<t.uid<<'\t'<<t.uid<<'\t'<<t.uid<<"\nGid:\t0\t0\t0\t0\nThreads:\t"<<t.threads<<"\nVmSize:\t"<<t.bytes/1024<<" kB\nVmHWM:\t"<<t.peakKiB<<" kB\nvoluntary_ctxt_switches:\t"<<t.switches<<"\nnonvoluntary_ctxt_switches:\t0\nVmRSS:\t"<<t.pages*4<<" kB\n";}
            else if(leaf=="stat") {o<<t.tid<<" ("<<t.comm<<") "<<t.state<<' '<<t.parent<<' '<<t.group<<' '<<t.session<<' '<<t.tty<<' '<<t.foreground<<" 0 0 0 0 0 "<<t.cpu/100000<<" 0 "<<t.childCpu/100000<<" 0 20 0 "<<t.threads<<" 0 "<<t.start<<' '<<t.bytes<<' '<<t.pages<<" 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 "<<t.exitCode<<"\n";}
            else return false;
        }
        f.data=o.str();return true;
    }
    std::int64_t Item(std::string path,const NativeProcSnapshot& s,ExternalItem& item){
        File f;if(!FileAt(path,s,f))return -2;
        // Readdir-only inode hints have no LOOKUP reference. Bound that cache
        // even when a long-lived shell creates thousands of short processes.
        if(paths_.size()>=4096)for(auto i=paths_.begin();i!=paths_.end();) {
            if(i->first!=1 && !references_.count(i->first)){nodes_.erase(i->second);i=paths_.erase(i);}else ++i;
        }
        auto node=nodes_.find(path);if(node==nodes_.end()){if(paths_.size()>=8192)return -12;node=nodes_.emplace(path,nextNode_++).first;}
        paths_[node->second]=path;item={};item.id=node->second;item.name=Name(path);item.directory=f.directory;item.symlink=f.link;item.uid=f.uid;item.size=f.data.size();return 0;
    }
public:
    explicit NativeProcStorage(std::shared_ptr<NativeProcView> view,bool system=false):view_(std::move(view)),system_(system){}
    std::int64_t Initialize()override{return 0;}void Suspend(bool)override{}void Finish()override{handles_.clear();}
    bool Writable()const override{return false;}
    std::int64_t List(std::uint64_t node,std::vector<ExternalItem>& out)override{
        const auto p=paths_.find(node);if(p==paths_.end())return -2;const auto s=view_->Snapshot();File f;if(!FileAt(p->second,*s,f))return -2;if(!f.directory)return -20;
        std::vector<std::string> names;
        if(system_)names=view_->Backends()->Children(p->second.empty()?"sys":"sys/"+p->second);
        else if(p->second.empty()){names={"self","thread-self","stat","meminfo","uptime","loadavg","moco"};for(const auto& t:s->tasks)if(t.tid==t.tgid)names.push_back(std::to_string(t.tid));}
        else if(Name(p->second)=="task"){unsigned pid=0;Number(p->second.substr(0,p->second.find('/')),pid);for(const auto& t:s->tasks)if(t.tgid==pid)names.push_back(std::to_string(t.tid));}
        else if(Name(p->second)=="fd"||Name(p->second)=="fdinfo"){
            unsigned pid=0;Number(p->second.substr(0,p->second.find('/')),pid);const auto taskAt=p->second.find("/task/");if(taskAt!=std::string::npos){const auto last=p->second.find('/',taskAt+6);Number(p->second.substr(taskAt+6,last-taskAt-6),pid);}
            for(const auto& t:s->tasks)if(t.tid==pid&&t.files)for(const auto& fd:t.files->files)names.push_back(std::to_string(fd.number));
        }
        else if(view_->Backends()->entries.count("proc/"+p->second))names=view_->Backends()->Children("proc/"+p->second);
        else names={"mounts","comm","cmdline","exe","stat","statm","status","task","fd","fdinfo","cwd","root","maps"};
        if(!system_ && p->second.empty()){const auto extra=view_->Backends()->Children("proc");names.insert(names.end(),extra.begin(),extra.end());}
        for(const auto& name:names){ExternalItem item;if(!Item(p->second.empty()?name:p->second+'/'+name,*s,item))out.push_back(std::move(item));}return 0;
    }
    std::int64_t Lookup(std::uint64_t parent,const std::string& name,ExternalItem& item)override{if(name.empty()||name=="."||name==".."||name.find('/')!=std::string::npos)return -2;const auto p=paths_.find(parent);if(p==paths_.end())return -2;const auto s=view_->Snapshot();const auto e=Item(p->second.empty()?name:p->second+'/'+name,*s,item);if(!e)++references_[item.id];return e;}
    void Forget(std::uint64_t node,std::uint64_t count)override{auto ref=references_.find(node);if(ref==references_.end()||node==1)return;if(count<ref->second){ref->second-=count;return;}references_.erase(ref);const auto p=paths_.find(node);if(p!=paths_.end()){nodes_.erase(p->second);paths_.erase(p);}}
    std::int64_t Attr(std::uint64_t node,ExternalItem& item)override{const auto p=paths_.find(node);if(p==paths_.end())return -2;return Item(p->second,*view_->Snapshot(),item);}
    std::int64_t ReadLink(std::uint64_t node,std::string& out)override{const auto p=paths_.find(node);if(p==paths_.end())return -2;File f;if(!FileAt(p->second,*view_->Snapshot(),f))return -2;if(!f.link)return -22;out=f.data;return 0;}
    std::int64_t Open(std::uint64_t node,std::uint64_t& handle,unsigned flags=0)override{if(flags&(3|0x200|0x400))return -30;if(handles_.size()>=256)return -24;const auto p=paths_.find(node);if(p==paths_.end())return -2;File f;if(!FileAt(p->second,*view_->Snapshot(),f))return -2;if(f.directory)return -21;if(f.link)return -40;handle=nextHandle_++;handles_[handle]=std::move(f.data);return 0;}
    std::int64_t Read(std::uint64_t handle,std::uint64_t offset,std::uint32_t size,std::vector<unsigned char>& out)override{const auto h=handles_.find(handle);if(h==handles_.end())return -9;const auto& data=h->second;if(offset>=data.size()){out.clear();return 0;}const auto n=(std::min)(std::size_t(size),data.size()-std::size_t(offset));out.assign(data.begin()+std::size_t(offset),data.begin()+std::size_t(offset)+n);return n;}
    std::int64_t Write(std::uint64_t,std::uint64_t,const unsigned char*,std::uint32_t)override{return -30;}
    std::int64_t Resize(std::uint64_t,std::uint64_t,std::uint64_t)override{return -30;}
    std::int64_t Create(std::uint64_t,const std::string&,bool,ExternalItem&)override{return -30;}
    std::int64_t Remove(std::uint64_t,const std::string&,bool)override{return -30;}
    std::int64_t Rename(std::uint64_t,const std::string&,std::uint64_t,const std::string&,bool)override{return -30;}
    std::int64_t Flush(std::uint64_t)override{return 0;}std::int64_t FlushAll()override{return 0;}
    void Close(std::uint64_t h)override{handles_.erase(h);}ExternalStats Stats()const override{return {};}
};
} }
