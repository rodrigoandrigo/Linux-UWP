/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include <array>
#include <cstdint>
#include <memory>
#include <vector>
namespace moco { namespace uwp { namespace kernel {
struct HostAddress {
    std::array<unsigned char,28> bytes{};
    std::uint32_t size=0;
};
// Linux socket ABI at the boundary; Windows handles and constants stay private.
class HostSocket {
public:
    static std::shared_ptr<HostSocket> Create(int domain,int type,int protocol,std::int64_t& error);
    ~HostSocket();
    HostSocket(const HostSocket&)=delete;
    HostSocket& operator=(const HostSocket&)=delete;
    std::shared_ptr<HostSocket> Accept(HostAddress&,std::int64_t& error);
    std::int64_t Bind(const HostAddress&);
    std::int64_t Connect(const HostAddress&,bool retry);
    std::int64_t Listen(int backlog);
    std::int64_t Shutdown(int how);
    std::int64_t Name(bool peer,HostAddress&);
    std::int64_t Send(const unsigned char*,std::size_t,int flags,const HostAddress*);
    std::int64_t Receive(unsigned char*,std::size_t,int flags,HostAddress&,std::uint32_t& messageFlags);
    std::int64_t PeekAll(unsigned char*,std::size_t,int flags,HostAddress&,std::uint32_t& messageFlags);
    std::uint32_t Poll(std::uint32_t events);
    std::int64_t GetOption(int level,int name,std::vector<unsigned char>&);
    std::int64_t SetOption(int level,int name,const std::vector<unsigned char>&);
    std::int64_t Available(std::uint32_t& bytes);
    int domain=0,type=0,protocol=0;
    bool nonblocking=false;
    std::uint64_t receiveTimeout=0,sendTimeout=0; // 100 ns, zero means infinite.
private:
    struct Impl;
    explicit HostSocket(std::unique_ptr<Impl>);
    std::unique_ptr<Impl> impl_;
};
} } }
