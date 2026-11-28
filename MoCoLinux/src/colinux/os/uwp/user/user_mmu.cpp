/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "user_mmu.h"
#include <algorithm>
#include <cstring>
#include <new>
#include <vector>

namespace moco { namespace uwp {
bool UserMmu::Rounded(std::uint64_t length, std::uint64_t& rounded)
{
    if (!length || length > UserEnd - PageSize) return false;
    rounded = (length + PageSize - 1) & ~(PageSize - 1);
    return true;
}
bool UserMmu::ValidRange(std::uint64_t address, std::uint64_t length)
{
    return address >= UserBegin && address < UserEnd && length <= UserEnd - address;
}
bool UserMmu::Free(std::uint64_t address, std::uint64_t length) const
{
    auto next = pages_.lower_bound(address);
    return next == pages_.end() || next->first >= address + length;
}
std::int64_t UserMmu::MapAnonymous(std::uint64_t hint, std::uint64_t length,
    unsigned protection, bool exact)
{
    if (protection & ~7u) return -22;
    if (protection & 4u) return -95; // executable memory not implemented
    std::uint64_t size;
    if (!Rounded(length, size)) return -22;
    std::lock_guard<std::mutex> lock(mutex_);
    if (size / PageSize > budget_ - pages_.size()) return -12;
    std::uint64_t address = hint & ~(PageSize - 1);
    if (exact && (hint != address || !ValidRange(address, size))) return -22;
    if (!ValidRange(address, size) || !Free(address, size)) {
        if (exact) return -17;
        address = 0x10000000;
        for (const auto& page : pages_) {
            if (page.first < address) continue;
            if (page.first - address >= size) break;
            address = page.first + PageSize;
        }
        if (!ValidRange(address, size)) return -12;
    }
    try {
        // Build a transaction: allocation failure cannot leave partial mappings.
        auto next = pages_;
        for (std::uint64_t offset = 0; offset < size; offset += PageSize)
            next.emplace(address + offset, Entry{std::make_shared<Page>(), protection});
        pages_.swap(next);
    } catch (const std::bad_alloc&) { return -12; }
    return static_cast<std::int64_t>(address);
}
std::int64_t UserMmu::Unmap(std::uint64_t address, std::uint64_t length)
{
    std::uint64_t size;
    if (address % PageSize || !Rounded(length, size) || !ValidRange(address, size)) return -22;
    std::lock_guard<std::mutex> lock(mutex_);
    pages_.erase(pages_.lower_bound(address), pages_.lower_bound(address + size));
    return 0;
}
std::int64_t UserMmu::Protect(std::uint64_t address, std::uint64_t length, unsigned protection)
{
    if (protection & ~7u) return -22;
    if (protection & 4u) return -95;
    if (address % PageSize || !ValidRange(address, 0)) return -22;
    if (!length) return 0;
    std::uint64_t size;
    if (!Rounded(length, size) || !ValidRange(address, size)) return -22;
    std::lock_guard<std::mutex> lock(mutex_);
    if (!Check(address, size, 0)) return -12;
    for (auto it = pages_.lower_bound(address); it != pages_.end() && it->first < address + size; ++it)
        it->second.protection = protection;
    return 0;
}
bool UserMmu::Check(std::uint64_t address, std::uint64_t length, unsigned access) const
{
    if (!length) return true;
    if (!ValidRange(address, length)) return false;
    const auto last = (address + length - 1) & ~(PageSize - 1);
    for (auto base = address & ~(PageSize - 1); ; base += PageSize) {
        auto it = pages_.find(base);
        if (it == pages_.end() || (it->second.protection & access) != access) return false;
        if (base == last) return true;
    }
}
bool UserMmu::CopyIn(void* host, std::uint64_t guest, std::size_t length) const
{
    std::lock_guard<std::mutex> lock(mutex_);
    if ((length && !host) || !Check(guest, length, 1)) return false;
    auto output = static_cast<unsigned char*>(host);
    while (length) {
        const auto offset = static_cast<std::size_t>(guest % PageSize);
        const auto count = (std::min)(length, std::size_t(PageSize) - offset);
        const auto& page = pages_.find(guest - offset)->second.data;
        std::memcpy(output, page->data() + offset, count);
        output += count; guest += count; length -= count;
    }
    return true;
}
bool UserMmu::CopyOut(std::uint64_t guest, const void* host, std::size_t length)
{
    std::lock_guard<std::mutex> lock(mutex_);
    if ((length && !host) || !Check(guest, length, 2)) return false;
    if (!length) return true;
    try {
        std::vector<std::pair<std::uint64_t, std::shared_ptr<Page>>> copies;
        const auto last = (guest + length - 1) & ~(PageSize - 1);
        for (auto base = guest & ~(PageSize - 1); ; base += PageSize) {
            const auto& page = pages_.find(base)->second.data;
            if (page.use_count() > 1) copies.emplace_back(base, std::make_shared<Page>(*page));
            if (base == last) break;
        }
        for (auto& copy : copies) pages_.find(copy.first)->second.data = std::move(copy.second);
    } catch (const std::bad_alloc&) { return false; }
    auto input = static_cast<const unsigned char*>(host);
    while (length) {
        const auto offset = static_cast<std::size_t>(guest % PageSize);
        const auto count = (std::min)(length, std::size_t(PageSize) - offset);
        auto& page = pages_.find(guest - offset)->second.data;
        std::memcpy(page->data() + offset, input, count);
        input += count; guest += count; length -= count;
    }
    return true;
}
std::unique_ptr<UserMmu> UserMmu::Clone() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    try {
        std::unique_ptr<UserMmu> child(new UserMmu(budget_));
        child->pages_ = pages_;
        return child;
    } catch (const std::bad_alloc&) { return nullptr; }
}
std::size_t UserMmu::MappedPages() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return pages_.size();
}
} }
