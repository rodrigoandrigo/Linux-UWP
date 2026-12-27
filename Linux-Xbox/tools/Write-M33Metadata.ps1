#requires -Version 7.0
$ErrorActionPreference='Stop'
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'));$root=[IO.Path]::GetFullPath((Join-Path $project '..'))
$names=@('kernel_syscalls.cpp','kernel_syscalls.h','kernel_network.h','host_network.cpp','host_network.h')
[pscustomobject]@{
 Schema='moco-receive-waitall-v1';Milestone='M33';Recv=$true;Recvmsg=$true;UnixStreams=$true;TcpIPv4=$true;TcpIPv6=$true;Peek=$true;PartialSignals=$true;ReceiveTimeout=$true;AncillaryBoundary=$true;PinnedDescription=$true
 Execution='existing cooperative scheduler and descriptor pins; nonblocking probes, no host blocking recv';Completion='requested capacity, EOF, socket error, ancillary/record boundary, caught signal or fixed receive deadline';Nonblocking='O_NONBLOCK and MSG_DONTWAIT take priority';Datagrams='WAITALL ignored; one record, no merging';Signals='partial bytes first; SA_RESTART before data only when no receive timeout';Timeout='existing host SO_RCVTIMEO plus LKL SO_RCVTIMEO/NEW; fixed deadline, EAGAIN before data, partial count after data';PeekSemantics='LKL queue peek; bounded read-ahead on shared HostSocket retains bytes for later readers and observes FIN behind data';Ancillary='existing SCM_RIGHTS translation; return at control boundary, no suspended received descriptors'
 Sources=@($names|ForEach-Object{$p='MoCoLinux/src/colinux/os/uwp/kernel/'+$_;[pscustomobject]@{Path=$p;Sha256=(Get-FileHash (Join-Path $root $p)).Hash}})
 Limits=@('existing 1 MiB transfer, 1024 vectors, 64 native task and descriptor limits','cooperative host timing, not hard real-time scheduling','urgent data and error queue retain their existing non-WAITALL paths','Xbox/AppContainer acceptance pending')
}|ConvertTo-Json -Depth 6|Set-Content "$project/Assets/LinuxKernel/receive-waitall.json"

