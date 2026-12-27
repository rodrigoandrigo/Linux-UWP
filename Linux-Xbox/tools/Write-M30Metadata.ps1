#requires -Version 7.0
param([switch]$Multithread)
$ErrorActionPreference='Stop'
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'));$root=[IO.Path]::GetFullPath((Join-Path $project '..'));$kernel="$root/MoCoLinux/.native-kernel"
$names=@('kernel/kernel_ipc.h','kernel/kernel_ipc_namespace.h','kernel/kernel_syscalls.h','kernel/kernel_syscalls.cpp','kernel/apply_native_patches.py','kernel/apply_ipc_namespace_patches.py','kernel/build_kernel.sh','user/native_elf.cpp','user/programs/moco_mq_notify.c')
$paths=@($names|ForEach-Object{'MoCoLinux/src/colinux/os/uwp/'+$_})+@('Linux-Xbox/tools/Build-LinuxLibc.ps1')
$sources=@($paths|ForEach-Object{[pscustomobject]@{Path=$_;Sha256=(Get-FileHash (Join-Path $root $_)).Hash}})
$config=Get-Content "$kernel/build-lkl-native/.config" -Raw
foreach($option in @('NAMESPACES','IPC_NS','SYSVIPC','POSIX_MQUEUE')){if($config -notmatch "(?m)^CONFIG_$option=y`r?$"){throw "Missing CONFIG_$option"}}
$ks=@('ipc/namespace.c','ipc/mqueue.c','kernel/nsproxy.c','arch/lkl/kernel/syscalls.c')|ForEach-Object{[pscustomobject]@{Path=$_;Sha256=(Get-FileHash "$kernel/lkl-source/$_").Hash}}
[pscustomobject]@{
 Schema='moco-ipc-namespaces-v1';Milestone='M30';IpcNamespaces=$true;SigevThread=$true;MultithreadForkExec=[bool]$Multithread
 Syscalls=@('unshare(CLONE_NEWIPC)','clone(CLONE_NEWIPC)','setns(fd, CLONE_NEWIPC or zero)');NamespaceHandles='real LKL nsproxy and nsfs file references';NamespacePaths=@('/proc/self/ns/ipc','/proc/thread-self/ns/ipc','/proc/<native-pid>/ns/ipc')
 Isolated=@('System V keys and ids','SysV metadata/SEM_UNDO wait accounting','POSIX queue names');Retained=@('inherited open queue descriptors','existing SHM attachments with original namespace references');UnshareUndo='detaches native undo list; applies on last reference in its original namespace'
 ThreadNotification='Linux netlink cookie ABI, M29 native queue transitions and waiters';CookieBytes=32;CallbackBackend='musl pthread_create/join with existing TLS, scheduler and futex';CallbackReaper='one joinable helper per notifying process; completed workers joined and released';CallbackAttributes=$true;CallbackRearm=$true;ThreadCancellationCookies=$true
 KernelObjectSha256=(Get-FileHash "$kernel/build-lkl-native/lkl-msvc.obj").Hash;SharedMuslSha256=(Get-FileHash "$kernel/musl-shared/lib/libc.so").Hash;StaticMuslSha256=(Get-FileHash "$kernel/musl-native/lib/libc.a").Hash
 Limitations=@('native API exposes only IPC namespaces; no user/PID/network/mount namespace creation','namespace paths accept canonical absolute paths; IPC namespace directory listing is not added',$(if($Multithread){'SIGEV_THREAD keeps one collector thread; child helper state reset by musl fork hooks'}else{'existing multithread fork/exec restrictions remain; SIGEV_THREAD keeps one collector thread'}),'callback workers are internally joinable and automatically collected; general pthread_detach is unchanged','cooperative execution and existing task/queue/memory limits','kernel diagnostic proc tables retain LKL task PIDs')
 KernelSources=@($ks);Sources=$sources
}|ConvertTo-Json -Depth 6|Set-Content "$project/Assets/LinuxKernel/ipc-namespaces.json"
