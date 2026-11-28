/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

namespace moco { namespace uwp {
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
    bool Protect(std::size_t offset, std::size_t bytes, Access access);
    bool Read(std::size_t offset, void* output, std::size_t bytes) const;
    bool Write(std::size_t offset, const void* input, std::size_t bytes);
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
};
} }
