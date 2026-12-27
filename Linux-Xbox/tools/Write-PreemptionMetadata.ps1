#requires -Version 7.0
$ErrorActionPreference='Stop'
$p=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'));$u="$p/../MoCoLinux/src/colinux/os/uwp"
[pscustomobject]@{
 Schema='moco-native-preemption-v1';Milestone='M37';Enabled=$true;QuantumMs=8;Workers=2
 Mechanism='VirtualProtectFromApp execute revocation to readonly; existing worker exception router and CONTEXT continuation'
 CpuOnly=$true;SerialAndPool=$true;DynamicModules=$true;HandlerThunksExcluded=$true;ControllerRestoresBeforeVmMutation=$true
 PendingMainStackCaptured=$true;CrossPageFetch=$true;ReservationBoundariesRespected=$true
 Limits=@('target wall quantum, not a hard realtime deadline; host scheduling adds latency','interrupts Linux guest execution only; host service calls finish at their existing safe boundary','trusted profiled x64 images; existing CONTEXT register contract','Xbox/AppContainer hardware acceptance pending')
 Sources=@('user/native_preemption.h','user/native_elf.cpp','user/native_elf.h','user/native_mappings.h','user/native_proc.h'|ForEach-Object{[pscustomobject]@{Path=$_;Sha256=(Get-FileHash "$u/$_").Hash}})
}|ConvertTo-Json -Depth 5|Set-Content "$p/Assets/LinuxKernel/native-preemption.json"
foreach($name in @('worker-pool','scheduler-fairness')){
 $file="$p/Assets/LinuxKernel/$name.json";$m=Get-Content $file -Raw|ConvertFrom-Json
 if($name -eq 'worker-pool'){$m.Limits=@('timed execute revocation preempts CPU-only computation','at most two simultaneous guest turns; round-robin scheduling for other runnable tasks','VM mutations, software FS read/modify/write, caught signals and general services use serial fallback','host service calls complete at their existing safe boundary','Xbox hardware acceptance pending')}
 else{$m.Limits=@('32 syscall maximum quantum plus 8ms target wall quantum','CPU-only tasks preempted by execute revocation; host services finish at safe boundaries','existing task and snapshot limits retained','Xbox hardware acceptance pending')}
 $m|ConvertTo-Json -Depth 6|Set-Content $file
}
