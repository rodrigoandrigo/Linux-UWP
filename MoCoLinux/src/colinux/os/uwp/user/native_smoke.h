/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include "native_elf.h"
namespace moco { namespace uwp {
NativeElfResult RunNativeSmoke(UserDevices& devices);
bool RunNativeMemoryBankProbe();
bool RunNativeImageBankProbe();
} }
