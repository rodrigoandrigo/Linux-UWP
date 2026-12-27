/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include <string>
#include <cstdint>
namespace moco { namespace uwp { namespace kernel {
struct DataVolume {
    std::wstring path;
    std::string filesystem="auto"; // auto, vfat, msdos, ntfs3; minix for distribution /home
    bool readOnly=true;
};
// Configure only before kernel boot; close only after its halt.
bool OpenKernelDisk(const wchar_t* path);
bool OpenKernelDataDisk(const DataVolume&);
bool KernelDataDiskPresent();
const char* KernelDataFilesystem();
bool KernelDataReadOnly();
bool FlushKernelDisk();
bool KernelDiskPresent();
std::uint64_t KernelDiskCapacity(unsigned index);
// Diagnostic snapshot through the existing exclusive handle; caller must have
// paused the guest and completed sync/flush first.
bool CopyKernelDiskCheckpoint(const wchar_t* target);
void CloseKernelDisk();
} } }
