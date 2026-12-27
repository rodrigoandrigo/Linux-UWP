/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include "user_devices.h"
namespace moco { namespace uwp {
class UserSyscallBackend;
struct NativeElfResult {
    std::int64_t status = -38;
    std::uint32_t hostError = 0, faultCode = 0, exitCode = 0;
    std::uint64_t syscallCount = 0;
    std::uint64_t resumeCount = 0;
    std::uint64_t yieldCount = 0;
    std::uint64_t preemptionCount = 0;
    std::uint64_t tlsRecoveries = 0;
    std::uint64_t softwareTlsInstructions = 0;
    std::uint64_t execCount = 0;
    std::uint64_t vmSnapshotBytes=0, vmPeakSnapshotBytes=0;
    std::uint64_t faultInstruction = 0, faultAddress = 0;
    std::uint64_t faultExpectedFs = 0, faultObservedFs = 0;
    bool execRequested = false;
    std::uint32_t terminationSignal = 0;
};
struct NativeElfArguments {
    std::vector<std::string> argv{"native-smoke"}, environment;
    std::uint64_t auxEntry=0,auxPhdr=0;
    std::uint64_t auxBase=0;
    std::uint16_t auxPhnum=0;
    std::string execPath;
};
// EXPERIMENTAL, trusted profiled programs only. Native processes use up to two
// Windows workers and timed execute revocation with separate Linux stacks. Not a sandbox or Linux kernel. syscallSites must be
// exact instruction addresses from the matching linked image, never a scan.
NativeElfResult RunTrustedStaticElf(const void* bytes, std::size_t size,
    const std::uint64_t* syscallSites, std::size_t siteCount, UserDevices& devices, UserSyscallBackend* backend = nullptr,
    const NativeElfArguments* arguments = nullptr);
} }
