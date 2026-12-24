/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "lkl_disk.h"
#include "../user/native_host.h"
#include <windows.h>
#include <fileapifromapp.h>
#include <algorithm>
namespace {
moco::uwp::BlockImage disk;
}
namespace moco { namespace uwp { namespace kernel {
bool OpenKernelDisk(const wchar_t* path) { return path && disk.Open(path, true); }
bool KernelDiskPresent() {return disk.Size()!=0;}
bool FlushKernelDisk() { return disk.Flush(); }
bool CopyKernelDiskCheckpoint(const wchar_t* target) {
    const auto size=disk.Size();if(!size || !target) return false;
    HANDLE file=CreateFileFromAppW(target,GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(file==INVALID_HANDLE_VALUE) return false;
    unsigned char bytes[65536];bool ok=true;
    for(std::uint64_t offset=0;ok && offset<size;) {
        const auto count=static_cast<DWORD>((std::min)(std::uint64_t(sizeof(bytes)),size-offset));DWORD written=0;
        ok=disk.Read(offset,bytes,count) && WriteFile(file,bytes,count,&written,nullptr) && written==count;offset+=count;
    }
    if(ok) ok=FlushFileBuffers(file)!=FALSE;CloseHandle(file);return ok;
}
void CloseKernelDisk() { disk.Close(); }
} } }
// Explicit, LP64/LLP64-independent ABI. Names match the prefixed GNU object.
extern "C" unsigned long long moco_kernel_moco_uwp_disk_capacity() { return disk.Size(); }
extern "C" int moco_kernel_moco_uwp_disk_transfer(unsigned long long offset, void* buffer, unsigned bytes, int write)
{
    return (write ? disk.Write(offset, buffer, bytes) : disk.Read(offset, buffer, bytes)) ? 0 : -5;
}
extern "C" int moco_kernel_moco_uwp_disk_flush() { return disk.Flush() ? 0 : -5; }
