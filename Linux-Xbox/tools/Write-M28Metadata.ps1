#requires -Version 7.0
$ErrorActionPreference='Stop'
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'));$root=[IO.Path]::GetFullPath((Join-Path $project '..'))
$names=@('user/native_signal_abi.h','user/native_signal_context.h','user/native_process_state.h','user/native_elf.cpp','user/native_entry_x64.asm','user/native_mappings.h','kernel/kernel_syscalls.cpp','kernel/kernel_notifications.h')
$sources=@($names|ForEach-Object{$path='MoCoLinux/src/colinux/os/uwp/'+$_;[pscustomobject]@{Path=$path;Sha256=(Get-FileHash (Join-Path $root $path)).Hash}})
[pscustomobject]@{
 Schema='moco-native-signals-v1';Milestone='M28';SA_SIGINFO=$true;Sigaltstack=$true;SS_AUTODISARM=$true;RealtimeSignals=$true
 SignalRange=@(1,64);RealtimeRange=@(32,64);MuslRealtimeRange=@(34,64);QueueLimitPerProcess=256;HandlerDepthLimit=16
 MinimumAltStackBytes=16384;MinimumPublishedAuxv=51;SiginfoBytes=128;StackAbiBytes=24;UcontextBytes=936;FpstateBytes=512
 Syscalls=@('rt_sigaction','rt_sigprocmask','rt_sigpending','rt_sigreturn','sigaltstack','rt_sigtimedwait','rt_sigqueueinfo','rt_tgsigqueueinfo','kill','tkill','tgkill')
 Integration=@('existing native task scheduler','shared VM and pthread task groups','existing futex waits','signalfd and epoll','ELF profiles and musl restorer')
 QueueOrder='directed before shared, ascending signal number and FIFO per real-time signal; SIGKILL first';StandardSignals='coalesced, first siginfo retained';QueueFull='EAGAIN'
 Sigreturn='edited native GPRs, signal mask and legacy FXSAVE; validates code, native or registered signal stack, MXCSR and altstack'
 Delivery='cooperative syscall, scheduler and supported fault boundaries';HostDispatch='private guarded stack, guest frame copied after Windows exception dispatch'
 Exec='preserves pending signals and mask; resets caught actions and alternate stack';Fork='inherits mask/actions/alternate stack, starts with empty pending queues';Threads='private directed queues, shared process queue and limit, alternate stack per task'
 Limitations=@('legacy FXSAVE only; no AVX XSAVE context','no arbitrary unregistered stack switch through ucontext','no ptrace or core dumps','not asynchronous instruction preemption','no full Linux process isolation')
 Sources=$sources
}|ConvertTo-Json -Depth 6|Set-Content "$project/Assets/LinuxKernel/native-signals.json"
