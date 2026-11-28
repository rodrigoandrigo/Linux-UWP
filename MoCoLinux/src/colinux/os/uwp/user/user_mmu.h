/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include "user_address_space.h"
#include <array>
#include <cstdint>
#include <cstddef>
#include <map>
#include <memory>
#include <mutex>

namespace moco { namespace uwp {
// Logical user address space. All guest accesses MUST use CopyIn/CopyOut.
// Does not map guest pointers at native host addresses or protect native loads.
class UserMmu final : public UserAddressSpace {
public:
    static constexpr std::uint64_t PageSize = 4096;
    static constexpr std::uint64_t UserBegin = 0x10000;
    static constexpr std::uint64_t UserEnd = 0x800000000000ULL;
    explicit UserMmu(std::size_t pageBudget = 16384) : budget_(pageBudget) {}
    std::int64_t MapAnonymous(std::uint64_t hint, std::uint64_t length,
        unsigned protection, bool exact = false);
    std::int64_t Unmap(std::uint64_t address, std::uint64_t length);
    std::int64_t Protect(std::uint64_t address, std::uint64_t length, unsigned protection);
    bool CopyIn(void* host, std::uint64_t guest, std::size_t length) const;
    bool CopyOut(std::uint64_t guest, const void* host, std::size_t length);
    std::unique_ptr<UserMmu> Clone() const;
    std::size_t MappedPages() const;
private:
    using Page = std::array<unsigned char, 4096>;
    struct Entry { std::shared_ptr<Page> data; unsigned protection; };
    static bool Rounded(std::uint64_t length, std::uint64_t& rounded);
    static bool ValidRange(std::uint64_t address, std::uint64_t length);
    bool Check(std::uint64_t address, std::uint64_t length, unsigned access) const;
    bool Free(std::uint64_t address, std::uint64_t length) const;
    mutable std::mutex mutex_;
    std::map<std::uint64_t, Entry> pages_;
    std::size_t budget_;
};
} }
