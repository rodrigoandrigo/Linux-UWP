/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include "user_mmu.h"
#include "session_lifecycle.h"
#include "audio_session.h"
#include "external_storage.h"
#include "native_proc.h"
#include "gpu_compositor.h"
#include <deque>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace moco { namespace uwp {
class D12Bridge;
namespace kernel {class DrmDevice;}
// Host transport, not an evdev/fbdev ABI or a guest kernel driver.
struct HostInput {
    enum class Kind { PointerMove, PointerButton, Key, Wheel, FocusLost } kind;
    std::uint32_t code;
    std::int32_t x, y;
    bool pressed;
};
class UserDevices final {
public:
    static constexpr unsigned Width = capabilities::Width, Height = capabilities::Height;
    UserDevices();
    std::map<std::uint32_t,std::shared_ptr<D12Bridge>> d12;
    SessionLifecycle lifecycle;
    std::shared_ptr<NativeProcView> proc=std::make_shared<NativeProcView>();
    void SetExternalStorage(std::shared_ptr<ExternalStorage> storage) {std::lock_guard<std::mutex> lock(lifecycleMutex_);if(storage)storage->Suspend(sessionSuspended_);externalStorage=std::move(storage);}
    std::shared_ptr<ExternalStorage> GetExternalStorage() {std::lock_guard<std::mutex> lock(lifecycleMutex_);return externalStorage;}
    std::shared_ptr<AudioSession> audio=std::make_shared<AudioSession>();
    std::shared_ptr<kernel::DrmDevice> drm; // native scheduler owns the KMS session
    void ResetInput();
    std::uint64_t SuspendSession() {std::lock_guard<std::mutex> lock(lifecycleMutex_);sessionSuspended_=true;const auto token=lifecycle.Request();if(externalStorage)externalStorage->Suspend(true);audio->Suspend(true);ResetInput();return token;}
    void ResumeSession() {std::lock_guard<std::mutex> lock(lifecycleMutex_);sessionSuspended_=false;ResetInput();if(externalStorage)externalStorage->Suspend(false);audio->Suspend(false);lifecycle.Resume();}
    void CancelSuspendSession(std::uint64_t generation) {
        std::lock_guard<std::mutex> lock(lifecycleMutex_);
        if(lifecycle.State().generation!=generation)return;
        sessionSuspended_=false;if(externalStorage)externalStorage->Suspend(false);audio->Suspend(false);lifecycle.Resume(generation);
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
        const void* source, std::size_t sourceBytes, std::size_t pitch,std::uint64_t owner=0);
    bool Snapshot(std::uint64_t& generation, std::vector<std::uint32_t>& pixels) const;
    bool SubmitScene(const GpuScene&);
    bool ImportTexture(void* handle,void* fence,std::uint64_t ready,std::uint64_t released,std::uint64_t owner);
    bool ReleaseScene(std::uint64_t owner);
    GpuCompositor& Graphics() const {return *graphics_;}
    bool HasGpuScene() const;
private:
    static constexpr std::size_t ConsoleLimit = 65536, InputLimit = 1024;
    mutable std::mutex mutex_;
    std::mutex lifecycleMutex_;
    std::shared_ptr<ExternalStorage> externalStorage; // configured before the kernel worker starts
    bool sessionSuspended_=false;
    std::deque<unsigned char> inputBytes_;
    bool inputClosed_ = false;
    std::string output_;
    std::deque<HostInput> events_;
    bool inputDropped_ = false;
    mutable std::vector<std::uint32_t> pixels_;
    std::unique_ptr<GpuCompositor> graphics_;
    bool gpuActive_=false;
    std::uint64_t gpuOwner_=0;
    mutable std::uint64_t gpuReadbackGeneration_=0;
    std::uint64_t generation_ = 1;
};
} }
