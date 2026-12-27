#requires -Version 7.0
$ErrorActionPreference='Stop'
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'));$root=[IO.Path]::GetFullPath((Join-Path $project '..'))
$names=@('user/native_elf.cpp','user/native_task_limits.h','user/backend_capabilities.h','user/backend_inventory.h','user/native_proc.h','user/audio_session.h','user/user_devices.h','kernel/kernel_boot.cpp','kernel/kernel_boot.h','kernel/lkl_disk.cpp','kernel/lkl_disk.h','kernel/kernel_syscalls.cpp','kernel/host_audio.cpp','kernel/host_alsa.cpp','kernel/host_alsa.h','kernel/host_drm.cpp','kernel/external_fuse.cpp')
[pscustomobject]@{
 Schema='moco-scheduler-fairness-v1';Milestone='M35';Quantum=32;TaskLimit=64;SnapshotBudget=536870912;RoundRobin=$true;SafePoints=$true;Accounting=$true;Parallel=$false
 Sources=@($names|ForEach-Object{$p='MoCoLinux/src/colinux/os/uwp/'+$_;[pscustomobject]@{Path=$p;Sha256=(Get-FileHash (Join-Path $root $p)).Hash}})
 Limits=@('cooperative only; pure computation without safe points is not preempted','32 completed normal syscalls per dispatch when peers exist','existing task and snapshot admission limits retained','worker CPU includes synchronous syscall emulation; dispatch and service counters separate','Xbox hardware acceptance pending')
}|ConvertTo-Json -Depth 6|Set-Content "$project/Assets/LinuxKernel/scheduler-fairness.json"
