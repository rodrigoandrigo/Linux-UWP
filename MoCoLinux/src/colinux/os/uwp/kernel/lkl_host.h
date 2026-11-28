/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include <cstdint>
#include <string>
struct lkl_host_operations;
namespace moco { namespace uwp {
// Single kernel instance per process. The implementation consumes the pinned
// generated LP64 host ABI; it does not link the upstream desktop NT backend.
lkl_host_operations* LklHostOperations();
std::string TakeLklLog();
} }
