#requires -Version 7.0
param([switch]$Namespaces)
$ErrorActionPreference='Stop'
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'));$root=[IO.Path]::GetFullPath((Join-Path $project '..'));$kernel="$root/MoCoLinux/.native-kernel"
$names=@('kernel/kernel_ipc.h','kernel/kernel_syscalls.h','kernel/kernel_syscalls.cpp','kernel/apply_native_patches.py','kernel/apply_ipc_patches.py','kernel/build_kernel.sh','user/native_elf.cpp','user/native_mappings.h')
$sources=@($names|ForEach-Object{$path='MoCoLinux/src/colinux/os/uwp/'+$_;[pscustomobject]@{Path=$path;Sha256=(Get-FileHash (Join-Path $root $path)).Hash}})
$config=Get-Content "$kernel/build-lkl-native/.config" -Raw
foreach($option in @('SYSVIPC','POSIX_MQUEUE')){if($config -notmatch "(?m)^CONFIG_$option=y`r?$"){throw "Missing CONFIG_$option"}}
$kernelSources=@('ipc/shm.c','ipc/sem.c','ipc/msg.c','ipc/mqueue.c','arch/lkl/kernel/syscalls.c')|ForEach-Object{[pscustomobject]@{Path=$_;Sha256=(Get-FileHash "$kernel/lkl-source/$_").Hash}}
[pscustomobject]@{
 Schema='moco-native-ipc-v1';Milestone='M29';KernelObjectsAuthoritative=$true;Sysv=@('shared memory','semaphores','messages');PosixQueues=$true;SemUndo=$true
 SharedMemory='existing LKL shm object and file; native MapFile/MAP_SHARED sections; kernel permissions, nattch and RMID lifetime';ShmAttachPrivateService='-0x4d4f4355';ShmMaxBytes=67108864;AttachmentsPerVm=128
 Waits='existing cooperative I/O scheduler; SysV mutation epochs, POSIX kernel poll and real-time deadlines';SemopMax=500;SysvMessageMaxBytes=8192;PosixTransferMaxBytes=1048576
 SemidDsNativeBytes=104;SemidDsLklBytes=88;ShmidDsBytes=112;MsqidDsBytes=120;MqAttrBytes=64
 Fork='shared objects and copied attachments, independent SEM_UNDO';Threads='shared VM attachments and CLONE_SYSVSEM undo state';Exec='detaches SHM, closes CLOEXEC queues, preserves SEM_UNDO'
 Notifications=(@('SIGEV_NONE','SIGEV_SIGNAL through M28 native queues')+$(if($Namespaces){@('SIGEV_THREAD through musl pthreads/netlink')}else{@()}));IpcNamespaces=[bool]$Namespaces;Readiness=@('poll','epoll');Namespace=$(if($Namespaces){'real LKL IPC namespaces, unshare/clone/setns and referenced nsfs descriptors'}else{'one LKL IPC namespace per kernel boot; no disk recreation'})
 NativePids='control APIs report frontend PIDs; kernel diagnostic proc tables retain LKL task identity'
 Limitations=(@($(if($Namespaces){'no arbitrary credentials'}else{'no IPC namespaces or arbitrary credentials'}),'SHM_EXEC and SHM_REMAP unsupported; explicit addresses require existing 64 KiB host alignment','extended IPC_INFO and IPC_STAT index enumeration unsupported','cooperative delivery and existing task/memory limits')+$(if(!$Namespaces){@('SIGEV_THREAD queue notification unsupported')}else{@()}))
 KernelObjectSha256=(Get-FileHash "$kernel/build-lkl-native/lkl-msvc.obj").Hash;KernelSources=@($kernelSources);Sources=$sources
}|ConvertTo-Json -Depth 6|Set-Content "$project/Assets/LinuxKernel/native-ipc.json"
