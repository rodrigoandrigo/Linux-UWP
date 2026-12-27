/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include <cstddef>
#include <cstdint>
namespace moco { namespace uwp {
// Shared by every scheduler bookkeeping array. Tasks are allocated on demand.
constexpr std::size_t NativeTaskLimit=64;
constexpr unsigned NativeSyscallQuantum=32;
constexpr std::uint64_t NativeSnapshotBudget=512ULL*1024*1024;
inline bool NativeSnapshotFits(std::uint64_t resident,std::uint64_t additional) {
    return resident<=NativeSnapshotBudget && additional<=NativeSnapshotBudget-resident;
}
} }
