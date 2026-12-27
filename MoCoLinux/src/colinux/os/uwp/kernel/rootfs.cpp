/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "rootfs.h"
#include "lkl_host_api.h"
#include "lkl_host_ops.h"
#include "stat_abi.h"
#include "../user/diagnostic_log.h"
#include <windows.h>
#include <fileapifromapp.h>
#include <bcrypt.h>
#include <vector>
#include <set>
#include <cstring>
#include <algorithm>
extern "C" int64_t lkl_syscall(int64_t,int64_t*);
extern "C" int moco_kernel_moco_disk_major;
namespace moco { namespace uwp { namespace kernel { namespace {
std::int64_t P(const void* p){return reinterpret_cast<std::int64_t>(p);}
std::int64_t C(std::int64_t n,std::int64_t a=0,std::int64_t b=0,std::int64_t c=0,std::int64_t d=0,std::int64_t e=0){std::int64_t args[]={a,b,c,d,e,0};return lkl_syscall(n,args);}
struct Fd{std::int64_t n;~Fd(){if(n>=0)C(57,n);}};
bool SafePath(const std::string& path){if(path.empty()||path.size()>1024||path[0]=='/'||path.back()=='/'||path.find('\0')!=std::string::npos||path.find('\\')!=std::string::npos)return false;std::size_t at=0;while(at<path.size()){const auto end=path.find('/',at);const auto part=path.substr(at,end==std::string::npos?end:end-at);if(part.empty()||part=="."||part=="..")return false;if(end==std::string::npos)break;at=end+1;}return true;}
std::int64_t Parent(std::int64_t root,const std::string& path,std::string& name){
 auto fd=C(23,root);if(fd<0)return fd;std::size_t at=0;
 for(;;){const auto end=path.find('/',at);if(end==std::string::npos){name=path.substr(at);return fd;}const auto part=path.substr(at,end-at);const auto next=C(56,fd,P(part.c_str()),0xb0000);C(57,fd);if(next<0)return next;fd=next;at=end+1;}
}
struct Entry{unsigned kind,mode;std::string path,link;std::size_t offset,size;};
std::int64_t WriteEntry(std::int64_t root,const Entry& entry,const std::vector<unsigned char>& bytes){
 std::string name;Fd parent{Parent(root,entry.path,name)};if(parent.n<0)return parent.n;
 if(entry.kind==1){const auto r=C(34,parent.n,P(name.c_str()),entry.mode&0777);return r==-17?0:r;}
 if(entry.kind==2)return C(36,P(entry.link.c_str()),parent.n,P(name.c_str()));
 Fd file{C(56,parent.n,P(name.c_str()),0xa00c1,entry.mode&0777)};if(file.n<0)return file.n;
 for(std::size_t done=0;done<entry.size;){const auto n=C(64,file.n,P(bytes.data()+entry.offset+done),(std::min)(std::size_t(65536),entry.size-done));if(n<=0)return n?n:-5;done+=static_cast<std::size_t>(n);}return C(82,file.n);
}
} // namespace
std::int64_t ImportRootfsBundle(const wchar_t* path,const char* target)try{
 HANDLE file=CreateFileFromAppW(path,GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);if(file==INVALID_HANDLE_VALUE)return -2;
 LARGE_INTEGER length{};const bool valid=GetFileSizeEx(file,&length)&&length.QuadPart>=64&&length.QuadPart<=64*1024*1024;std::vector<unsigned char> bytes(valid?static_cast<std::size_t>(length.QuadPart):0);DWORD read=0;
 const bool readOk=valid&&ReadFile(file,bytes.data(),static_cast<DWORD>(bytes.size()),&read,nullptr)&&read==bytes.size();CloseHandle(file);if(!readOk)return -8;
 std::uint32_t count=0,reserved=0;std::uint64_t payload=0;std::memcpy(&count,bytes.data()+8,4);std::memcpy(&reserved,bytes.data()+12,4);std::memcpy(&payload,bytes.data()+16,8);
 if(std::memcmp(bytes.data(),"MRFS0001",8)||reserved||!count||count>32768||payload!=bytes.size()-64)return -8;
 BCRYPT_ALG_HANDLE algorithm=nullptr;unsigned char digest[32]{};if(BCryptOpenAlgorithmProvider(&algorithm,BCRYPT_SHA256_ALGORITHM,nullptr,0)<0)return -5;
 const auto hashed=BCryptHash(algorithm,nullptr,0,bytes.data()+64,static_cast<ULONG>(bytes.size()-64),digest,32);BCryptCloseAlgorithmProvider(algorithm,0);if(hashed<0||std::memcmp(digest,bytes.data()+24,32))return -8;
 std::vector<Entry> entries;std::set<std::string> names;std::size_t at=64;
 for(unsigned i=0;i<count;++i){if(bytes.size()-at<24)return -8;std::uint32_t h[4];std::uint64_t size;std::memcpy(h,bytes.data()+at,16);std::memcpy(&size,bytes.data()+at+16,8);at+=24;if(h[0]>2||!h[2]||h[2]>1024||h[3]>4096||size>16*1024*1024||std::uint64_t(h[2])+h[3]+size>bytes.size()-at)return -8;
  Entry e{h[0],h[1],std::string(reinterpret_cast<char*>(bytes.data()+at),h[2]),std::string(reinterpret_cast<char*>(bytes.data()+at+h[2]),h[3]),at+h[2]+h[3],static_cast<std::size_t>(size)};
  if(!SafePath(e.path)||!names.insert(e.path).second||(e.kind!=0&&size)||(e.kind==2&&(e.link.empty()||e.link.find('\0')!=std::string::npos))||(e.kind!=2&&h[3]))return -8;entries.push_back(std::move(e));at+=h[2]+h[3]+static_cast<std::size_t>(size);
 }
 if(at!=bytes.size()||!names.count("etc/moco-rootfs-release")||!names.count("bin/busybox"))return -8;
 Fd root{C(56,-100,P(target),0xb0000)};if(root.n<0)return root.n;
 const Entry* marker=nullptr;
 for(const auto& e:entries){if(e.path=="etc/moco-rootfs-release"){marker=&e;continue;}const auto r=WriteEntry(root.n,e,bytes);if(r)return r;}
 const auto result=marker?WriteEntry(root.n,*marker,bytes):-8;C(81);diagnostics::Emit("rootfs","import entries="+std::to_string(entries.size())+"; status="+std::to_string(result));return result;
}catch(const std::bad_alloc&){return -12;}
std::int64_t EnterDistributionRoot(RootfsMount& state){
 state.oldRoot=C(56,-100,P("/"),0xb0000);if(state.oldRoot<0)return state.oldRoot;
 auto r=C(34,-100,P("/moco-root"),0755);if(r&&r!=-17)return r;
 r=C(33,-100,P("/dev/mocoroot"),0060600,static_cast<std::int64_t>(moco_kernel_moco_disk_major)<<8);if(r&&r!=-17)return r;
 r=C(40,P("/dev/mocoroot"),P("/moco-root"),P("minix"));if(r)return r;state.mounted=true;
 Fd marker{C(56,-100,P("/moco-root/etc/moco-rootfs-release"),0xa0000)};if(marker.n<0)return marker.n;char text[128]{};const auto n=C(63,marker.n,P(text),127);if(n<15||std::memcmp(text,"moco-rootfs-v1\n",15))return -8;
 r=C(49,P("/moco-root"));if(!r)r=C(51,P("."));if(r)return r;state.entered=true;r=C(49,P("/"));if(r)return r;
 for(const auto dir:{"/dev","/proc","/sys","/run","/tmp","/home"}){r=C(34,-100,P(dir),0755);if(r&&r!=-17)return r;}
 struct Node{const char* path;unsigned major,minor;};
 for(const auto& node:{Node{"/dev/null",1,3},{"/dev/zero",1,5},{"/dev/random",1,8},{"/dev/urandom",1,9},{"/dev/tty",5,0},{"/dev/fuse",10,229}}){r=C(33,-100,P(node.path),0020666,DeviceNumber(node.major,node.minor));if(r&&r!=-17)return r;}
 diagnostics::Emit("rootfs","distribution root active; same LKL kernel; native x64; marker="+std::string(text,static_cast<std::size_t>(n)));return 0;
}
std::int64_t LeaveDistributionRoot(RootfsMount& state){
 std::int64_t r=0;if(state.entered){r=C(50,state.oldRoot);if(!r)r=C(51,P("."));if(!r)r=C(49,P("/"));state.entered=false;}
 if(state.oldRoot>=0){C(57,state.oldRoot);state.oldRoot=-1;}if(!r)r=C(49,P("/"));C(81);if(state.mounted&&!r){r=C(39,P("/moco-root"));state.mounted=false;}return r;
}
} } }
