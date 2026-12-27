#requires -Version 7.0
$ErrorActionPreference='Stop'
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'));$root=[IO.Path]::GetFullPath((Join-Path $project '..'));$kernel="$root/MoCoLinux/.native-kernel"
$names=@('user/native_elf.cpp','user/user_syscalls.h','user/native_process_state.h','user/native_mappings.h','kernel/kernel_syscalls.h','kernel/kernel_syscalls.cpp','user/programs/moco_mq_notify.c','user/programs/prepare_musl_fork.py')
$paths=@($names|ForEach-Object{'MoCoLinux/src/colinux/os/uwp/'+$_})+@('Linux-Xbox/tools/Build-LinuxLibc.ps1')
$sources=@($paths|ForEach-Object{[pscustomobject]@{Path=$_;Sha256=(Get-FileHash (Join-Path $root $_)).Hash}})
[pscustomobject]@{
 Schema='moco-multithread-process-v1';Milestone='M31';MultithreadFork=$true;MultithreadExec=$true;LeaderPidPreserved=$true;CrossThreadWait=$true;FailedExecKeepsPeers=$true
 Fork='existing cooperative VM snapshot; only caller survives in new process';ThreadState='caller TLS, registers, signal mask and altstack inherited; new pending queues and process identity';Memory='existing private banks copied, shared sections retained';ParentIdentity='thread-group PID, waitable by any thread in parent group'
 Exec='existing profiled ELF/musl loader and descriptor commit before sibling retirement';ExecCaller='leader or secondary thread, including an exited leader';ExecState='original process PID/PPID/start time, caller mask, group pending signals and IPC namespace; fresh image/TLS; CLOEXEC and caught-signal reset';ExecTakeover='retains leader backend ownership, including borrowed root owner';PeerCleanup='cancel waits and pins, clear TID/wake existing futex, discard private pending signals, retain accounting; no sibling SIGCHLD'
 MuslForkHooks='original allocator, loader, thread-list and user atfork hooks; source-port mq_notify helper reset before user child handlers';MqFork='parent notifications untouched; child closes orphan helper fds and can create its own collector/callbacks';CallbackFork=$true
 TaskLimit=64;SnapshotBudgetBytes=536870912;Sources=$sources
 ForkSourceSha256=(Get-FileHash "$kernel/musl-source/src/process/fork.c").Hash;MqSourceSha256=(Get-FileHash "$kernel/musl-source/src/mq/mq_notify.c").Hash;StaticMuslSha256=(Get-FileHash "$kernel/musl-native/lib/libc.a").Hash;SharedMuslSha256=(Get-FileHash "$kernel/musl-shared/lib/libc.so").Hash;KernelObjectSha256=(Get-FileHash "$kernel/build-lkl-native/lkl-msvc.obj").Hash
 Limitations=@('cooperative execution, existing snapshot/task/fd/memory limits','application locks and external library state require correct pthread_atfork and POSIX child-side discipline','general pthread_detach and asynchronous cancellation remain unsupported','vfork/posix_spawn CLONE_VM|CLONE_VFORK paths are not implemented by this step','full physical Linux process isolation and robust-futex owner cleanup are not added','Xbox/AppContainer acceptance pending')
}|ConvertTo-Json -Depth 6|Set-Content "$project/Assets/LinuxKernel/multithread-process.json"
