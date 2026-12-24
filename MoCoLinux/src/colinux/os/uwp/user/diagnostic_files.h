/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include <windows.h>
#include <fileapifromapp.h>
#include <string>
namespace moco { namespace uwp { namespace diagnostics {
inline bool WriteAtomic(const std::wstring& path,const std::string& bytes,bool overwrite=true) {
    const auto temporary=path+L".tmp";
    HANDLE file=CreateFileFromAppW(temporary.c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(file==INVALID_HANDLE_VALUE) return false;
    DWORD n=0;const bool ok=WriteFile(file,bytes.data(),static_cast<DWORD>(bytes.size()),&n,nullptr)!=FALSE && n==bytes.size() && FlushFileBuffers(file);
    CloseHandle(file);if(!ok) return false;
    if(!overwrite) return MoveFileFromAppW(temporary.c_str(),path.c_str())!=FALSE;
    if(ReplaceFileFromAppW(path.c_str(),temporary.c_str(),nullptr,0,nullptr,nullptr)) return true;
    return GetLastError()==ERROR_FILE_NOT_FOUND && MoveFileFromAppW(temporary.c_str(),path.c_str())!=FALSE;
}
inline bool ReadBounded(const std::wstring& path,std::string& bytes,std::size_t limit=8192) {
    HANDLE file=CreateFileFromAppW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(file==INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size{};bool ok=GetFileSizeEx(file,&size)!=FALSE;
    if(ok && (size.QuadPart<0 || static_cast<unsigned long long>(size.QuadPart)>limit)) {ok=false;SetLastError(ERROR_FILE_TOO_LARGE);}
    if(ok) {bytes.resize(static_cast<std::size_t>(size.QuadPart));DWORD n=0;ok=ReadFile(file,bytes.empty()?nullptr:&bytes[0],static_cast<DWORD>(bytes.size()),&n,nullptr)!=FALSE && n==bytes.size();}
    const auto error=GetLastError();CloseHandle(file);if(!ok) SetLastError(error);return ok;
}
inline bool Archive(const std::wstring& path,const std::wstring& archive) {
    std::string bytes;if(ReadBounded(path,bytes,8*1024*1024)) return WriteAtomic(archive,bytes,false);
    const auto error=GetLastError();return error==ERROR_FILE_NOT_FOUND || error==ERROR_PATH_NOT_FOUND;
}
} } }
