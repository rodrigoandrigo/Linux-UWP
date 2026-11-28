/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include "native_region.h"
#include "user_address_space.h"
#include <algorithm>
#include <array>
#include <memory>

namespace moco { namespace uwp {
// Backing identity is shared by inherited MAP_SHARED banks. CPU execution is
// cooperative; publish before switching banks, materialize on activation.
struct NativeSharedMapping { explicit NativeSharedMapping(std::size_t size):bytes(size) {} std::vector<unsigned char> bytes; };
// Per-execution anonymous CPU mappings. No address-space isolation or W+X.
class NativeMappings final : public UserAddressSpace {
    struct Mapping {
        std::unique_ptr<NativeRegion> region;
        std::vector<unsigned char> present;
        std::shared_ptr<NativeSharedMapping> shared;
    };
    std::vector<Mapping> mappings_;
    std::size_t allocated_ = 0;
    bool retained_ = false;
    static bool Present(const Mapping& mapping) {
        return std::find(mapping.present.begin(), mapping.present.end(), 1) != mapping.present.end();
    }
    static bool Length(std::uint64_t address, std::uint64_t length, std::uint64_t& rounded) {
        if (address % 4096 || !length || length > 64 * 1024 * 1024) return false;
        rounded = (length + 4095) & ~std::uint64_t(4095);
        return address <= UINT64_MAX - rounded;
    }
    static bool Access(unsigned protection, NativeRegion::Access& access) {
        switch (protection) {
        case 0: access = NativeRegion::Access::None; return true;
        case 1: access = NativeRegion::Access::Read; return true;
        case 2: case 3: access = NativeRegion::Access::ReadWrite; return true;
        // Executable anonymous mappings need instruction profiling/registration.
        default: return false;
        }
    }
    static bool Range(const Mapping& m, std::uint64_t address, std::size_t size, std::size_t& offset) {
        if (!Present(m)) return false;
        const auto base = reinterpret_cast<std::uintptr_t>(m.region->Base());
        if (address < base || address - base > m.region->Size() || size > m.region->Size() - (address - base)) return false;
        offset = static_cast<std::size_t>(address - base);
        if (size) for (auto p = offset / 4096; p <= (offset + size - 1) / 4096; ++p)
            if (!m.present[p]) return false;
        return true;
    }
public:
    struct FrozenMapping { NativeRegion::Image region; std::vector<unsigned char> present; std::shared_ptr<NativeSharedMapping> shared; };
    struct Image { std::vector<FrozenMapping> mappings; };
private:
    static std::int64_t Validate(const Image& image, std::size_t& total) {
        total = 0;
        if (image.mappings.size() > 256) return -22;
        for (std::size_t i = 0; i < image.mappings.size(); ++i) {
            const auto& frozen = image.mappings[i]; const auto& region = frozen.region;
            const auto size = region.bytes.size();
            if (!region.address || region.address < 65536 || region.address % 65536 || !size || size % 4096 ||
                size > 64 * 1024 * 1024 - total || size > UINTPTR_MAX - region.address ||
                region.access.size() != size / 4096 || frozen.present.size() != region.access.size() ||
                (frozen.shared && frozen.shared->bytes.size()!=size)) return -22;
            bool any = false;
            for (std::size_t page = 0; page < frozen.present.size(); ++page) {
                const auto access = region.access[page];
                if (frozen.present[page] > 1 || (!frozen.present[page] && access != NativeRegion::Access::None) ||
                    (access != NativeRegion::Access::None && access != NativeRegion::Access::Read &&
                    access != NativeRegion::Access::ReadWrite)) return -22;
                any = any || frozen.present[page] != 0;
            }
            if (!any) return -22;
            for (std::size_t j = 0; j < i; ++j) {
                const auto& other = image.mappings[j].region;
                if (region.address < other.address + other.bytes.size() && other.address < region.address + size) return -22;
            }
            total += size;
        }
        return 0;
    }
    static void Publish(const Mapping& mapping,const NativeRegion::Image& region) {
        if (!mapping.shared) return;
        for (std::size_t page=0;page<mapping.present.size();++page) if(mapping.present[page])
            std::copy_n(region.bytes.data()+page*4096,4096,mapping.shared->bytes.data()+page*4096);
    }
    static NativeRegion::Image Resolve(const FrozenMapping& frozen) {
        auto image=frozen.region;
        if(frozen.shared) for(std::size_t page=0;page<frozen.present.size();++page) if(frozen.present[page])
            std::copy_n(frozen.shared->bytes.data()+page*4096,4096,image.bytes.data()+page*4096);
        return image;
    }
    static std::vector<NativeRegion::Image> Resolve(const Image& image) {
        std::vector<NativeRegion::Image> result; result.reserve(image.mappings.size());
        for(const auto& mapping:image.mappings) result.push_back(Resolve(mapping));
        return result;
    }
public:
    std::int64_t PublishShared() {
        for (auto& mapping:mappings_) if(mapping.shared && Present(mapping)) {
            NativeRegion::Image snapshot;
            if(!mapping.region->Capture(snapshot)) return -5;
            Publish(mapping,snapshot);
        }
        return 0;
    }
    std::int64_t Capture(Image& output) {
        try {
            Image next;
            next.mappings.reserve(mappings_.size());
            for (auto& mapping : mappings_) {
                if (!Present(mapping)) continue;
                FrozenMapping frozen;
                frozen.present = mapping.present;
                if (!mapping.region->Capture(frozen.region)) {
                    if (!mapping.region->Base()) Reset();
                    return -5;
                }
                Publish(mapping,frozen.region); frozen.shared=mapping.shared;
                // Logical munmap holes have no process contents to inherit.
                for (std::size_t page = 0; page < frozen.present.size(); ++page) if (!frozen.present[page])
                    std::fill(frozen.region.bytes.begin() + page * 4096, frozen.region.bytes.begin() + (page + 1) * 4096, static_cast<unsigned char>(0));
                next.mappings.push_back(std::move(frozen));
            }
            output = std::move(next); return 0;
        } catch (const std::bad_alloc&) { return -12; }
    }
    void Reset() { mappings_.clear(); allocated_ = 0; retained_ = false; }
    void ReleaseUnused(const Image* const* banks, std::size_t count) {
        for (auto it=mappings_.begin();it!=mappings_.end();) {
            bool used=Present(*it);
            const auto address=reinterpret_cast<std::uintptr_t>(it->region->Base());
            for (std::size_t i=0;i<count && !used;++i) for (const auto& frozen : banks[i]->mappings)
                if (frozen.region.address==address) { used=true; break; }
            if (!used) { allocated_-=it->region->Size(); it=mappings_.erase(it); } else ++it;
        }
    }
    // Activate differing mapping sets while retaining every backing reservation.
    // Images must refer to whole original reservations; overlapping geometries
    // are rejected. The shared pool has the existing 64 MiB / 256 extent limit.
    std::int64_t SwitchBank(const Image& image) {
        std::size_t total;
        const auto valid = Validate(image,total);
        if (valid) return valid;
        const auto originalCount = mappings_.size(), originalBytes = allocated_;
        try {
            Image previous;
            const auto captured = Capture(previous);
            if (captured) return captured;
            auto contents=Resolve(image);
            std::array<std::size_t,256> bindings{};
            std::vector<std::vector<unsigned char>> presence;
            mappings_.reserve(256);
            auto discardNew = [&]() { mappings_.resize(originalCount); allocated_ = originalBytes; };
            for (std::size_t i=0;i<image.mappings.size();++i) {
                const auto& frozen = image.mappings[i];
                auto index = mappings_.size();
                for (std::size_t j=0;j<mappings_.size();++j) {
                    const auto base = reinterpret_cast<std::uintptr_t>(mappings_[j].region->Base());
                    const auto size = mappings_[j].region->Size();
                    if (base == frozen.region.address && size == frozen.region.bytes.size()) { index=j; break; }
                    if (base < frozen.region.address+frozen.region.bytes.size() && frozen.region.address < base+size) {
                        discardNew(); return -95;
                    }
                }
                if (index == mappings_.size()) {
                    if (index >= 256 || frozen.region.bytes.size() > 64*1024*1024-allocated_) { discardNew(); return -12; }
                    Mapping next;
                    next.present.assign(frozen.present.size(),0);
                    next.region = std::make_unique<NativeRegion>();
                    if (!next.region->Restore(contents[i])) {
                        const auto error = next.region->LastError() == 487 ? -17 : -12;
                        discardNew(); return error;
                    }
                    if (!next.region->Protect(0,next.region->Size(),NativeRegion::Access::None)) { discardNew(); return -13; }
                    allocated_ += next.region->Size(); mappings_.push_back(std::move(next));
                }
                bindings[i]=index;
            }
            presence.reserve(mappings_.size());
            for (const auto& mapping : mappings_) presence.emplace_back(mapping.present.size(),static_cast<unsigned char>(0));
            for (std::size_t i=0;i<image.mappings.size();++i) presence[bindings[i]]=image.mappings[i].present;
            bool installed = true;
            for (auto& mapping : mappings_)
                if (!mapping.region->Protect(0,mapping.region->Size(),NativeRegion::Access::None)) { installed=false; break; }
            if (installed) for (std::size_t i=0;i<image.mappings.size();++i)
                if (!mappings_[bindings[i]].region->Install(contents[i])) { installed=false; break; }
            if (!installed) {
                bool rollback=true;
                for (auto& mapping : mappings_) {
                    const FrozenMapping* old=nullptr;
                    for (const auto& frozen : previous.mappings)
                        if (frozen.region.address == reinterpret_cast<std::uintptr_t>(mapping.region->Base())) { old=&frozen; break; }
                    if (old ? !mapping.region->Install(old->region) :
                        !mapping.region->Protect(0,mapping.region->Size(),NativeRegion::Access::None)) rollback=false;
                }
                if (!rollback) { Reset(); return -5; }
                discardNew(); return -13;
            }
            for (std::size_t i=0;i<mappings_.size();++i) { mappings_[i].present.swap(presence[i]); mappings_[i].shared.reset(); }
            for (std::size_t i=0;i<image.mappings.size();++i) mappings_[bindings[i]].shared=image.mappings[i].shared;
            retained_=true; return 0;
        } catch (const std::bad_alloc&) {
            // All allocating operations precede mutation of existing mappings.
            mappings_.resize(originalCount); allocated_=originalBytes; return -12;
        }
    }
    // Stable-reservation switch for banks with the same allocation extents.
    std::int64_t Apply(const Image& image) {
        if (retained_) return SwitchBank(image);
        std::size_t total;
        const auto valid = Validate(image, total);
        if (valid) return valid;
        if (image.mappings.size() != mappings_.size()) return -95;
        std::array<Mapping*, 256> bindings{};
        for (std::size_t i = 0; i < image.mappings.size(); ++i) {
            const auto& region = image.mappings[i].region;
            for (auto& mapping : mappings_) if (reinterpret_cast<std::uintptr_t>(mapping.region->Base()) == region.address &&
                mapping.region->Size() == region.bytes.size()) { bindings[i] = &mapping; break; }
            if (!bindings[i]) return -95;
        }
        try {
            std::vector<std::vector<unsigned char>> presence;
            presence.reserve(image.mappings.size());
            for (const auto& mapping : image.mappings) presence.push_back(mapping.present);
            Image previous;
            const auto captured = Capture(previous);
            if (captured) return captured;
            auto contents=Resolve(image);
            for (std::size_t i = 0; i < image.mappings.size(); ++i) if (!bindings[i]->region->Install(contents[i])) {
                bool rollback = true;
                for (std::size_t j = 0; j < mappings_.size(); ++j)
                    if (!mappings_[j].region->Install(previous.mappings[j].region)) rollback = false;
                if (!rollback) { Reset(); return -5; }
                return -13;
            }
            for (std::size_t i = 0; i < image.mappings.size(); ++i) { bindings[i]->present.swap(presence[i]); bindings[i]->shared=image.mappings[i].shared; }
            return 0;
        } catch (const std::bad_alloc&) { return -12; }
    }
    std::int64_t Restore(const Image& image) {
        if (!mappings_.empty()) return -16;
        std::size_t total;
        const auto valid = Validate(image, total);
        if (valid) return valid;
        try {
            std::vector<Mapping> next;
            next.reserve(image.mappings.size());
            for (const auto& frozen : image.mappings) {
                Mapping mapping;
                mapping.present = frozen.present; mapping.shared=frozen.shared;
                mapping.region = std::make_unique<NativeRegion>();
                if (!mapping.region->Restore(Resolve(frozen))) return mapping.region->LastError() == 487 ? -17 : -12;
                next.push_back(std::move(mapping));
            }
            mappings_.swap(next); allocated_ = total; return 0;
        } catch (const std::bad_alloc&) { return -12; }
    }
    bool CopyIn(void* output, std::uint64_t address, std::size_t size) const override {
        for (const auto& m : mappings_) {
            std::size_t offset;
            if (Range(m, address, size, offset)) return m.region->Read(offset, output, size);
        }
        return false;
    }
    bool CopyOut(std::uint64_t address, const void* input, std::size_t size) override {
        for (const auto& m : mappings_) {
            std::size_t offset;
            if (Range(m, address, size, offset)) return m.region->Write(offset, input, size);
        }
        return false;
    }
    std::int64_t MapAnonymous(std::uint64_t address,std::uint64_t length,unsigned protection,bool exact=false) override { return Map(address,length,protection,exact,false); }
    std::int64_t MapSharedAnonymous(std::uint64_t address,std::uint64_t length,unsigned protection,bool exact=false) override { return Map(address,length,protection,exact,true); }
    std::int64_t Map(std::uint64_t address,std::uint64_t length,unsigned protection,bool exact,bool shared) {
        std::uint64_t rounded;
        NativeRegion::Access access;
        if (!Length(exact ? address : 0, length, rounded) || protection & ~7u) return -22;
        if (!Access(protection, access)) return -95;
        if (exact && (!address || address % 65536)) return -95; // Windows reservation granularity
        auto backing=shared ? std::make_shared<NativeSharedMapping>(static_cast<std::size_t>(rounded)) : nullptr;
        if (retained_) for (auto& mapping : mappings_) {
            const auto base = reinterpret_cast<std::uintptr_t>(mapping.region->Base());
            if (Present(mapping) || mapping.region->Size()!=rounded || (exact && base!=address)) continue;
            NativeRegion::Image zero;
            zero.address=base; zero.bytes.resize(static_cast<std::size_t>(rounded));
            zero.access.assign(static_cast<std::size_t>(rounded/4096),access);
            if (!mapping.region->Apply(zero)) {
                if (!mapping.region->Base()) { Reset(); return -5; }
                return -13;
            }
            mapping.shared=std::move(backing);
            std::fill(mapping.present.begin(),mapping.present.end(),static_cast<unsigned char>(1));
            return static_cast<std::int64_t>(base);
        }
        if (rounded > 64 * 1024 * 1024 - allocated_ || mappings_.size() >= 256) return -12;
        Mapping m; m.shared=std::move(backing);
        m.region = std::make_unique<NativeRegion>();
        m.present.assign(static_cast<std::size_t>(rounded / 4096), 1);
        if (!m.region->Allocate(static_cast<std::size_t>(rounded), exact ? static_cast<std::uintptr_t>(address) : 0))
            return exact && m.region->LastError() == 487 ? -17 : -12;
        if (!m.region->Protect(0, static_cast<std::size_t>(rounded), access)) return -13;
        const auto base = reinterpret_cast<std::uintptr_t>(m.region->Base());
        mappings_.push_back(std::move(m));
        allocated_ += static_cast<std::size_t>(rounded);
        return static_cast<std::int64_t>(base);
    }
    std::int64_t Protect(std::uint64_t address, std::uint64_t length, unsigned protection) override {
        std::uint64_t rounded;
        NativeRegion::Access access;
        if (address % 4096 || protection & ~7u) return -22;
        if (!length) return 0;
        if (!Length(address, length, rounded)) return -22;
        if (!Access(protection, access)) return -95;
        for (auto& m : mappings_) {
            std::size_t offset;
            if (Range(m, address, static_cast<std::size_t>(rounded), offset))
                return m.region->Protect(offset, static_cast<std::size_t>(rounded), access) ? 0 : -13;
        }
        return -12;
    }
    std::int64_t Unmap(std::uint64_t address, std::uint64_t length) override {
        std::uint64_t rounded;
        if (!Length(address, length, rounded)) return -22;
        const auto end = address + rounded;
        for (auto it = mappings_.begin(); it != mappings_.end();) {
            const auto base = reinterpret_cast<std::uintptr_t>(it->region->Base());
            const auto first = (std::max)(address, std::uint64_t(base));
            const auto last = (std::min)(end, std::uint64_t(base + it->region->Size()));
            if (first < last) {
                if (it->shared) {
                    NativeRegion::Image snapshot;
                    if (!it->region->Capture(snapshot)) return -5;
                    Publish(*it,snapshot);
                }
                const auto offset = static_cast<std::size_t>(first - base);
                if (!it->region->Protect(offset, static_cast<std::size_t>(last - first), NativeRegion::Access::None)) return -13;
                std::fill(it->present.begin() + offset / 4096, it->present.begin() + (last - base) / 4096, static_cast<unsigned char>(0));
            }
            if (!retained_ && !Present(*it)) {
                allocated_ -= it->region->Size();
                it = mappings_.erase(it);
            } else ++it;
        }
        return 0;
    }
};
} }
