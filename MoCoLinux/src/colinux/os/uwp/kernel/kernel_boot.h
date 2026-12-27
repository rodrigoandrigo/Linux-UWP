/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include <cstdint>
#include <string>
#include "elf_exec.h"
#include "lkl_disk.h"
#include "rootfs.h"
namespace moco { namespace uwp { class UserDevices; namespace kernel {
struct ExecImage;
struct KernelBootResult {
    std::int64_t status = -38;
    int boot = -1;
    bool running = false;
    std::int64_t uname = -1, written = -1, read = -1, halt = -1;
    std::int64_t elfStatus = -38;
    std::uint32_t elfExit = 0;
    std::uint64_t elfSyscalls = 0, kernelCalls = 0;
    std::int64_t terminalStatus = -38;
    std::uint32_t terminalExit = 0;
    std::uint32_t terminalFaultCode = 0;
    std::uint32_t terminalSignal = 0;
    std::uint64_t terminalFaultInstruction = 0, terminalFaultAddress = 0;
    std::uint64_t terminalFaultExpectedFs = 0, terminalFaultObservedFs = 0;
    std::uint64_t terminalSyscalls = 0;
    std::uint64_t terminalResumes = 0;
    std::uint64_t terminalYields = 0;
    std::uint64_t terminalTlsRecoveries = 0;
    std::uint64_t softwareTlsInstructions = 0;
    std::uint64_t vmSnapshotBytes=0, vmPeakSnapshotBytes=0;
    std::int64_t forkState = -38;
    std::uint64_t execTransitions = 0;
    std::int64_t install = 0;
    std::int64_t mount = 0, unmount = 0, diskFlush = 0, diskSync = 0;
    std::int64_t dataMount=0,dataUnmount=0,usbMount=0,usbUnmount=0,procMount=0,procUnmount=0,sysMount=0,sysUnmount=0;
    std::string dataFilesystem;
    bool dataReadOnly=false;
    std::int64_t rootfsStatus=0,rootfsUnmount=0;
    std::string release, log, elfOutput;
};
// One boot-and-halt diagnostic per process. The LKL image is not reloadable.
// Run on a worker thread. Boots, validates and halts the kernel.
KernelBootResult RunKernelBootProbe();
// Boots once, runs the built-in native Linux terminal/graphical environment
// until its exit command, then halts. Shares the once-per-process kernel image.
KernelBootResult RunLinuxSession(UserDevices& devices, const wchar_t* diskPath = nullptr,
    const ExecImage* install = nullptr, const char* programName = nullptr, const ExecImage* bundledUserspace = nullptr,
    const ExecImage* bundledInterpreter = nullptr, const GraphicsBundle* graphics = nullptr,const DataVolume* dataVolume=nullptr,const RootfsOptions* rootfs=nullptr);
} } }
