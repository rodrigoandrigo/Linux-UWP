#requires -Version 7.0
$ErrorActionPreference='Stop'
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'));$root=[IO.Path]::GetFullPath((Join-Path $project '..'))
$paths=@('MoCoLinux/src/colinux/os/uwp/kernel/kernel_syscalls.cpp','MoCoLinux/src/colinux/os/uwp/kernel/kernel_syscalls.h')
[pscustomobject]@{
 Schema='moco-terminal-reads-v1';Milestone='M32';VminVtime=$true;Readv=$true;PartialSignalCompletion=$true;PinnedDescription=$true
 Immediate='MIN=0 TIME=0: available bytes or zero';Minimum='MIN>0 TIME=0: accumulate min(VMIN, capacity)';TotalTimer='MIN=0 TIME>0: first available bytes or zero after deciseconds';InterbyteTimer='MIN>0 TIME>0: unlimited first-byte wait, reset timer on new bytes, partial result on expiry'
 Nonblocking='O_NONBLOCK takes priority and returns available bytes or EAGAIN';Signals='return received bytes before EINTR; existing SA_RESTART only before any bytes';Hangup='received bytes first, then existing EOF/error';ReadVectors='one imported output shape and combined capacity';ModeChanges='recheck minimum, timer and canonical mode while blocked'
 Reused=@('LKL N_TTY canonical editing, PTY packet mode and readiness','existing cooperative scheduler, monotonic clock, signals and descriptor pins','existing musl read/readv wrappers and ELF profiles')
 Sources=@($paths|ForEach-Object{[pscustomobject]@{Path=$_;Sha256=(Get-FileHash (Join-Path $root $_)).Hash}})
 Limits=@('existing read capacity 64 KiB, readv capacity 1 MiB and 1024 vectors','timing uses host monotonic cooperative wakeups, not hard real-time deadlines','socket MSG_WAITALL remains outside the terminal read contract','physical Xbox/AppContainer acceptance pending')
}|ConvertTo-Json -Depth 6|Set-Content "$project/Assets/LinuxKernel/terminal-reads.json"
