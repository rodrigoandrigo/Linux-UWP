/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
namespace moco { namespace uwp {
struct NativeProcFd {unsigned number=0;std::uint64_t flags=0,position=0,inode=0,mount=0;std::string target;};
struct NativeProcFiles {std::string cwd,root="/";std::vector<NativeProcFd> files;};
struct NativeProcMap {std::uint64_t low=0,high=0,offset=0,device=0,inode=0;unsigned protection=0;bool shared=false;std::string path;};
using NativeProcMaps=std::vector<NativeProcMap>;
// CPU is the executor worker time in 100ns units. RSS is logical guest backing.
// Unavailable hardware faults/block-I/O counters are zero, never inferred from
// bytes copied or Windows process counters.
struct NativeUsage {
    std::uint64_t cpu=0,peakKiB=0,switches=0;
    void Add(const NativeUsage& v){cpu+=v.cpu;peakKiB=(std::max)(peakKiB,v.peakKiB);switches+=v.switches;}
    std::array<std::int64_t,18> Abi()const {std::array<std::int64_t,18> v{};v[0]=cpu/10000000;v[1]=(cpu%10000000)/10;v[4]=peakKiB;v[16]=switches;return v;}
};
} }
