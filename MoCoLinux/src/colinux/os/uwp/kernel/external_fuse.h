/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include "../user/external_storage.h"
namespace moco { namespace uwp { namespace kernel {
// Bridges a brokered file namespace to the existing Linux VFS. No block access.
class ExternalFuse final {
public:
    explicit ExternalFuse(std::shared_ptr<ExternalStorage>,std::string target="/mnt/usb");
    ~ExternalFuse();
    std::int64_t Start();
    std::int64_t Stop();
private:
    struct Impl;std::unique_ptr<Impl> impl_;
};
} } }
