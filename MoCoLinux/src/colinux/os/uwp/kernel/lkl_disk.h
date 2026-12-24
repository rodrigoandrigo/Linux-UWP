/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
namespace moco { namespace uwp { namespace kernel {
// Configure only before kernel boot; close only after its halt.
bool OpenKernelDisk(const wchar_t* path);
bool FlushKernelDisk();
bool KernelDiskPresent();
// Diagnostic snapshot through the existing exclusive handle; caller must have
// paused the guest and completed sync/flush first.
bool CopyKernelDiskCheckpoint(const wchar_t* target);
void CloseKernelDisk();
} } }
