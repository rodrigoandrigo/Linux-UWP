/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include <windows.h>
#include <fileapifromapp.h>
#include <algorithm>
#include <functional>
#include <mutex>
#include <string>
namespace moco { namespace uwp { namespace diagnostics {
struct Statistics { unsigned long long records=0,callbacks=0,errors=0,rotations=0; DWORD lastError=0; };
struct State {
    std::mutex mutex; HANDLE file=INVALID_HANDLE_VALUE; std::function<void(const std::string&)> callback;
    std::string correlation; Statistics stats; unsigned long long bytes=0,limit=4*1024*1024;
    ~State() { if(file!=INVALID_HANDLE_VALUE) CloseHandle(file); }
};
inline State& Shared() { static State state;return state; }
inline std::string Json(const std::string& input) {
    std::string out="\""; const char hex[]="0123456789abcdef";
    for(unsigned char c:input) {if(c=='"' || c=='\\') {out+='\\';out+=char(c);}else if(c<32 || c>=127) {out+="\\u00";out+=hex[c>>4];out+=hex[c&15];}else out+=char(c);}
    return out+'"';
}
inline bool Open(const wchar_t* path,unsigned long long limit=4*1024*1024) {
    auto& s=Shared();std::lock_guard<std::mutex> lock(s.mutex);
    if(s.file!=INVALID_HANDLE_VALUE) {FlushFileBuffers(s.file);CloseHandle(s.file);s.file=INVALID_HANDLE_VALUE;}
    s.bytes=0;s.limit=(std::max)(limit,65536ULL);
    if(!path) return true;
    s.file=CreateFileFromAppW(path,GENERIC_WRITE,FILE_SHARE_READ,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(s.file==INVALID_HANDLE_VALUE) {++s.stats.errors;s.stats.lastError=GetLastError();return false;}return true;
}
inline void SetCallback(std::function<void(const std::string&)> callback) {auto& s=Shared();std::lock_guard<std::mutex> lock(s.mutex);s.callback=std::move(callback);}
inline void Correlate(const std::string& value) {auto& s=Shared();std::lock_guard<std::mutex> lock(s.mutex);s.correlation=value.substr(0,96);}
inline Statistics Snapshot() {auto& s=Shared();std::lock_guard<std::mutex> lock(s.mutex);return s.stats;}
inline bool Flush() {
    auto& s=Shared();std::lock_guard<std::mutex> lock(s.mutex);
    if(s.file==INVALID_HANDLE_VALUE) return false;
    if(FlushFileBuffers(s.file)) return true;++s.stats.errors;s.stats.lastError=GetLastError();return false;
}
inline void Emit(const char* channel,const char* data,std::size_t length) noexcept {
    static thread_local bool inCallback=false;
    try {for(std::size_t offset=0;offset<length;) {
        auto size=(std::min)(std::size_t(8192),length-offset);std::string line;std::function<void(const std::string&)> callback;
        auto& s=Shared();{
            std::lock_guard<std::mutex> lock(s.mutex);
            line="{\"sequence\":"+std::to_string(++s.stats.records)+",\"ticks_ms\":"+std::to_string(GetTickCount64())+
                ",\"request\":"+Json(s.correlation)+",\"channel\":"+Json(channel)+",\"message\":"+Json(std::string(data+offset,size))+"}\n";
            if(s.file!=INVALID_HANDLE_VALUE) {
                bool ok=true;
                if(s.bytes+line.size()>s.limit) {LARGE_INTEGER zero{};ok=SetFilePointerEx(s.file,zero,nullptr,FILE_BEGIN) && SetEndOfFile(s.file);if(ok) {s.bytes=0;++s.stats.rotations;}}
                for(std::size_t done=0;ok && done<line.size();) {DWORD n=0;ok=WriteFile(s.file,line.data()+done,static_cast<DWORD>(line.size()-done),&n,nullptr)!=FALSE && n>0;if(ok) {done+=n;s.bytes+=n;}}
                if(!ok) {++s.stats.errors;s.stats.lastError=GetLastError();}
            }
            callback=s.callback;
        }
        if(callback && !inCallback) {
            inCallback=true;try {callback(line);std::lock_guard<std::mutex> lock(s.mutex);++s.stats.callbacks;}
            catch(...) {std::lock_guard<std::mutex> lock(s.mutex);++s.stats.errors;}inCallback=false;
        }
        offset+=size;
    }}catch(...) {}
}
inline void Emit(const char* channel,const std::string& text) noexcept {Emit(channel,text.data(),text.size());}
} } }
