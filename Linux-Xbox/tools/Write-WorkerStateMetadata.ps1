$ErrorActionPreference='Stop'
$p=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'));$u="$p/../MoCoLinux/src/colinux/os/uwp/user"
[pscustomobject]@{Schema='moco-worker-state-v1';WorkerStateSeparated=$true;Tls=$true;Signals=$true;ExceptionRouter=$true;PrivateTrampolines=$true;RouterSlots=2;GuestParallelEnabled=$false;Sources=@('native_worker_context.h','native_elf.cpp','native_entry_x64.asm'|ForEach-Object{[pscustomobject]@{Path=$_;Sha256=(Get-FileHash "$u/$_").Hash}})}|ConvertTo-Json -Depth 5|Set-Content "$p/Assets/LinuxKernel/worker-state.json"
$m=Get-Content "$p/Assets/LinuxKernel/worker-foundation.json" -Raw|ConvertFrom-Json;foreach($s in $m.Sources){$s.Sha256=(Get-FileHash "$u/$($s.Path)").Hash};$m|ConvertTo-Json -Depth 5|Set-Content "$p/Assets/LinuxKernel/worker-foundation.json"
