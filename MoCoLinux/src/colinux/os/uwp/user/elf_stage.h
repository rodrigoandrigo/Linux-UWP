/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include "user_mmu.h"
#include <vector>

namespace moco { namespace uwp {
struct StagedSegment { std::uint64_t address, size; std::uint32_t elfFlags; };
// Data staging only. No native code mapping, initial stack, PID or runnable state.
struct StagedElf {
    std::unique_ptr<UserMmu> memory;
    std::uint64_t entry = 0;
    std::uint64_t programHeaders = 0;
    std::uint16_t programHeaderSize = 0, programHeaderCount = 0;
    std::vector<StagedSegment> segments;
};
// Static little-endian ET_EXEC x86-64 subset. Output preserved on failure.
std::int64_t StageElf(const void* bytes, std::size_t size, StagedElf& output);
} }
