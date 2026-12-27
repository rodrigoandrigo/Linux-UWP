/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "kernel_boot.h"
#include "mount_options.h"
#include "external_fuse.h"
#include "lkl_host_api.h"
#include "lkl_host_ops.h"
#include "kernel_syscalls.h"
#include "stat_abi.h"
#include "../user/native_elf.h"
#include "../user/diagnostic_log.h"
#include "../tests/fixtures/kernel_smoke_image.h"
#include "../user/programs/terminal_image.h"
#include "../user/programs/argv_test_image.h"
#include <atomic>
#include <cstdio>
#include <cstring>
#include <algorithm>

extern "C" int64_t lkl_syscall(int64_t number, int64_t* arguments);
extern "C" int64_t lkl_sys_halt();
extern "C" int moco_kernel_moco_disk_major;
extern "C" std::uint64_t moco_kernel_moco_cpu_no_handoff_releases;
namespace moco { namespace uwp { namespace kernel {
namespace {
int64_t Call(int64_t number, int64_t a = 0, int64_t b = 0, int64_t c = 0,
    int64_t d = 0, int64_t e = 0, int64_t f = 0)
{
    int64_t args[] = {a, b, c, d, e, f};
    if(number==40 && e){MountOptionsPage data{};if(!CopyMountOptions(data,reinterpret_cast<const char*>(e)))return -7;args[4]=reinterpret_cast<int64_t>(data.data());return lkl_syscall(number,args);}
    return lkl_syscall(number, args);
}
template<class T> int64_t Pointer(T* pointer) { return reinterpret_cast<int64_t>(pointer); }
std::int64_t PrepareNetworkFiles() {
    const char directory[]="/etc";auto error=Call(34,-100,Pointer(directory),0755);if(error && error!=-17)return error;
    const char* paths[]={"/etc/resolv.conf","/etc/hosts","/etc/services"};
    const char* data[]={"# UWP system resolver bridge; host DNS configuration is used.\nnameserver 127.0.0.53\noptions timeout:5 attempts:2\n",
        "127.0.0.1 localhost\n::1 localhost ip6-localhost\n","http 80/tcp\nhttps 443/tcp\ndomain 53/udp\ndomain 53/tcp\n"};
    for(unsigned i=0;i<3;++i) {
        const auto fd=Call(56,-100,Pointer(paths[i]),0xc1,0644);if(fd==-17)continue;if(fd<0)return fd;
        const auto size=std::strlen(data[i]);const auto written=Call(64,fd,Pointer(data[i]),size);const auto close=Call(57,fd);
        if(written!=static_cast<std::int64_t>(size))return written<0?written:-5;if(close)return close;
    }
    return 0;
}
bool ProbeForkState()
{
    UserDevices devices;
    UserMmu memory(2);
    if (memory.MapAnonymous(0x20000, 4096, 3, true) != 0x20000) return false;
    const char path[] = "/fork-state-probe", text[] = "abcdef";
    if (!memory.CopyOut(0x20000, path, sizeof(path)) || !memory.CopyOut(0x20100, text, sizeof(text))) return false;
    auto invoke = [&](KernelSyscalls& backend, std::uint64_t nr, std::uint64_t a = 0,
        std::uint64_t b = 0, std::uint64_t c = 0) {
        X64SyscallFrame frame; frame.rax = nr; frame.rdi = a; frame.rsi = b; frame.rdx = c;
        std::int64_t result = -38;
        backend.Invoke(frame, memory, result); return result;
    };
    KernelSyscalls parent(&devices);
    const auto file = invoke(parent, 2, 0x20000, 0x80242, 0600);
    if (file < 0 || invoke(parent, 1, file, 0x20100, 6) != 6 || invoke(parent, 8, file, 0, 0)) return false;
    const auto alias = invoke(parent, 32, file);
    if (alias < 0 || invoke(parent, 293, 0x20200, 0x800)) return false;
    const char inputPath[] = "/dev/input/event0";
    if (!memory.CopyOut(0x20080, inputPath, sizeof(inputPath))) return false;
    const auto input = invoke(parent, 2, 0x20080, 0);
    devices.PushInput({HostInput::Kind::Key, 13, 0, 0, true});
    // Reading EV_KEY leaves its EV_SYN record in the shared open description.
    if (input < 0 || invoke(parent, 0, input, 0x20400, 24) != 24) return false;
    std::array<std::int32_t,2> pipe;
    if (!memory.CopyIn(pipe.data(), 0x20200, sizeof(pipe))) return false;
    auto& state = *parent.ProcessState();
    state.mask = NativeProcessState::Bit(10); state.pending = state.mask; state.clearTid = 0x20300;
    state.actions[9].handler = 1;
    if (invoke(parent, 72, 0, 4, 0x800)) return false;
    const char directoryA[] = "/fork-parent", directoryB[] = "/fork-child", renamed[] = "/fork-renamed";
    if (!memory.CopyOut(0x20500,directoryA,sizeof(directoryA)) || !memory.CopyOut(0x20600,directoryB,sizeof(directoryB)) ||
        !memory.CopyOut(0x20680,renamed,sizeof(renamed)) || invoke(parent,83,0x20500,0700) ||
        invoke(parent,83,0x20600,0700) || invoke(parent,80,0x20500)) return false;
    std::int64_t error;
    auto child = parent.CloneForFork(1001, error);
    if (!child || error || child->ProcessState()->pid != 1001 || child->ProcessState()->parentPid != 1000 ||
        child->ProcessState()->mask != state.mask || child->ProcessState()->pending || child->ProcessState()->clearTid ||
        child->ProcessState()->actions[9].handler != 1 || !state.pending || state.clearTid != 0x20300) return false;
    std::array<unsigned char,24> event{};
    if (invoke(*child, 0, input, 0x20400, 24) != 24 || !memory.CopyIn(event.data(),0x20400,event.size()) ||
        event[16] || event[17] || invoke(parent,0,input,0x20400,24) != -11) return false;
    auto cwdIs = [&](KernelSyscalls& backend, const char* expected) {
        const auto size = std::strlen(expected)+1;
        std::array<char,128> actual{};
        return invoke(backend,79,0x20700,actual.size()) == static_cast<std::int64_t>(size) &&
            memory.CopyIn(actual.data(),0x20700,size) && !std::strcmp(actual.data(),expected);
    };
    if (!cwdIs(*child,directoryA) || invoke(parent,80,0x20600) || !cwdIs(parent,directoryB) || !cwdIs(*child,directoryA)) return false;
    const auto directoryFd = invoke(*child,2,0x20500,0x290000);
    if (directoryFd < 0 || invoke(*child,80,0x20600) || invoke(*child,81,directoryFd) || invoke(*child,3,directoryFd) ||
        !cwdIs(*child,directoryA) || invoke(parent,82,0x20500,0x20680) || !cwdIs(*child,renamed) || !cwdIs(parent,directoryB)) return false;
    if (invoke(parent,80,0x20500) != -2 || invoke(parent,81,999) != -9 || invoke(parent,81,file) != -20 || !cwdIs(parent,directoryB)) return false;
    const char relative[] = "local";
    if (!memory.CopyOut(0x20800,relative,sizeof(relative))) return false;
    auto localFile = [&](KernelSyscalls& backend, unsigned byte) {
        const auto local = invoke(backend,2,0x20800,0x242,0600);
        char actual = 0;
        const bool valid = local >= 0 && invoke(backend,1,local,0x20100+byte,1) == 1 &&
            !invoke(backend,8,local,0,0) && invoke(backend,0,local,0x20880,1) == 1 &&
            memory.CopyIn(&actual,0x20880,1) && actual == text[byte];
        if (local >= 0) invoke(backend,3,local);
        return valid;
    };
    if (!localFile(*child,0) || !localFile(parent,1)) return false;
    const auto childFile = invoke(*child,2,0x20800,0);
    char childByte = 0;
    if (childFile < 0 || invoke(*child,0,childFile,0x20880,1) != 1 ||
        !memory.CopyIn(&childByte,0x20880,1) || childByte != 'a' || invoke(*child,3,childFile)) return false;
    if (invoke(*child, 72, file, 1) != 1 || invoke(*child, 72, alias, 1) != 0 ||
        invoke(*child, 72, file, 2, 0) || invoke(parent, 72, file, 1) != 1 ||
        invoke(*child, 72, 0, 3) != 0x800 || invoke(*child, 72, 0, 4, 0) || invoke(parent, 72, 0, 3)) return false;
    char pair[2];
    if (invoke(parent, 0, file, 0x20300, 2) != 2 || !memory.CopyIn(pair, 0x20300, 2) || std::memcmp(pair,"ab",2) ||
        invoke(*child, 0, file, 0x20300, 2) != 2 || !memory.CopyIn(pair, 0x20300, 2) || std::memcmp(pair,"cd",2) ||
        invoke(parent, 0, alias, 0x20300, 2) != 2 || !memory.CopyIn(pair, 0x20300, 2) || std::memcmp(pair,"ef",2)) return false;
    if (invoke(parent, 3, file) || invoke(*child, 8, file, 0, 0) ||
        invoke(*child, 0, file, 0x20300, 2) != 2 || invoke(parent, 72, file, 1) != -9) return false;
    // Pipe endpoint lifetime depends on real duplicated kernel references.
    if (invoke(parent, 3, pipe[1]) || invoke(*child, 1, pipe[1], 0x20100, 1) != 1 ||
        invoke(parent, 0, pipe[0], 0x20300, 1) != 1) return false;
    if (parent.CloneForFork(1000, error) || error != -22) return false;
    child.reset();
    if (invoke(parent, 0, pipe[0], 0x20300, 1) != 0 || invoke(parent, 72, alias, 1) != 0 ||
        invoke(parent, 0, alias, 0x20300, 2) != 2 || !memory.CopyIn(pair, 0x20300, 2) || std::memcmp(pair,"cd",2)) return false;
    return true;
}
}
static KernelBootResult RunKernel(UserDevices* terminal, const wchar_t* diskPath,
    const ExecImage* install = nullptr, const char* programName = nullptr, const ExecImage* bundledUserspace = nullptr,
    const ExecImage* bundledInterpreter = nullptr, const GraphicsBundle* graphics = nullptr,const DataVolume* dataVolume=nullptr,const RootfsOptions* rootfs=nullptr)
{
    KernelBootResult result;
    if ((install != nullptr) != (programName != nullptr) || (install && !diskPath)) {
        result.status = result.install = -22; return result;
    }
    static std::atomic<bool> claimed{false};
    if (claimed.exchange(true)) { result.status = -114; result.log = "Restart the app before another kernel boot.\n"; return result; }
    if (diskPath && !OpenKernelDisk(diskPath)) { result.status = -5; result.mount = -5; result.log = "Cannot open the native Linux disk image.\n"; return result; }
    if(dataVolume) {
        if(!diskPath || !OpenKernelDataDisk(*dataVolume)) {
            result.status=result.dataMount=-22;result.log="Cannot open or identify the FAT/NTFS3 data volume.\n";
            diagnostics::Emit("storage","data volume open/detection rejected; Win32="+std::to_string(GetLastError()));CloseKernelDisk();return result;
        }
        result.dataFilesystem=KernelDataFilesystem();result.dataReadOnly=KernelDataReadOnly();
    }
    result.boot = lkl_init(HostOperations());
    if (!result.boot) result.boot = lkl_start_kernel("mem=64M loglevel=6");
    result.log = TakeKernelLog();
    result.running = lkl_is_running() != 0;
    if (result.boot || !result.running) { result.status = -5; return result; }
    RootfsMount distribution;
    const bool distributionRoot=rootfs&&!rootfs->prepare;
    if(distributionRoot)result.rootfsStatus=EnterDistributionRoot(distribution);
    bool handoffValid=true;
#ifdef MOCO_LKL_CONSOLE_PROBE
    wchar_t handoffProbe[2]{};
    if(GetEnvironmentVariableW(L"MOCO_LKL_CPU_PROBE",handoffProbe,2)==1 && handoffProbe[0]==L'1'){
        const auto before=Call(-0x4d4f4353LL);for(unsigned i=0;i<100 && handoffValid;++i)handoffValid=Call(-0x4d4f4353LL,1)>=0;
        const auto after=Call(-0x4d4f4353LL);handoffValid=handoffValid && before>=0 && after>=before+100;
        std::printf("CPU_HANDOFF forced=100; releases=%lld; passed=%u\n",static_cast<long long>(after-before),unsigned(handoffValid));
    }
#endif
    struct Utsname { char sysname[65], nodename[65], release[65], version[65], machine[65], domainname[65]; };
    Utsname uts = {};
    result.uname = Call(160, Pointer(&uts));
    result.release = std::string(uts.sysname) + " " + uts.release + " " + uts.machine;
    const char path[] = "/native-kernel-probe.txt";
    const char message[] = "Linux kernel VFS round-trip OK\n";
    const auto fd = Call(56, -100, Pointer(path), 0x241, 0600);
    result.written = fd < 0 ? fd : Call(64, fd, Pointer(message), sizeof(message) - 1);
    if (fd >= 0) Call(57, fd);
    const auto input = Call(56, -100, Pointer(path), 0, 0);
    char buffer[sizeof(message)] = {};
    result.read = input < 0 ? input : Call(63, input, Pointer(buffer), sizeof(buffer) - 1);
    if (input >= 0) Call(57, input);
    const auto network=PrepareNetworkFiles();
    const char dsp[]="/dev/dsp",dsp0[]="/dev/dsp0",dspTarget[]="dsp";
    auto audio=Call(33,-100,Pointer(dsp),0020222,DeviceNumber(14,3));if(audio==-17)audio=0;
    if(!audio){audio=Call(36,Pointer(dspTarget),-100,Pointer(dsp0));if(audio==-17)audio=0;}
    const char snd[]="/dev/snd";if(!audio){audio=Call(34,-100,Pointer(snd),0755);if(audio==-17)audio=0;}
    const char* alsaNodes[]={"/dev/snd/controlC0","/dev/snd/pcmC0D0p"};
    for(unsigned i=0;i<2 && !audio;++i){audio=Call(33,-100,Pointer(alsaNodes[i]),0020666,DeviceNumber(116,i?16:0));if(audio==-17)audio=0;}
    const char dri[]="/dev/dri",card[]="/dev/dri/card0";
    auto kms=Call(34,-100,Pointer(dri),0755);if(kms==-17)kms=0;
    if(!kms){kms=Call(33,-100,Pointer(card),0020660,DeviceNumber(226,0));if(kms==-17)kms=0;}
    diagnostics::Emit("drm","virtual KMS node prepared; status="+std::to_string(kms));
    for(const auto directory:{"/usr","/usr/share","/usr/share/alsa"})if(!audio){audio=Call(34,-100,Pointer(directory),0755);if(audio==-17)audio=0;}
    if(!audio) {
        const char configPath[]="/usr/share/alsa/alsa.conf";
        const char config[]="pcm.hw { @args [ CARD DEV SUBDEV ] @args.CARD { type integer default 0 } @args.DEV { type integer default 0 } @args.SUBDEV { type integer default -1 } type hw card $CARD device $DEV subdevice $SUBDEV }\n"
            "pcm.default { type hw card 0 device 0 }\nctl.hw { @args [ CARD ] @args.CARD { type integer default 0 } type hw card $CARD }\nctl.default { type hw card 0 }\n";
        const auto configFd=Call(56,-100,Pointer(configPath),0x241,0644);
        if(configFd<0)audio=configFd;else {const auto written=Call(64,configFd,Pointer(config),sizeof(config)-1);audio=Call(57,configFd);if(written!=static_cast<std::int64_t>(sizeof(config)-1))audio=-5;}
    }
    const bool valid = !result.rootfsStatus && handoffValid && !network && !audio && !kms && !result.uname && !std::strcmp(uts.sysname, "Linux") &&
        result.written == sizeof(message) - 1 && result.read == sizeof(message) - 1 &&
        !std::memcmp(buffer, message, sizeof(message) - 1);
    if (valid && !terminal) result.forkState = ProbeForkState() ? 0 : -5;
    if (valid) {
        UserDevices devices;
        {
            KernelSyscalls backend(&devices);
            const auto elf = RunTrustedStaticElf(kernelfixture::Image, sizeof(kernelfixture::Image),
                kernelfixture::Sites, sizeof(kernelfixture::Sites) / sizeof(kernelfixture::Sites[0]), devices, &backend);
            result.elfStatus = elf.status;
            result.elfExit = elf.exitCode;
            result.elfSyscalls = elf.syscallCount;
            result.kernelCalls = backend.Calls();
        }
        result.elfOutput = devices.TakeConsoleOutput();
    }
    const char pts[]="/dev/pts", ptsType[]="devpts", ptsOptions[]="newinstance,ptmxmode=0666,mode=0620";
    const char ptmx[]="/dev/ptmx", ptmxTarget[]="pts/ptmx";
    result.mount=Call(34,-100,Pointer(pts),0755);
    if (result.mount==-17) result.mount=0;
    if (!result.mount) result.mount=Call(40,Pointer(ptsType),Pointer(pts),Pointer(ptsType),0,Pointer(ptsOptions));
    const bool ptsMounted=!result.mount;
    if (!result.mount) result.mount=Call(36,Pointer(ptmxTarget),-100,Pointer(ptmx));
    if(result.mount==-17)result.mount=0;
    const char shm[]="/dev/shm", shmType[]="tmpfs", shmOptions[]="mode=1777";
    if(!result.mount) result.mount=Call(34,-100,Pointer(shm),01777);
    if(result.mount==-17)result.mount=0;
    if(!result.mount) result.mount=Call(40,Pointer(shmType),Pointer(shm),Pointer(shmType),6,Pointer(shmOptions));
    const bool shmMounted=!result.mount;
    const char device[] = "/dev/mocodisk", home[] = "/home", filesystem[] = "minix", root[] = "/";
    if (diskPath && !distributionRoot && !result.mount) {
        result.mount = moco_kernel_moco_disk_major > 0 ? Call(33, -100, Pointer(device), 0060600,
            static_cast<int64_t>(moco_kernel_moco_disk_major) << 8) : -19;
        if (!result.mount) result.mount = Call(34, -100, Pointer(home), 0755);
        if (!result.mount) result.mount = Call(40, Pointer(device), Pointer(home), Pointer(filesystem), 0, 0);
        if (!result.mount) result.mount = Call(49, Pointer(home));
    }
    bool dataMounted=false;
    if(dataVolume && !result.mount) {
        const char dataDevice[]="/dev/mocodata";const char* dataTarget=distributionRoot?"/home":"/mnt/data";
        result.dataMount=Call(33,-100,Pointer(dataDevice),0060600,(static_cast<int64_t>(moco_kernel_moco_disk_major)<<8)|1);
        if(result.dataMount==-17)result.dataMount=0;
        for(const auto directory:{"/mnt","/mnt/data"})if(!result.dataMount){result.dataMount=Call(34,-100,Pointer(directory),0755);if(result.dataMount==-17)result.dataMount=0;}
        const char* options=result.dataFilesystem=="ntfs3"?"iocharset=utf8,windows_names,nocase":result.dataFilesystem=="vfat"?"utf8=1,shortname=mixed,errors=remount-ro":"errors=remount-ro";
        if(!result.dataMount)result.dataMount=Call(40,Pointer(dataDevice),Pointer(dataTarget),Pointer(result.dataFilesystem.c_str()),6|(result.dataReadOnly?1:0),result.dataFilesystem=="minix"?0:Pointer(options));
        dataMounted=!result.dataMount;
        diagnostics::Emit("storage","data volume mount; filesystem="+result.dataFilesystem+"; readonly="+std::to_string(result.dataReadOnly)+"; status="+std::to_string(result.dataMount));
    }
    std::unique_ptr<ExternalFuse> proc;
    if(terminal && !result.mount){proc=std::make_unique<ExternalFuse>(std::make_shared<NativeProcStorage>(terminal->proc),"/proc");result.procMount=proc->Start();diagnostics::Emit("proc","native namespace mount="+std::to_string(result.procMount));}
    std::unique_ptr<ExternalFuse> usb;
    const auto externalStorage=terminal?terminal->GetExternalStorage():nullptr;
    if(externalStorage && !result.mount && !result.dataMount) {
        usb=std::make_unique<ExternalFuse>(externalStorage);result.usbMount=usb->Start();
        diagnostics::Emit("usb","namespace mount status="+std::to_string(result.usbMount));
    }
    std::unique_ptr<ExternalFuse> sys;
    if(terminal && !result.mount && !result.procMount && !result.dataMount) {
        std::vector<BackendVolume> volumes;
        if(diskPath)volumes.push_back({"mocodisk",distributionRoot?"/":"/home","minix",static_cast<unsigned>(moco_kernel_moco_disk_major),0,KernelDiskCapacity(0),false});
        if(dataMounted)volumes.push_back({"mocodata",distributionRoot?"/home":"/mnt/data",result.dataFilesystem,static_cast<unsigned>(moco_kernel_moco_disk_major),1,KernelDiskCapacity(1),result.dataReadOnly});
        terminal->proc->PublishBackends(BuildBackendInventory(volumes,terminal->audio,externalStorage,usb && !result.usbMount));
        sys=std::make_unique<ExternalFuse>(std::make_shared<NativeProcStorage>(terminal->proc,true),"/sys");result.sysMount=sys->Start();
        diagnostics::Emit("backends","M34 readonly proc/sys inventory; sys_mount="+std::to_string(result.sysMount)+"; volumes="+std::to_string(volumes.size()));
    }
    if (install) result.install = valid && !result.elfStatus && result.elfExit == 43 && !result.mount && !result.dataMount && !result.procMount && !result.sysMount ?
        InstallVfsProgram(programName, *install) : -5;
    if(rootfs&&rootfs->prepare)result.rootfsStatus=result.mount?result.mount:ImportRootfsBundle(rootfs->bundlePath.c_str(),"/home");
    if (terminal && (!rootfs||!rootfs->prepare) && valid && !result.elfStatus && result.elfExit == 43 && !result.mount && !result.dataMount && !result.procMount && !result.sysMount && !result.install) {
        KernelSyscalls backend(terminal);
        const char bin[] = "/bin";
        auto installed = Call(34, -100, Pointer(bin), 0755);
        if (installed == -17) installed = 0;
        if (!installed) installed = InstallExecImage("/bin/moco-terminal", terminalfixture::Image, sizeof(terminalfixture::Image),
            terminalfixture::Sites, sizeof(terminalfixture::Sites)/sizeof(terminalfixture::Sites[0]));
        if (!installed) installed = InstallExecImage("/bin/moco-argv", argvfixture::Image, sizeof(argvfixture::Image),
            argvfixture::Sites, sizeof(argvfixture::Sites)/sizeof(argvfixture::Sites[0]));
        if (!installed && bundledUserspace && !distributionRoot) installed = InstallExecImage("/bin/busybox", bundledUserspace->bytes.data(), bundledUserspace->bytes.size(),
            bundledUserspace->sites.data(), bundledUserspace->sites.size(),bundledUserspace->fsProfiled);
        if(!installed && bundledUserspace && !distributionRoot)installed=InstallBusyboxAliases();
        if(!installed && bundledInterpreter) {
            const char lib[]="/lib", alias[]="/lib/libc.so", target[]="ld-musl-x86_64.so.1";
            const char profileAlias[]="/lib/libc.so.moco",profileTarget[]="ld-musl-x86_64.so.1.moco";
            installed=Call(34,-100,Pointer(lib),0755); if(installed==-17) installed=0;
            if(!installed) installed=InstallExecImage(MuslInterpreter,bundledInterpreter->bytes.data(),bundledInterpreter->bytes.size(),bundledInterpreter->sites.data(),bundledInterpreter->sites.size(),bundledInterpreter->fsProfiled);
            if(!installed) {installed=Call(36,Pointer(target),-100,Pointer(alias));if(distributionRoot&&installed==-17)installed=0;}
            if(!installed) {installed=Call(36,Pointer(profileTarget),-100,Pointer(profileAlias));if(distributionRoot&&installed==-17)installed=0;}
        }
        if(!installed && graphics) {
            const char* directories[]={"/lib","/lib/libweston-10","/run","/run/user","/run/user/0","/usr","/usr/share","/usr/share/fonts","/usr/share/X11","/usr/share/X11/xkb","/usr/share/terminfo","/usr/share/terminfo/f","/etc/fonts","/etc/xdg","/etc/xdg/foot"};
            for(const auto directory:directories) { if(installed) break; installed=Call(34,-100,Pointer(directory),0700); if(installed==-17) installed=0; }
            for(const auto& item:*graphics) {
                if(installed) break;
                installed=item.second.dataOnly?InstallDataFile(item.first.c_str(),item.second.bytes.data(),item.second.bytes.size()):InstallExecImage(item.first.c_str(),item.second.bytes.data(),item.second.bytes.size(),item.second.sites.data(),item.second.sites.size(),item.second.fsProfiled);
            }
        }
        ExecImage image;
        result.terminalStatus = installed ? installed : LoadExecImage("/bin/moco-terminal", image);
        if (!result.terminalStatus) {
            image.arguments.argv = {"/bin/moco-terminal"};
            if(distributionRoot && rootfs->console)image.arguments.argv={"/bin/moco-terminal","--console",rootfs->shell};
            image.arguments.environment = {diskPath ? "HOME=/home" : "HOME=/", distributionRoot?"PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin":"PATH=/bin", "TERM=moco"};
#ifdef MOCO_LKL_CONSOLE_PROBE
            wchar_t footProbe[2]{};if(GetEnvironmentVariableW(L"MOCO_FOOT_AUTOSTART",footProbe,2)==1 && footProbe[0]==L'1')image.arguments.environment.push_back("MOCO_FOOT_AUTOSTART=1");
            wchar_t footCommand[2048]{};const auto footLength=GetEnvironmentVariableW(L"MOCO_FOOT_TEST_COMMAND",footCommand,2048);
            if(footLength && footLength<2048){std::string command="MOCO_FOOT_TEST_COMMAND=";for(unsigned i=0;i<footLength;++i){if(footCommand[i]>127){command.clear();break;}command+=char(footCommand[i]);}if(!command.empty())image.arguments.environment.push_back(command);}
#endif

            for (;;) {
                const auto elf = RunTrustedStaticElf(image.bytes.data(), image.bytes.size(), image.sites.data(),
                    image.sites.size(), *terminal, &backend, &image.arguments);
                result.terminalStatus = elf.status;
                result.terminalExit = elf.exitCode;
                result.terminalSignal = elf.terminationSignal;
                result.terminalFaultCode = elf.faultCode;
                result.terminalFaultInstruction = elf.faultInstruction;
                result.terminalFaultAddress = elf.faultAddress;
                result.terminalFaultExpectedFs=elf.faultExpectedFs; result.terminalFaultObservedFs=elf.faultObservedFs;
                result.terminalSyscalls += elf.syscallCount;
                result.terminalResumes += elf.resumeCount;
                result.terminalYields += elf.yieldCount;
                result.terminalTlsRecoveries += elf.tlsRecoveries;
                result.softwareTlsInstructions+=elf.softwareTlsInstructions;
                result.vmSnapshotBytes+=elf.vmSnapshotBytes; result.vmPeakSnapshotBytes=(std::max)(result.vmPeakSnapshotBytes,elf.vmPeakSnapshotBytes);
                result.execTransitions += elf.execCount;
                if (!elf.execRequested || elf.status) break;
                auto next = backend.TakeExec();
                if (!next) { result.terminalStatus = -5; break; }
                image = std::move(*next);
                ++result.execTransitions;
            }
        }
    }
    if(terminal) {
        const auto stats=terminal->Graphics().Statistics();
        diagnostics::Emit("graphics","M15 counters; hardware="+std::to_string(stats.hardware)+"; frames="+std::to_string(stats.frames)+"; uploads="+std::to_string(stats.uploads)+"; draws="+std::to_string(stats.draws)+"; readbacks="+std::to_string(stats.readbacks)+"; presents="+std::to_string(stats.presents)+"; epoch="+std::to_string(stats.device_epoch));
    }
    if(sys){result.sysUnmount=sys->Stop();sys.reset();}
    if(proc){result.procUnmount=proc->Stop();diagnostics::Emit("proc","native namespace unmount="+std::to_string(result.procUnmount));proc.reset();}
    if(usb){result.usbUnmount=usb->Stop();usb.reset();}
    if(dataMounted) {
        Call(49,Pointer(root));Call(81);const char* target=distributionRoot?"/home":"/mnt/data";
        result.dataUnmount=Call(39,Pointer(target),0);if(result.dataUnmount==-22 || result.dataUnmount==-2)result.dataUnmount=0;
        diagnostics::Emit("storage","data volume unmount; status="+std::to_string(result.dataUnmount));
    }
    if (diskPath && !distributionRoot && !result.mount) {
        Call(49, Pointer(root));
        result.diskSync = Call(81); // asm-generic sync data and inode metadata before detaching the image
        result.unmount = Call(39, Pointer(home), 0);
    }
    if(shmMounted) {
        const auto error=Call(39,Pointer(shm),0);
        if(!result.unmount) result.unmount=error;
    }
    if (ptsMounted) {
        const auto directoryError=Call(49,Pointer(root));
        if (!result.unmount) result.unmount=directoryError;
        const auto error=Call(39,Pointer(pts),0);
        if (!result.unmount) result.unmount=error;
    }
    if(distributionRoot)result.rootfsUnmount=LeaveDistributionRoot(distribution);
    result.halt = lkl_sys_halt();
    const auto handoffReleases=moco_kernel_moco_cpu_no_handoff_releases;
    diagnostics::Emit("kernel","M18 CPU no-handoff releases="+std::to_string(handoffReleases));
#ifdef MOCO_LKL_CONSOLE_PROBE
    std::printf("CPU_HANDOFF_RECOVERY releases=%llu\n",static_cast<unsigned long long>(handoffReleases));
#endif
    result.log += TakeKernelLog();
    if (!result.halt) lkl_cleanup();
    if (diskPath && !result.halt) {
        result.diskFlush = FlushKernelDisk() ? 0 : -5;
        CloseKernelDisk();
    }
    result.status = valid && !result.halt && !result.elfStatus && result.elfExit == 43 &&
        result.elfSyscalls == 13 && result.kernelCalls == 8 &&
        result.elfOutput == "Linux ELF using real Linux VFS\n" &&
        (!terminal || (rootfs&&rootfs->prepare) || !result.terminalStatus) && !result.rootfsStatus && !result.rootfsUnmount &&
        !result.sysMount && !result.sysUnmount && !result.procMount && !result.procUnmount && !result.mount && !result.unmount && !result.dataMount && !result.dataUnmount && !result.diskFlush && !result.diskSync && !result.install &&
        (terminal || !result.forkState) ? 0 : -5;
    return result;
}
KernelBootResult RunKernelBootProbe() { return RunKernel(nullptr, nullptr); }
KernelBootResult RunLinuxSession(UserDevices& devices, const wchar_t* diskPath, const ExecImage* install, const char* programName, const ExecImage* bundledUserspace,const ExecImage* bundledInterpreter,const GraphicsBundle* graphics,const DataVolume* dataVolume,const RootfsOptions* rootfs) {
    devices.lifecycle.Begin();
    struct EndLifecycle {UserDevices& devices;~EndLifecycle(){devices.lifecycle.End();}} end{devices};
    return RunKernel(&devices, diskPath, install, programName, bundledUserspace,bundledInterpreter,graphics,dataVolume,rootfs);
}
} } }




