/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include "../user/audio_session.h"
#include <cstdint>
#include <functional>
namespace moco { namespace uwp { namespace kernel {
// OSS playback ABI, all values crossing this boundary are Linux values.
class HostPcm final : public AudioEndpoint {
public:
    struct Snapshot {std::uint64_t submitted=0,played=0,queued=0,available=0;bool failed=false,suspended=false;};
    std::int64_t Configure(unsigned rate,unsigned channels,unsigned bits,unsigned capacity);
    Snapshot Inspect();
    static std::shared_ptr<HostPcm> Create(const std::shared_ptr<AudioSession>&,std::int64_t&);
    ~HostPcm();
    std::int64_t Write(const unsigned char*,std::size_t);
    std::int64_t Control(std::uint32_t,void*);
    std::uint32_t Poll(std::uint32_t);
    bool Drained();
    void Suspend(bool) override;
    bool nonblocking=false;
private:
    struct Impl;
    HostPcm();
    std::unique_ptr<Impl> impl_;
};
} } }
