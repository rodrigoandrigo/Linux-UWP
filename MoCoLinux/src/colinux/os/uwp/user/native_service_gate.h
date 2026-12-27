/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include <mutex>
namespace moco { namespace uwp {
inline std::recursive_mutex& NativeServicesMutex(){static std::recursive_mutex mutex;return mutex;}
using NativeServicesLock=std::lock_guard<std::recursive_mutex>;
} }
