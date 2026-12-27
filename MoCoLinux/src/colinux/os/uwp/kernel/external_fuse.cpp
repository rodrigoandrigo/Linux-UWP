/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "external_fuse.h"
#include "mount_options.h"
#include "lkl_host_ops.h"
#include "../user/diagnostic_log.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <map>
#include <mutex>
#include <thread>
extern "C" std::int64_t lkl_syscall(std::int64_t,std::int64_t*);
namespace moco { namespace uwp { namespace kernel {
namespace {
std::int64_t Sys(std::int64_t n,std::int64_t a=0,std::int64_t b=0,std::int64_t c=0,std::int64_t d=0,std::int64_t e=0){std::int64_t args[]={a,b,c,d,e,0};return lkl_syscall(n,args);}
template<class T> std::int64_t Ptr(T* p){return reinterpret_cast<std::int64_t>(p);}
namespace wire {
struct In {std::uint32_t len,opcode;std::uint64_t unique,node;std::uint32_t uid,gid,pid;std::uint16_t ext,pad;};
struct Out {std::uint32_t len;std::int32_t error;std::uint64_t unique;};
struct Attr {std::uint64_t ino,size,blocks,atime,mtime,ctime;std::uint32_t atimensec,mtimensec,ctimensec,mode,nlink,uid,gid,rdev,blksize,flags;};
struct Entry {std::uint64_t node,generation,entryValid,attrValid;std::uint32_t entryNsec,attrNsec;Attr attr;};
struct AttrOut {std::uint64_t valid;std::uint32_t nsec,pad;Attr attr;};
struct Read {std::uint64_t handle,offset;std::uint32_t size,readFlags;std::uint64_t lockOwner;std::uint32_t flags,pad;};
struct OpenOut {std::uint64_t handle;std::uint32_t flags,backing;};
struct Init {std::uint32_t major,minor,readahead,flags;std::uint16_t background,congestion;std::uint32_t maxWrite,timeGran;std::uint16_t maxPages,mapAlign;std::uint32_t flags2,maxDepth,unused[6];};
struct Dirent {std::uint64_t ino,offset;std::uint32_t length,type;};
struct Statfs {std::uint64_t blocks,bfree,bavail,files,ffree;std::uint32_t bsize,namelen,frsize,pad,spare[6];};
struct Setattr {std::uint32_t valid,pad;std::uint64_t handle,size,lockOwner,atime,mtime,ctime;std::uint32_t atimeNsec,mtimeNsec,ctimeNsec,mode,unused,uid,gid,unused2;};
struct Create {std::uint32_t flags,mode,umask,openFlags;};
struct Created {Entry entry;OpenOut opened;};
static_assert(sizeof(In)==40 && sizeof(Out)==16 && sizeof(Attr)==88 && sizeof(Entry)==128 && sizeof(AttrOut)==104 && sizeof(Read)==40 && sizeof(Init)==64 && sizeof(Dirent)==24 && sizeof(Statfs)==80,"FUSE Linux protocol ABI");
static_assert(sizeof(Setattr)==88 && sizeof(Create)==16 && sizeof(Created)==144,"FUSE mutation ABI");
}
wire::Attr Attributes(const ExternalItem& item,bool writable) {
    wire::Attr value{};value.ino=item.id;value.size=item.size;value.blocks=item.size/512+(item.size%512!=0);
    value.mtime=value.ctime=value.atime=item.modified>0?static_cast<std::uint64_t>(item.modified):0;
    value.uid=item.uid;value.gid=item.gid;value.mode=item.symlink?0120777:item.directory?(writable && item.id!=1?0040777:0040555):(writable?0100666:0100444);value.nlink=item.directory?2:1;value.blksize=4096;return value;
}
}
struct ExternalFuse::Impl {
    std::shared_ptr<ExternalStorage> storage;
    std::string target;
    std::int64_t fd=-1;bool mounted=false;std::atomic<bool> stop{false};std::thread worker;
    std::mutex mutex;std::condition_variable changed;bool ready=false,active=false;std::int64_t initialized=-5;
    std::uint64_t nextDir=1,requests=0;
    std::map<std::uint64_t,std::vector<ExternalItem>> directories;
    std::map<std::uint64_t,std::uint64_t> pendingLists;
    std::map<std::uint64_t,std::uint64_t> parents,lookupReferences;
    const char* Channel()const{return target=="/proc"?"proc":target=="/sys"?"sys":"usb";}
    void Remember(std::uint64_t node,std::uint64_t parent){parents[node]=parent;++lookupReferences[node];}
    void Forget(std::uint64_t node,std::uint64_t count){storage->Forget(node,count);auto i=lookupReferences.find(node);if(i==lookupReferences.end())return;if(count<i->second){i->second-=count;return;}lookupReferences.erase(i);parents.erase(node);}
    explicit Impl(std::shared_ptr<ExternalStorage> source,std::string path):storage(std::move(source)),target(std::move(path)){}
    template<class T> static bool Load(const unsigned char* input,std::size_t size,T& value){if(size<sizeof(T))return false;std::memcpy(&value,input,sizeof value);return true;}
    static bool Name(const unsigned char*& bytes,std::size_t& length,std::string& name){const auto end=std::find(bytes,bytes+length,0);if(end==bytes+length)return false;const auto size=static_cast<std::size_t>(end-bytes);name.assign(reinterpret_cast<const char*>(bytes),size);bytes=end+1;length-=size+1;return true;}
    wire::Attr Attributes(const ExternalItem& item)const{return kernel::Attributes(item,storage->Writable());}
    wire::Entry Entry(const ExternalItem& item,std::uint64_t parent){Remember(item.id,parent);wire::Entry value{};value.node=item.id;value.generation=1;value.attr=Attributes(item);return value;}
    void Reply(std::uint64_t unique,std::int64_t error,const void* payload=nullptr,std::size_t size=0) {
        if(error>0)error=-5;if(error)size=0;
        std::vector<unsigned char> output(sizeof(wire::Out)+size);const wire::Out header{static_cast<std::uint32_t>(output.size()),static_cast<std::int32_t>(error),unique};
        std::memcpy(output.data(),&header,sizeof header);if(size)std::memcpy(output.data()+sizeof header,payload,size);
        const auto result=Sys(64,fd,Ptr(output.data()),output.size());if(result<0 && !stop.load())diagnostics::Emit(Channel(),"FUSE reply failed; errno="+std::to_string(result));
    }
    template<class T> void Value(const wire::In& header,const T& value){Reply(header.unique,0,&value,sizeof value);}
    void Dispatch(const unsigned char* bytes,std::size_t length) {
        wire::In header{};if(!Load(bytes,length,header))return;
        if(header.len!=length || header.ext){Reply(header.unique,-22);return;}
        ++requests;bytes+=sizeof header;length-=sizeof header;
        switch(header.opcode) {
        case 2: {std::uint64_t count=0;if(Load(bytes,length,count)){Forget(header.node,count);}return;}
        case 42: { // BATCH_FORGET has no reply, just like FORGET.
            std::uint32_t count=0;if(!Load(bytes,length,count)||length<8||count>(length-8)/16)return;
            bytes+=8;for(std::uint32_t i=0;i<count;++i,bytes+=16){std::uint64_t item[2]{};std::memcpy(item,bytes,sizeof item);Forget(item[0],item[1]);}return;
        }
        case 26: { // INIT, negotiate the stable 7.31 subset.
            std::uint32_t version[2]{};if(!Load(bytes,length,version) || version[0]!=7){Reply(header.unique,-71);return;}
            wire::Init init{};init.major=7;init.minor=(std::min)(version[1],31u);init.maxWrite=65536;init.readahead=65536;init.background=8;init.congestion=4;init.timeGran=1;Value(header,init);return;
        }
        case 1: { // LOOKUP
            const auto end=std::find(bytes,bytes+length,0);if(end==bytes+length){Reply(header.unique,-22);return;}
            ExternalItem item;const std::string name(reinterpret_cast<const char*>(bytes),static_cast<std::size_t>(end-bytes));
            const auto error=storage->Lookup(header.node,name,item);if(error){Reply(header.unique,error);return;}
            Remember(item.id,header.node);wire::Entry output{};output.node=item.id;output.generation=1;output.attr=Attributes(item);Value(header,output);return;
        }
        case 5: {std::string value;const auto e=storage->ReadLink(header.node,value);Reply(header.unique,e,value.data(),value.size());return;}
        case 3: {ExternalItem item;const auto error=storage->Attr(header.node,item);if(error){Reply(header.unique,error);return;}wire::AttrOut output{};output.attr=Attributes(item);Value(header,output);return;}
        case 14: { // OPEN: retain a stream bound to this exact item/device.
            std::uint32_t flags=0;if(!Load(bytes,length,flags)){Reply(header.unique,-22);return;}
            std::uint64_t handle=0;auto error=storage->Open(header.node,handle,flags);if(!error && (flags&0x200))error=storage->Resize(header.node,handle,0);
            if(error){if(handle)storage->Close(handle);Reply(header.unique,error);return;}
            // Buffered VFS I/O owns Linux pages; direct I/O would try to pin
            // Windows host pointers, which have no struct page in LKL.
            // No KEEP_CACHE: Linux invalidates file data on each new open.
            const wire::OpenOut output{handle,0,0};Value(header,output);return;
        }
        case 15: { // READ
            wire::Read input{};if(!Load(bytes,length,input) || input.size>65536){Reply(header.unique,-22);return;}
            std::vector<unsigned char> output;const auto result=storage->Read(input.handle,input.offset,input.size,output);
            if(result<0)Reply(header.unique,result);else if(static_cast<std::uint64_t>(result)!=output.size() || output.size()>input.size)Reply(header.unique,-5);else Reply(header.unique,0,output.data(),output.size());return;
        }
        case 16: { // WRITE, same fixed-width prefix as READ.
            wire::Read input{};if(!Load(bytes,length,input) || input.size>65536 || input.size!=length-sizeof input){Reply(header.unique,-22);return;}
            const auto count=storage->Write(input.handle,input.offset,bytes+sizeof input,input.size);
            if(count<0)Reply(header.unique,count);else if(static_cast<std::uint64_t>(count)>input.size)Reply(header.unique,-5);else Value(header,std::array<std::uint32_t,2>{{static_cast<std::uint32_t>(count),0}});return;
        }
        case 4: { // SETATTR: size changes; no invented chmod/chown support.
            wire::Setattr input{};if(!Load(bytes,length,input)){Reply(header.unique,-22);return;}
            if(!(input.valid&8) || (input.valid&~(8u|32u|64u|256u|512u|1024u|2048u))){Reply(header.unique,storage->Writable()?-95:-30);return;}
            auto error=storage->Resize(header.node,(input.valid&64)?input.handle:0,input.size);
            ExternalItem item;if(!error)error=storage->Attr(header.node,item);if(error){Reply(header.unique,error);return;}
            wire::AttrOut output{};output.attr=Attributes(item);Value(header,output);return;
        }
        case 35: { // CREATE
            wire::Create input{};if(!Load(bytes,length,input)){Reply(header.unique,-22);return;}bytes+=sizeof input;length-=sizeof input;
            std::string name;if(!Name(bytes,length,name)){Reply(header.unique,-22);return;}
            ExternalItem item;auto error=storage->Create(header.node,name,false,item);std::uint64_t handle=0;
            if(!error)error=storage->Open(item.id,handle,input.flags);if(error){Reply(header.unique,error);return;}
            wire::Created output{};output.entry=Entry(item,header.node);output.opened={handle,0,0};Value(header,output);return;
        }
        case 8:case 9: { // MKNOD (regular files only), MKDIR.
            const auto prefix=header.opcode==9?8u:16u;std::uint32_t mode=0;
            if(length<prefix || !Load(bytes,length,mode)){Reply(header.unique,-22);return;}
            if(header.opcode==8 && (mode&0170000)!=0100000){Reply(header.unique,-95);return;}
            bytes+=prefix;length-=prefix;std::string name;if(!Name(bytes,length,name)){Reply(header.unique,-22);return;}
            ExternalItem item;const auto error=storage->Create(header.node,name,header.opcode==9,item);if(error)Reply(header.unique,error);else Value(header,Entry(item,header.node));return;
        }
        case 10:case 11: {std::string name;if(!Name(bytes,length,name)){Reply(header.unique,-22);return;}Reply(header.unique,storage->Remove(header.node,name,header.opcode==11));return;}
        case 12:case 45: { // RENAME, RENAME2 (NOREPLACE only).
            std::uint64_t parent=0;std::uint32_t flags=0;const auto prefix=header.opcode==45?16u:8u;
            if(length<prefix || !Load(bytes,length,parent)){Reply(header.unique,-22);return;}if(header.opcode==45)std::memcpy(&flags,bytes+8,4);
            if(flags&~1u){Reply(header.unique,-95);return;}bytes+=prefix;length-=prefix;std::string from,to;
            if(!Name(bytes,length,from) || !Name(bytes,length,to)){Reply(header.unique,-22);return;}
            Reply(header.unique,storage->Rename(header.node,from,parent,to,(flags&1)!=0));return;
        }
        case 18: {std::uint64_t handle=0;if(!Load(bytes,length,handle)){Reply(header.unique,-22);return;}storage->Close(handle);Reply(header.unique,0);return;}
        case 27: { // OPENDIR: stable per-open snapshot/cookies.
            if(directories.size()>=256){Reply(header.unique,-24);return;}
            std::vector<ExternalItem> output;const auto error=header.node==1?0:storage->List(header.node,output);if(error){Reply(header.unique,error);return;}
            const auto parent=header.node==1?1:parents[header.node];ExternalItem dot;dot.id=header.node;dot.name=".";dot.directory=true;ExternalItem up=dot;up.id=parent;up.name="..";
            output.insert(output.begin(),up);output.insert(output.begin(),dot);const auto handle=nextDir++;directories.emplace(handle,std::move(output));if(header.node==1)pendingLists[handle]=header.node;Value(header,wire::OpenOut{handle,0,0});return;
        }
        case 28: { // READDIR
            wire::Read input{};if(!Load(bytes,length,input) || input.size>65536){Reply(header.unique,-22);return;}
            const auto directory=directories.find(input.handle);if(directory==directories.end()){Reply(header.unique,-9);return;}
            const auto pending=pendingLists.find(input.handle);if(pending!=pendingLists.end()){
                std::vector<ExternalItem> items;const auto error=storage->List(pending->second,items);if(error){Reply(header.unique,error);return;}
                directory->second.insert(directory->second.end(),items.begin(),items.end());pendingLists.erase(pending);
            }
            std::vector<unsigned char> output;
            for(auto index=input.offset;index<directory->second.size();++index) {
                const auto& entry=directory->second[static_cast<std::size_t>(index)];const auto size=(sizeof(wire::Dirent)+entry.name.size()+7)&~std::size_t(7);
                if(size>input.size-output.size())break;const auto offset=output.size();output.resize(offset+size);
                const wire::Dirent row{entry.id,index+1,static_cast<std::uint32_t>(entry.name.size()),entry.symlink?10u:entry.directory?4u:8u};std::memcpy(output.data()+offset,&row,sizeof row);std::memcpy(output.data()+offset+sizeof row,entry.name.data(),entry.name.size());
            }
            Reply(header.unique,0,output.data(),output.size());return;
        }
        case 29: {std::uint64_t handle=0;if(!Load(bytes,length,handle)){Reply(header.unique,-22);return;}pendingLists.erase(handle);directories.erase(handle);Reply(header.unique,0);return;}
        case 17: {wire::Statfs output{};output.bsize=output.frsize=4096;output.namelen=255;Value(header,output);return;}
        case 34: {std::uint32_t mask=0;if(!Load(bytes,length,mask)){Reply(header.unique,-22);return;}ExternalItem item;auto error=storage->Attr(header.node,item);if(!error && (mask&2) && (!storage->Writable() || header.node==1))error=-30;if(!error && (mask&1) && !item.directory)error=-13;Reply(header.unique,error);return;}
        case 20:case 25: {std::uint64_t handle=0;if(!Load(bytes,length,handle)){Reply(header.unique,-22);return;}Reply(header.unique,storage->Flush(handle));return;}
        case 30:Reply(header.unique,storage->FlushAll());return;
        case 38:Reply(header.unique,0);return;
        case 36:Reply(header.unique,-11);return; // Completed/unknown INTERRUPT.
        case 6:case 13:case 21:case 24:case 43:case 47:Reply(header.unique,storage->Writable()?-95:-30);return;
        default:Reply(header.unique,-38);return;
        }
    }
    void Run() {
        const auto error=storage->Initialize();{std::lock_guard<std::mutex> lock(mutex);initialized=error;ready=true;}changed.notify_all();
        if(!error) {
            {std::unique_lock<std::mutex> lock(mutex);changed.wait(lock,[&]{return active || stop.load();});}
            std::vector<unsigned char> input(131072);
            while(!stop.load()) {
                const auto count=Sys(63,fd,Ptr(input.data()),input.size());
                if(count==-11 || count==-4){std::unique_lock<std::mutex> lock(mutex);changed.wait_for(lock,std::chrono::milliseconds(2),[&]{return stop.load();});continue;}
                if(count<=0){if(count!=-19 && count!=-9 && !stop.load())diagnostics::Emit(Channel(),"FUSE receive stopped; errno="+std::to_string(count));break;}
                try {Dispatch(input.data(),static_cast<std::size_t>(count));}
                catch(...){wire::In header{};if(Load(input.data(),static_cast<std::size_t>(count),header))Reply(header.unique,-5);}
            }
        }
        directories.clear();storage->Finish();
        const auto stats=storage->Stats();diagnostics::Emit(Channel(),"bridge stopped; requests="+std::to_string(requests)+"; roots="+std::to_string(stats.roots)+"; bytes="+std::to_string(stats.bytes)+"; written="+std::to_string(stats.written)+"; flushes="+std::to_string(stats.flushes)+"; mutations="+std::to_string(stats.mutations)+"; errors="+std::to_string(stats.errors)+"; fixture="+std::to_string(stats.fixture));
    }
};
ExternalFuse::ExternalFuse(std::shared_ptr<ExternalStorage> source,std::string target):impl_(new Impl(std::move(source),std::move(target))){}
ExternalFuse::~ExternalFuse(){Stop();}
std::int64_t ExternalFuse::Start() {
    auto& p=*impl_;const char device[]="/dev/fuse",type[]="fuse",source[]="uwp-namespace";const auto target=p.target.c_str();
    auto error=Sys(33,-100,Ptr(device),0020600,(10<<8)|229);if(error && error!=-17)return error;
    p.fd=Sys(56,-100,Ptr(device),2|0x800);if(p.fd<0)return p.fd;
    p.worker=std::thread([&p]{p.Run();});{std::unique_lock<std::mutex> lock(p.mutex);p.changed.wait(lock,[&]{return p.ready;});}if(p.initialized){Stop();return p.initialized;}
    for(const auto directory:{"/mnt",target}){error=Sys(34,-100,Ptr(directory),0755);if(error && error!=-17){Stop();return error;}}
    const auto options="fd="+std::to_string(p.fd)+",rootmode=40000,user_id=0,group_id=0,default_permissions,max_read=65536";
    MountOptionsPage data{};if(!CopyMountOptions(data,options.c_str())){Stop();return -7;}
    error=Sys(40,Ptr(source),Ptr(target),Ptr(type),p.storage->Writable()?6:7,Ptr(data.data())); // NOSUID | NODEV, optional RDONLY.
    if(error){Stop();return error;}p.mounted=true;{std::lock_guard<std::mutex> lock(p.mutex);p.active=true;}p.changed.notify_all();
    diagnostics::Emit(p.Channel(),std::string(p.storage->Writable()?"read-write":"read-only")+" brokered file namespace mounted at "+p.target+"; raw block access=false");return 0;
}
std::int64_t ExternalFuse::Stop() {
    auto& p=*impl_;std::int64_t error=0;
    if(p.mounted){const char root[]="/";const auto target=p.target.c_str();Sys(49,Ptr(root));Sys(81);const auto directory=Sys(56,-100,Ptr(target),0x10000);if(directory>=0){error=Sys(82,directory);Sys(57,directory);}else error=directory;
        const auto unmount=Sys(39,Ptr(target),0);if(!error)error=unmount;if(unmount)Sys(39,Ptr(target),2);p.mounted=false;}
    p.stop.store(true);p.changed.notify_all();if(p.fd>=0)Sys(57,p.fd);if(p.worker.joinable())p.worker.join();p.fd=-1;return error;
}
} } }
