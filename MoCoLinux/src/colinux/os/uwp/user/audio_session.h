/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include <memory>
#include <mutex>
#include <vector>
#include "backend_capabilities.h"
namespace moco { namespace uwp {
class AudioEndpoint {
public:
    virtual ~AudioEndpoint() = default;
    virtual void Suspend(bool) = 0;
};
// The existing device/lifecycle owner retains only weak endpoint references.
// Closing the last open description still releases its voice immediately.
class AudioSession final {
public:
    unsigned Available() {std::lock_guard<std::mutex> lock(mutex_);unsigned active=0;for(const auto& weak:endpoints_)if(!weak.expired())++active;return active<capabilities::AudioStreams?capabilities::AudioStreams-active:0;}
    bool Attach(const std::shared_ptr<AudioEndpoint>& endpoint) {
        std::lock_guard<std::mutex> lock(mutex_);
        for(auto it=endpoints_.begin();it!=endpoints_.end();) {
            if(it->expired())it=endpoints_.erase(it);else ++it;
        }
        if(endpoints_.size()>=capabilities::AudioStreams)return false;
        endpoint->Suspend(paused_);endpoints_.push_back(endpoint);return true;
    }
    void Suspend(bool paused) {
        std::lock_guard<std::mutex> lock(mutex_);paused_=paused;
        for(auto& weak:endpoints_)if(auto endpoint=weak.lock())endpoint->Suspend(paused);
    }
private:
    std::mutex mutex_;
    std::vector<std::weak_ptr<AudioEndpoint>> endpoints_;
    bool paused_=false;
};
} }
