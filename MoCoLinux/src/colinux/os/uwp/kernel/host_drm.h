/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include "../user/user_address_space.h"
#include <memory>
namespace moco { namespace uwp { class UserDevices;namespace kernel {
class DrmDevice;
class DrmFile final {
public:
    static std::shared_ptr<DrmFile> Open(UserDevices&);
    ~DrmFile();
    std::int64_t Control(std::uint32_t,std::uint64_t,UserAddressSpace&);
    std::shared_ptr<UserMappedFile> Mapping(std::uint64_t,std::uint64_t);
    std::int64_t Read(std::uint64_t,std::size_t,UserAddressSpace&);
    std::uint32_t Poll(std::uint32_t)const;
    bool nonblocking=false;
private:
    struct Impl;explicit DrmFile(std::unique_ptr<Impl>);std::unique_ptr<Impl> impl_;
};
} } }
