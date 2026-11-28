/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "native_smoke.h"
#include "native_mappings.h"
#include "native_image_region.h"
#include "../tests/fixtures/native_smoke_image.h"
namespace moco { namespace uwp {
bool RunNativeImageBankProbe()
{
    NativeImageRegion image;
    const std::uintptr_t base=0x38000000;
    const unsigned char code[]={0xb8,42,0,0,0,0xc3};
    std::uint64_t value=111, actual=0;
    if (!image.Allocate(131072,base) || !image.Write(0,code,sizeof(code)) ||
        !image.Write(65536,&value,sizeof(value)) || !image.Protect(0,4096,NativeRegion::Access::ExecuteRead)) return false;
    NativeRegion::Image parent;
    if (!image.Capture(parent)) return false;
    auto child=parent; child.address+=65536; child.bytes.resize(65536); child.access.resize(16); child.bytes[1]=43;
    using Routine=int(*)();
    if (!image.Apply(child) || reinterpret_cast<Routine>(image.Base())()!=43 ||
        !image.Apply(parent) || reinterpret_cast<Routine>(image.Base())()!=42 ||
        !image.Read(65536,&actual,sizeof(actual)) || actual!=111) return false;
    return true;
}
bool RunNativeMemoryBankProbe()
{
    // No guest runs while these address-preserving banks are switched.
    NativeRegion code;
    const unsigned char routine[] = {0xb8, 42, 0, 0, 0, 0xc3};
    if (!code.Allocate(4096) || !code.Write(0, routine, sizeof(routine)) ||
        !code.Protect(0, 4096, NativeRegion::Access::ExecuteRead)) return false;
    NativeRegion::Image parentCode;
    if (!code.Capture(parentCode)) return false;
    auto childCode = parentCode; childCode.bytes[1] = 43;
    using Routine = int(*)();
    if (!code.Apply(childCode) || reinterpret_cast<Routine>(code.Base())() != 43 ||
        !code.Apply(parentCode) || reinterpret_cast<Routine>(code.Base())() != 42) return false;
    NativeMappings memory;
    const auto allocation = memory.MapAnonymous(0, 12288, 3);
    if (allocation <= 0) return false;
    const auto address = static_cast<std::uint64_t>(allocation);
    std::uint64_t value = 123, hidden = 456, readback = 0;
    if (!memory.CopyOut(address, &value, sizeof(value)) ||
        !memory.CopyOut(address + 8192, &hidden, sizeof(hidden)) ||
        memory.Unmap(address + 4096, 4096) || memory.Protect(address + 8192, 4096, 0)) return false;
    NativeMappings::Image parent;
    if (memory.Capture(parent)) return false;
    value = 789;
    if (!memory.CopyOut(address, &value, sizeof(value))) return false;
    NativeMappings::Image child;
    if (memory.Capture(child) || memory.Apply(parent) ||
        !memory.CopyIn(&readback, address, sizeof(readback)) || readback != 123 ||
        memory.Apply(child) || !memory.CopyIn(&readback, address, sizeof(readback)) || readback != 789 ||
        memory.Protect(address + 4096, 4096, 3) != -12 ||
        memory.CopyIn(&readback, address + 8192, sizeof(readback)) ||
        memory.Protect(address + 8192, 4096, 1) ||
        !memory.CopyIn(&readback, address + 8192, sizeof(readback)) || readback != hidden) return false;
    if (memory.SwitchBank(parent) || memory.Unmap(address,12288)) return false;
    const auto different = memory.MapAnonymous(0,4096,3);
    if (different <= 0 || static_cast<std::uint64_t>(different) == address) return false;
    const auto other = static_cast<std::uint64_t>(different);
    value=912;
    if (!memory.CopyOut(other,&value,sizeof(value))) return false;
    NativeMappings::Image changed;
    if (memory.Capture(changed) || changed.mappings.size()!=1 || memory.SwitchBank(parent) ||
        !memory.CopyIn(&readback,address,sizeof(readback)) || readback!=123 || memory.CopyIn(&readback,other,sizeof(readback)) ||
        memory.Apply(changed) || !memory.CopyIn(&readback,other,sizeof(readback)) || readback!=912 ||
        memory.CopyIn(&readback,address,sizeof(readback))) return false;
    return true;
}
NativeElfResult RunNativeSmoke(UserDevices& devices)
{
    return RunTrustedStaticElf(fixture::Image, sizeof(fixture::Image), fixture::Sites,
        sizeof(fixture::Sites) / sizeof(fixture::Sites[0]), devices);
}
} }
