/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "lkl_disk.h"
#include "../user/native_host.h"
namespace {
moco::uwp::BlockImage disk;
}
namespace moco { namespace uwp { namespace kernel {
bool OpenKernelDisk(const wchar_t* path) { return path && disk.Open(path, true); }
bool FlushKernelDisk() { return disk.Flush(); }
void CloseKernelDisk() { disk.Close(); }
} } }
// Explicit, LP64/LLP64-independent ABI. Names match the prefixed GNU object.
extern "C" unsigned long long moco_kernel_moco_uwp_disk_capacity() { return disk.Size(); }
extern "C" int moco_kernel_moco_uwp_disk_transfer(unsigned long long offset, void* buffer, unsigned bytes, int write)
{
    return (write ? disk.Write(offset, buffer, bytes) : disk.Read(offset, buffer, bytes)) ? 0 : -5;
}
extern "C" int moco_kernel_moco_uwp_disk_flush() { return disk.Flush() ? 0 : -5; }
