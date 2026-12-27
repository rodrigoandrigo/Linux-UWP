#requires -Version 7.0
$ErrorActionPreference='Stop'
$p=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'));$u="$p/../MoCoLinux/src/colinux/os/uwp"
[pscustomobject]@{
 Schema='moco-worker-pool-v1';Milestone='M36.4';Enabled=$true;Workers=2;SameVm=$true;PersistentHostThreads=$true
 ControllerOwnsRunQueue=$true;MutationsOnController=$true;SerializedServices=$true;PrivateTlsAndExceptions=$true
 Eligibility='same VM and program; runnable; no active signal frame, caught handler or pending signal'
 InlineSyscalls=@(14,39,60,158,186,218);Futex='existing queue; inline WAIT mismatch and WAKE; blocking waits on controller'
 Limits=@('cooperative safe points; pure computation is not preempted','at most two simultaneous guest turns; other tasks retain serial scheduling','VM mutations, software FS read/modify/write, caught signals and general services use serial fallback','no guarantee of progress for arbitrary oversubscribed user-space spin locks','Xbox hardware acceptance pending')
 Sources=@('user/native_elf.cpp','user/native_worker_context.h','user/native_entry_x64.asm','user/native_proc.h','user/software_fs.h'|ForEach-Object{[pscustomobject]@{Path=$_;Sha256=(Get-FileHash "$u/$_").Hash}})
}|ConvertTo-Json -Depth 5|Set-Content "$p/Assets/LinuxKernel/worker-pool.json"
foreach($name in @('worker-foundation','worker-state','shared-vm-services','scheduler-fairness')){
 $file="$p/Assets/LinuxKernel/$name.json";$m=Get-Content $file -Raw|ConvertFrom-Json
 if($name -eq 'scheduler-fairness'){$m.Parallel=$true;$m.Limits=@('32 syscall maximum quantum; shared VM control work may yield earlier','two controlled guest turns; cooperative safe points; pure computation is not preempted','existing task and snapshot limits retained','Xbox hardware acceptance pending')}
 else{$m.GuestParallelEnabled=$true}
 if($name -eq 'worker-foundation'){$m.GuestExecutors=2;$m.Scope='two controlled guest workers reuse the foundation'}
 if($name -eq 'shared-vm-services'){$m.LockOrder='park reader -> global recursive services -> shared VM for approved worker services, exclusive VM for serial mutation; reverse before guest resume'}
 $m|ConvertTo-Json -Depth 6|Set-Content $file
}
