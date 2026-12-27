/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>
#include <memory>

namespace moco { namespace uwp {
// Pagefile-backed shared storage. Reserve capacity, commit only used pages.
class NativeSection final {
public:
    static constexpr std::size_t Limit=64*1024*1024;
    NativeSection() = default;
    NativeSection(const NativeSection&) = delete;
    NativeSection& operator=(const NativeSection&) = delete;
    ~NativeSection();
    bool Create();
    bool Commit(std::size_t bytes);
    void* Data() const { return view_; }
    void* Handle() const { return handle_; }
    std::size_t Committed() const { return committed_; }
private:
    void* handle_=nullptr;
    void* view_=nullptr;
    std::size_t committed_=0;
};
// Native CPU-addressable backing. One host process address space, not a Linux
// mm_struct or process-isolation mechanism. Caller must quiesce native users
// before changing protections/freeing memory; this class is not synchronized.
class NativeRegion final {
public:
    enum class Access : unsigned char { None, Read, ReadWrite, ExecuteRead };
    struct Image {
        std::uintptr_t address = 0;
        std::vector<unsigned char> bytes;
        std::vector<Access> access;
    };
    NativeRegion() = default;
    ~NativeRegion();
    NativeRegion(const NativeRegion&) = delete;
    NativeRegion& operator=(const NativeRegion&) = delete;
    bool Allocate(std::size_t bytes, std::uintptr_t exactAddress = 0);
    bool MapShared(const std::shared_ptr<NativeSection>&,std::size_t offset,std::size_t bytes,std::uintptr_t exactAddress=0);
    bool IsSharedView() const { return view_!=nullptr; }
    bool Protect(std::size_t offset, std::size_t bytes, Access access);
    bool Read(std::size_t offset, void* output, std::size_t bytes) const;
    bool Write(std::size_t offset, const void* input, std::size_t bytes);
    bool RegisterModule(const std::vector<std::pair<std::uint64_t,std::uint64_t>>&,std::size_t,void*,void*);
    bool Executable(std::size_t offset) const { return offset<size_ && access_[offset/4096]==Access::ExecuteRead; }
    // Quiescent host operations for native process banks. Capture preserves even
    // PROT_NONE contents; Restore requires an empty destination and exact address.
    bool Capture(Image& output);
    bool Restore(const Image& image);
    // Switch a quiescent region without releasing its address reservation.
    bool Apply(const Image& image);
    void Reset();
    // Raw pointer is for a native execution backend, not unvalidated guest copy.
    void* Base() const { return base_; }
    std::size_t Size() const { return size_; }
    const std::vector<Access>& ProcAccess()const {return access_;}
    std::uint32_t LastError() const { return error_; }
private:
    friend class NativeMappings;
    static bool Valid(const Image& image);
    bool Install(const Image& image);
    bool Check(std::size_t offset, std::size_t bytes, bool write) const;
    void* base_ = nullptr;
    std::size_t size_ = 0;
    std::vector<Access> access_;
    std::uint32_t error_ = 0;
    void* view_=nullptr;
    std::shared_ptr<NativeSection> section_;
    std::size_t sectionOffset_=0;
    void* registration_=nullptr;
};
} }
