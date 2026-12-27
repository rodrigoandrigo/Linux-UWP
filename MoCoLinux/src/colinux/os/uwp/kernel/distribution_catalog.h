/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include <windows.h>
#include <fileapifromapp.h>
#include <bcrypt.h>
#include <string>
#include <vector>
#include <set>
#include <algorithm>
#include <cstdint>
namespace moco { namespace uwp { namespace kernel {
struct DistributionEntry {
 std::string id,name,format,architecture,libc,image,sha256,shell,homePolicy,originalGraphics,reason;
 bool console=false,appWayland=false;
 std::wstring base;
};
inline bool DistributionId(const std::string& s){if(s.empty()||s.size()>48)return false;for(auto c:s)if(!((c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='-'||c=='_'))return false;return true;}
inline bool DistributionPath(const std::string& s){if(s.empty()||s.size()>240||s[0]=='/'||s.back()=='/')return false;std::size_t at=0;for(auto c:s)if(static_cast<unsigned char>(c)<32||static_cast<unsigned char>(c)>126||c=='\\'||c==':'||c=='*'||c=='?'||c=='"'||c=='<'||c=='>'||c=='|')return false;while(at<s.size()){auto end=s.find('/',at);auto part=s.substr(at,end==std::string::npos?end:end-at);if(part.empty()||part=="."||part==".."||part.back()=='.'||part.back()==' ')return false;if(end==std::string::npos)break;at=end+1;}return true;}
inline std::string DistributionBlocker(const DistributionEntry& e,bool graphical){
 if(e.architecture!="x86_64")return "Arquitetura "+e.architecture+": o executor nativo requer x86_64. "+e.reason;
 if(e.libc!="musl")return "ABI "+e.libc+": integracao desse loader ainda nao implementada. "+e.reason;
 if(e.format!="minix")return "A origem precisa ser convertida para rootfs perfilado. "+e.reason;
 if(graphical&&!e.appWayland)return "Desktop Wayland do app indisponivel para esta entrada. "+e.reason;
 if(!graphical&&!e.console)return "Console indisponivel para esta entrada. "+e.reason;
 return {};
}
inline bool ParseDistributionCatalog(const std::string& bytes,const std::wstring& base,std::vector<DistributionEntry>& out){
 if(bytes.size()>256*1024||bytes.compare(0,22,"moco-distributions-v1\n")!=0)return false;
 std::vector<DistributionEntry> parsed;std::set<std::string> ids;std::size_t at=22;
 while(at<bytes.size()){
  const auto end=bytes.find('\n',at);auto line=bytes.substr(at,end==std::string::npos?end:end-at);at=end==std::string::npos?bytes.size():end+1;if(!line.empty()&&line.back()=='\r')line.pop_back();if(line.empty())continue;
  std::vector<std::string> f;std::size_t p=0;for(;;){const auto t=line.find('\t',p);f.push_back(line.substr(p,t==std::string::npos?t:t-p));if(t==std::string::npos)break;p=t+1;}
  if(f.size()!=13||!DistributionId(f[0])||f[1].empty()||f[1].size()>160||!ids.insert(f[0]).second||parsed.size()>=64)return false;
  if((f[8]!="shared"&&f[8]!="private")||(f[9]!="0"&&f[9]!="1")||(f[10]!="0"&&f[10]!="1")||f[12].size()>1024)return false;
  if(f[6].size()!=64||f[6].find_first_not_of("0123456789abcdefABCDEF")!=std::string::npos)return false;
  if(f[7].empty()||f[7][0]!='/'||!DistributionPath(f[7].substr(1)))return false;
  if(!f[5].empty()&&!DistributionPath(f[5]))return false;
  if((f[9]=="1"||f[10]=="1")&&(f[2]!="minix"||f[3]!="x86_64"||f[4]!="musl"||f[5].empty()))return false;
  DistributionEntry e;e.id=f[0];e.name=f[1];e.format=f[2];e.architecture=f[3];e.libc=f[4];e.image=f[5];e.sha256=f[6];e.shell=f[7];e.homePolicy=f[8];e.console=f[9]=="1";e.appWayland=f[10]=="1";e.originalGraphics=f[11];e.reason=f[12];e.base=base;parsed.push_back(std::move(e));
 }
 if(parsed.empty())return false;out=std::move(parsed);return true;
}
inline bool LoadDistributionCatalog(const std::wstring& path,const std::wstring& base,std::vector<DistributionEntry>& out){
 const auto file=CreateFileFromAppW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);if(file==INVALID_HANDLE_VALUE)return false;LARGE_INTEGER n{};std::string data;
 bool ok=GetFileSizeEx(file,&n)&&n.QuadPart>0&&n.QuadPart<=256*1024;if(ok){data.resize(static_cast<std::size_t>(n.QuadPart));DWORD read=0;ok=ReadFile(file,&data[0],static_cast<DWORD>(data.size()),&read,nullptr)&&read==data.size();}CloseHandle(file);return ok&&ParseDistributionCatalog(data,base,out);
}
inline std::wstring DistributionImagePath(const DistributionEntry& e){if(!DistributionPath(e.image))return {};std::wstring p=e.base+L"\\";for(auto c:e.image)p+=c=='/'?L'\\':static_cast<wchar_t>(c);return p;}
inline bool VerifyDistributionImage(const DistributionEntry& e){
 const auto path=DistributionImagePath(e);if(path.empty())return false;const auto file=CreateFileFromAppW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);if(file==INVALID_HANDLE_VALUE)return false;
 BCRYPT_ALG_HANDLE algorithm=nullptr;BCRYPT_HASH_HANDLE hash=nullptr;bool ok=BCryptOpenAlgorithmProvider(&algorithm,BCRYPT_SHA256_ALGORITHM,nullptr,0)>=0;
 if(ok)ok=BCryptCreateHash(algorithm,&hash,nullptr,0,nullptr,0,0)>=0;
 unsigned char chunk[65536],digest[32]{};DWORD read=0;
 while(ok){if(!ReadFile(file,chunk,sizeof chunk,&read,nullptr)){ok=false;break;}if(!read)break;ok=BCryptHashData(hash,chunk,read,0)>=0;}
 if(ok)ok=BCryptFinishHash(hash,digest,sizeof digest,0)>=0;if(hash)BCryptDestroyHash(hash);if(algorithm)BCryptCloseAlgorithmProvider(algorithm,0);CloseHandle(file);
 const char hex[]="0123456789ABCDEF";std::string value;for(auto b:digest){value+=hex[b>>4];value+=hex[b&15];}auto expected=e.sha256;std::transform(expected.begin(),expected.end(),expected.begin(),[](char c){return c>='a'&&c<='f'?static_cast<char>(c-'a'+'A'):c;});return ok&&value==expected;
}
} } }
