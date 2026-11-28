/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include <cstddef>
#include <cstdint>
namespace moco { namespace uwp {
class UserAddressSpace {
public:
    virtual ~UserAddressSpace() = default;
    virtual bool CopyIn(void*, std::uint64_t, std::size_t) const = 0;
    virtual bool CopyOut(std::uint64_t, const void*, std::size_t) = 0;
    virtual std::int64_t MapAnonymous(std::uint64_t, std::uint64_t, unsigned, bool = false) = 0;
    virtual std::int64_t MapSharedAnonymous(std::uint64_t, std::uint64_t, unsigned, bool = false) { return -95; }
    virtual std::int64_t Protect(std::uint64_t, std::uint64_t, unsigned) = 0;
    virtual std::int64_t Unmap(std::uint64_t, std::uint64_t) = 0;
};
} }
