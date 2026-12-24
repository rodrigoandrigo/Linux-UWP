/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include "../MoCoLinux/src/colinux/os/uwp/user/diagnostic_log.h"
#include <atomic>
namespace Linux_Xbox {
struct DiagnosticUiState {std::mutex mutex;std::string pending;std::atomic<unsigned> lifecycle{0};};
inline DiagnosticUiState& DiagnosticUi() {static DiagnosticUiState state;return state;}
inline void InitializeDiagnosticLog(const std::wstring& local) {
    moco::uwp::diagnostics::SetCallback([](const std::string& record) {
        auto& ui=DiagnosticUi();std::lock_guard<std::mutex> lock(ui.mutex);ui.pending+=record;
        if(ui.pending.size()>16384) ui.pending.erase(0,ui.pending.size()-16384);
    });
    moco::uwp::diagnostics::Open((local+L"\\linux-runtime.jsonl").c_str());
    moco::uwp::diagnostics::Emit("app","diagnostics initialized in ApplicationData.LocalFolder");
}
inline std::string TakeDiagnosticUi() {auto& ui=DiagnosticUi();std::lock_guard<std::mutex> lock(ui.mutex);std::string out;out.swap(ui.pending);return out;}
}
