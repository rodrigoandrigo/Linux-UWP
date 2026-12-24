/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include "user_mmu.h"
#include "session_lifecycle.h"
#include "audio_session.h"
#include <deque>
#include <mutex>
#include <string>
#include <vector>

namespace moco { namespace uwp {
// Host transport, not an evdev/fbdev ABI or a guest kernel driver.
struct HostInput {
    enum class Kind { PointerMove, PointerButton, Key, Wheel, FocusLost } kind;
    std::uint32_t code;
    std::int32_t x, y;
    bool pressed;
};
class UserDevices final {
public:
    static constexpr unsigned Width = 1280, Height = 720;
    UserDevices();
    SessionLifecycle lifecycle;
    std::shared_ptr<AudioSession> audio=std::make_shared<AudioSession>();
    void ResetInput();
    std::uint64_t SuspendSession() {std::lock_guard<std::mutex> lock(lifecycleMutex_);const auto token=lifecycle.Request();audio->Suspend(true);ResetInput();return token;}
    void ResumeSession() {std::lock_guard<std::mutex> lock(lifecycleMutex_);ResetInput();audio->Suspend(false);lifecycle.Resume();}
    void CancelSuspendSession(std::uint64_t generation) {
        std::lock_guard<std::mutex> lock(lifecycleMutex_);
        if(lifecycle.State().generation!=generation)return;
        audio->Suspend(false);lifecycle.Resume(generation);
    }
    std::int64_t ConsoleRead(UserAddressSpace& memory, std::uint64_t address, std::size_t count);
    std::int64_t ConsoleWrite(UserAddressSpace& memory, std::uint64_t address, std::size_t count);
    bool FeedConsole(const std::string& bytes);
    void CloseConsoleInput();
    // Linux poll readiness snapshot for the console bridge; no data is consumed.
    std::uint16_t ConsolePoll(bool writing) const;
    std::string TakeConsoleOutput();
    bool PushInput(const HostInput& input);
    bool PopInput(HostInput& input);
    // BGRA8 host pixels. The entire source range must be supplied by the caller.
    bool WritePixels(unsigned x, unsigned y, unsigned width, unsigned height,
        const void* source, std::size_t sourceBytes, std::size_t pitch);
    bool Snapshot(std::uint64_t& generation, std::vector<std::uint32_t>& pixels) const;
private:
    static constexpr std::size_t ConsoleLimit = 65536, InputLimit = 1024;
    mutable std::mutex mutex_;
    std::mutex lifecycleMutex_;
    std::deque<unsigned char> inputBytes_;
    bool inputClosed_ = false;
    std::string output_;
    std::deque<HostInput> events_;
    bool inputDropped_ = false;
    std::vector<std::uint32_t> pixels_;
    std::uint64_t generation_ = 1;
};
} }
