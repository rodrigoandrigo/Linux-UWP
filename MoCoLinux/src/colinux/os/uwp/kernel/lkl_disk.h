/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
namespace moco { namespace uwp { namespace kernel {
// Configure only before kernel boot; close only after its halt.
bool OpenKernelDisk(const wchar_t* path);
bool FlushKernelDisk();
void CloseKernelDisk();
} } }
