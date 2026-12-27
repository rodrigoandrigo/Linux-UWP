/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include "elf_dynamic.h"
namespace moco { namespace uwp {
// Kernel file lifetime is independent of frontend descriptor numbers/offsets.
class UserMappedFile {
public:
    virtual ~UserMappedFile() = default;
    std::uint64_t device=0,inode=0;
    bool writable=false;
    virtual std::string ProcPath() {return {};}
    virtual std::int64_t Size(std::uint64_t&)=0;
    virtual std::int64_t Read(std::uint64_t,void*,std::size_t)=0;
    virtual std::int64_t Write(std::uint64_t,const void*,std::size_t)=0;
    virtual std::int64_t Flush()=0;
};
class UserAddressSpace {
public:
    virtual ~UserAddressSpace() = default;
    virtual bool CopyIn(void*, std::uint64_t, std::size_t) const = 0;
    virtual bool CopyOut(std::uint64_t, const void*, std::size_t) = 0;
    virtual std::int64_t MapAnonymous(std::uint64_t, std::uint64_t, unsigned, bool = false) = 0;
    virtual std::int64_t MapSharedAnonymous(std::uint64_t, std::uint64_t, unsigned, bool = false) { return -95; }
    virtual std::int64_t MapFile(std::uint64_t,std::uint64_t,unsigned,bool,std::uint64_t,const std::shared_ptr<UserMappedFile>&,bool,bool=false) { return -95; }
    virtual std::int64_t SyncMapped(std::uint64_t,std::uint64_t,unsigned) { return -95; }
    virtual std::int64_t FlushFileMappings() { return 0; }
    virtual std::int64_t RefreshFileMappings() { return 0; }
    virtual bool HasFileMappings() const { return false; }
    virtual bool FileBusAddress(std::uint64_t) const { return false; }
    virtual std::int64_t MapExecutableModule(const ModuleLayout&,ModuleMapInfo&) { return -95; }
    virtual std::int64_t Protect(std::uint64_t, std::uint64_t, unsigned) = 0;
    virtual std::int64_t Unmap(std::uint64_t, std::uint64_t) = 0;
};
} }
