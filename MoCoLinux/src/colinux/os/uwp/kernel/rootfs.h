/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include <string>
#include <cstdint>
namespace moco { namespace uwp { namespace kernel {
struct RootfsOptions {bool prepare=false;bool console=false;std::string shell="/bin/sh";std::wstring bundlePath;};
struct RootfsMount {std::int64_t oldRoot=-1;bool mounted=false,entered=false;};
std::int64_t ImportRootfsBundle(const wchar_t* bundle,const char* target);
std::int64_t EnterDistributionRoot(RootfsMount&);
std::int64_t LeaveDistributionRoot(RootfsMount&);
} } }
