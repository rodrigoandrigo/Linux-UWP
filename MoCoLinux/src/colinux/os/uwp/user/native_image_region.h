/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include "native_region.h"
#include <windows.h>
#include <algorithm>
#include <cstring>
#include <map>
#include <memory>

namespace moco { namespace uwp {
// Executable image backing in fixed Windows reservation units. Banks may
// overlap with different extents without releasing the original addresses.
// Caller must quiesce all native users before mutation. Not a sandbox.
class NativeImageRegion final {
    static constexpr std::size_t Cell=65536, Limit=64*1024*1024;
    std::map<std::uintptr_t,std::unique_ptr<NativeRegion>> cells_;
    std::uintptr_t base_=0;
    std::size_t size_=0;
    std::vector<NativeRegion::Access> access_;
    std::uint32_t error_=0;
    static bool Valid(const NativeRegion::Image& image) {
        if (image.address<Cell || image.address%Cell || image.bytes.empty() || image.bytes.size()%Cell ||
            image.bytes.size()>Limit || image.bytes.size()>UINTPTR_MAX-image.address ||
            image.access.size()!=image.bytes.size()/4096) return false;
        for (auto access : image.access) if (access!=NativeRegion::Access::None && access!=NativeRegion::Access::Read &&
            access!=NativeRegion::Access::ReadWrite && access!=NativeRegion::Access::ExecuteRead) return false;
        return true;
    }
    bool Check(std::size_t offset, std::size_t bytes, bool write) const {
        if (!base_ || offset>size_ || bytes>size_-offset) return false;
        if (bytes) for (auto page=offset/4096;page<=(offset+bytes-1)/4096;++page)
            if (access_[page]==NativeRegion::Access::None || (write && access_[page]!=NativeRegion::Access::ReadWrite)) return false;
        return true;
    }
    bool Permissions(std::uintptr_t base, const std::vector<NativeRegion::Access>& access) {
        for (std::size_t page=0;page<access.size();) {
            const auto address=base+page*4096, cell=address&~std::uintptr_t(Cell-1);
            auto end=page+1;
            while (end<access.size() && access[end]==access[page] && base+end*4096<cell+Cell) ++end;
            auto found=cells_.find(cell);
            if (found==cells_.end() || !found->second->Protect(address-cell,(end-page)*4096,access[page])) {
                error_=found==cells_.end() ? ERROR_INVALID_ADDRESS : found->second->LastError(); return false;
            }
            page=end;
        }
        return true;
    }
    bool Install(const NativeRegion::Image& image) {
        for (auto& cell : cells_) if (!cell.second->Protect(0,Cell,NativeRegion::Access::None)) {
            error_=cell.second->LastError(); return false;
        }
        for (std::size_t offset=0;offset<image.bytes.size();offset+=Cell) {
            auto found=cells_.find(image.address+offset);
            if (found==cells_.end() || !found->second->Protect(0,Cell,NativeRegion::Access::ReadWrite) ||
                !found->second->Write(0,image.bytes.data()+offset,Cell)) {
                error_=found==cells_.end() ? ERROR_INVALID_ADDRESS : found->second->LastError(); return false;
            }
        }
        return Permissions(image.address,image.access);
    }
public:
    using Access=NativeRegion::Access;
    using Image=NativeRegion::Image;
    void* Base() const { return reinterpret_cast<void*>(base_); }
    std::size_t Size() const { return size_; }
    const std::vector<Access>& ProcAccess()const {return access_;}
    std::uint32_t LastError() const { return error_; }
    bool SealRead(std::uint64_t address,std::uint64_t bytes) {
        if(address%4096 || !bytes || bytes>UINT64_MAX-4095 || address<base_) return false;
        const auto rounded=(bytes+4095)&~std::uint64_t(4095);
        return Check(static_cast<std::size_t>(address-base_),static_cast<std::size_t>(rounded),false) && Protect(static_cast<std::size_t>(address-base_),static_cast<std::size_t>(rounded),Access::Read);
    }
    void Reset() { cells_.clear(); base_=0; size_=0; access_.clear(); }
    void ReleaseUnused(const Image* const* banks, std::size_t count) {
        for (auto it=cells_.begin();it!=cells_.end();) {
            const auto address=it->first;
            bool used=base_ && address>=base_ && address-base_<size_;
            for (std::size_t i=0;i<count && !used;++i)
                used=address>=banks[i]->address && address-banks[i]->address<banks[i]->bytes.size();
            if (!used) it=cells_.erase(it); else ++it;
        }
    }
    bool Capture(Image& output) {
        if (!base_) { error_=ERROR_INVALID_ADDRESS; return false; }
        try {
            Image next; next.address=base_; next.access=access_; next.bytes.resize(size_);
            for (std::size_t offset=0;offset<size_;offset+=Cell) {
                auto found=cells_.find(base_+offset);
                Image captured;
                if (found==cells_.end() || !found->second->Capture(captured)) {
                    const auto error=found==cells_.end() ? ERROR_INVALID_ADDRESS : found->second->LastError();
                    if (found!=cells_.end() && !found->second->Base()) Reset();
                    error_=error; return false;
                }
                std::memcpy(next.bytes.data()+offset,captured.bytes.data(),Cell);
            }
            output=std::move(next); error_=ERROR_SUCCESS; return true;
        } catch (const std::bad_alloc&) { error_=ERROR_NOT_ENOUGH_MEMORY; return false; }
    }
    bool Apply(const Image& image) {
        if (!Valid(image)) { error_=ERROR_INVALID_DATA; return false; }
        std::vector<std::uintptr_t> added;
        auto discard=[&]() { for (auto address : added) cells_.erase(address); };
        try {
            added.reserve(image.bytes.size()/Cell);
            auto nextAccess=image.access;
            Image previous;
            if (base_ && !Capture(previous)) return false;
            for (std::size_t offset=0;offset<image.bytes.size();offset+=Cell) {
                const auto address=image.address+offset;
                if (cells_.find(address)!=cells_.end()) continue;
                if (cells_.size()>=Limit/Cell) { discard(); error_=ERROR_NOT_ENOUGH_MEMORY; return false; }
                auto cell=std::make_unique<NativeRegion>();
                if (!cell->Allocate(Cell,address) || !cell->Protect(0,Cell,Access::None)) {
                    const auto error=cell->LastError(); discard(); error_=error; return false;
                }
                cells_.emplace(address,std::move(cell)); added.push_back(address);
            }
            if (!Install(image)) {
                const auto error=error_;
                bool rollback=true;
                if (previous.address) rollback=Install(previous);
                else for (auto& cell : cells_) if (!cell.second->Protect(0,Cell,Access::None)) rollback=false;
                if (!rollback) Reset(); else discard();
                error_=error; return false;
            }
            base_=image.address; size_=image.bytes.size(); access_.swap(nextAccess);
            error_=ERROR_SUCCESS; return true;
        } catch (const std::bad_alloc&) { discard(); error_=ERROR_NOT_ENOUGH_MEMORY; return false; }
    }
    bool Allocate(std::size_t bytes, std::uintptr_t address) {
        if (!bytes || bytes%Cell || bytes>Limit || address<Cell || address%Cell || bytes>UINTPTR_MAX-address) {
            error_=ERROR_INVALID_PARAMETER; return false;
        }
        try {
            Image zero; zero.address=address; zero.bytes.resize(bytes); zero.access.assign(bytes/4096,Access::ReadWrite);
            return Apply(zero);
        } catch (const std::bad_alloc&) { error_=ERROR_NOT_ENOUGH_MEMORY; return false; }
    }
    bool Protect(std::size_t offset, std::size_t bytes, Access access) {
        if (!base_ || !bytes || offset%4096 || bytes%4096 || offset>size_ || bytes>size_-offset ||
            (access!=Access::None && access!=Access::Read && access!=Access::ReadWrite && access!=Access::ExecuteRead)) {
            error_=ERROR_INVALID_PARAMETER; return false;
        }
        std::size_t done=0;
        while (done<bytes) {
            const auto address=base_+offset+done, cell=address&~std::uintptr_t(Cell-1);
            const auto count=(std::min)(bytes-done,Cell-static_cast<std::size_t>(address-cell));
            auto found=cells_.find(cell);
            if (found==cells_.end() || !found->second->Protect(address-cell,count,access)) {
                const auto error=found==cells_.end() ? ERROR_INVALID_ADDRESS : found->second->LastError();
                if (!Permissions(base_,access_)) Reset(); error_=error; return false;
            }
            done+=count;
        }
        std::fill(access_.begin()+offset/4096,access_.begin()+(offset+bytes)/4096,access);
        error_=ERROR_SUCCESS; return true;
    }
    bool Read(std::size_t offset, void* output, std::size_t bytes) const {
        if ((bytes && !output) || !Check(offset,bytes,false)) return false;
        if (bytes) std::memcpy(output,reinterpret_cast<const void*>(base_+offset),bytes);
        return true;
    }
    bool Write(std::size_t offset, const void* input, std::size_t bytes) {
        if ((bytes && !input) || !Check(offset,bytes,true)) return false;
        if (bytes) std::memcpy(reinterpret_cast<void*>(base_+offset),input,bytes);
        return true;
    }
};
} }
