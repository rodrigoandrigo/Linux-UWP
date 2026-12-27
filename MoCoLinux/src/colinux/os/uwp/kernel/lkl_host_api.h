/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include <string>
struct lkl_host_operations;
namespace moco { namespace uwp { namespace kernel {
lkl_host_operations* HostOperations();
std::string TakeKernelLog();
bool SetKernelLogFile(const wchar_t* path);
bool TakeKernelTtySignal(unsigned& pty,unsigned& signal);
void ResetKernelTtySignals();
bool OpenKernelDisk(const wchar_t* path);
bool FlushKernelDisk();
void CloseKernelDisk();
} } }
