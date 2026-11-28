/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include <cstdint>
#include <cstddef>
namespace moco { namespace uwp { namespace kernel {
struct StatxTime { std::int64_t seconds; std::uint32_t nanoseconds; std::int32_t reserved; };
struct Statx {
    std::uint32_t mask, blockSize;
    std::uint64_t attributes;
    std::uint32_t links, uid, gid;
    std::uint16_t mode, reserved;
    std::uint64_t inode, size, blocks, attributesMask;
    StatxTime accessed, created, changed, modified;
    std::uint32_t deviceMajor, deviceMinor, filesystemMajor, filesystemMinor;
    std::uint64_t tail[14];
};
struct X64Stat {
    std::uint64_t device, inode, links;
    std::uint32_t mode, uid, gid, padding;
    std::uint64_t specialDevice;
    std::int64_t size, blockSize, blocks;
    struct Time { std::int64_t seconds, nanoseconds; } accessed, modified, changed;
    std::int64_t unused[3];
};
static_assert(sizeof(Statx) == 256 && offsetof(Statx, accessed) == 64 && offsetof(Statx, deviceMajor) == 128, "Linux statx UAPI");
static_assert(sizeof(X64Stat) == 144 && offsetof(X64Stat, mode) == 24 && offsetof(X64Stat, accessed) == 72, "Linux x86-64 stat UAPI");
inline std::uint64_t DeviceNumber(std::uint32_t major, std::uint32_t minor) {
    return (minor & 255u) | (std::uint64_t(major & 4095u) << 8) |
        (std::uint64_t(minor & ~255u) << 12) | (std::uint64_t(major & ~4095u) << 32);
}
inline X64Stat LegacyStat(const Statx& input) {
    X64Stat result{};
    result.device = DeviceNumber(input.filesystemMajor, input.filesystemMinor);
    result.inode = input.inode; result.links = input.links;
    result.mode = input.mode; result.uid = input.uid; result.gid = input.gid;
    result.specialDevice = DeviceNumber(input.deviceMajor, input.deviceMinor);
    result.size = static_cast<std::int64_t>(input.size); result.blockSize = input.blockSize;
    result.blocks = static_cast<std::int64_t>(input.blocks);
    result.accessed = {input.accessed.seconds, input.accessed.nanoseconds};
    result.modified = {input.modified.seconds, input.modified.nanoseconds};
    result.changed = {input.changed.seconds, input.changed.nanoseconds};
    return result;
}
} } }
