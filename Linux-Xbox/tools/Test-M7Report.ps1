#requires -Version 7.0
param([Parameter(Mandatory)][string]$ReportPath,[switch]$RequireXbox,[string]$ExpectedNonce)
$ErrorActionPreference='Stop'
$r=Get-Content -LiteralPath $ReportPath -Raw | ConvertFrom-Json
if($r.schema -ne 'moco-m7-probe-v1' -or !$r.nonce -or !$r.complete -or !$r.passed) {throw 'M7 incomplete or failed'}
if($ExpectedNonce -and $r.nonce -cne $ExpectedNonce) {throw 'Stale or uncorrelated M7 report'}
if($r.probeVersion -eq 'M7.1') {
 foreach($leaf in @('leaf0','leaf1','leaf7Subleaf0')) {
  if($r.cpuid.$leaf.Count -ne 4) {throw "Missing raw CPUID registers: $leaf"}
  foreach($register in $r.cpuid.$leaf) {if($register -is [bool] -or $register -is [string] -or $register -lt 0 -or $register -gt [uint32]::MaxValue) {throw 'Invalid raw CPUID register'}}
 }
 $announced=($r.cpuid.leaf7Subleaf0[1] -band 1) -ne 0
 if($r.cpuSupportedFs -isnot [bool] -or $r.cpuSupportedFs -ne $announced) {throw 'CPUID bit/metadata mismatch'}
}
$software=$r.tlsBackend -ceq 'software'
foreach($field in @('fsAttempted','gsUnchanged','assetsLoaded','kernelExecuted')) {
 if($r.$field -cne $true) {throw "M7 required evidence missing: $field"}
}
foreach($field in @('kernelStatus','terminalStatus','exit','signal','halt','mount','unmount','sync','flush','logErrors')) {
 if($null -eq $r.$field -or $r.$field -ne 0) {throw "M7 failed/missing status: $field"}
}
if($software) {
 if($r.runtimeVersion -cne 'M8' -or $r.softwareTlsInstructions -lt 16) {throw 'Missing software TLS execution evidence'}
} elseif(!$r.fsEffective -or !$r.fsRestored -or $r.fsException -ne 0 -or $r.fsBefore -ne $r.fsAfter -or $r.fsRepairs -lt 16) {throw 'Missing native TLS evidence'}
if($r.logCallbacks -lt 1 -or $r.logRecords -lt 1 -or $r.error) {throw 'M7 logging/result failed'}
foreach($stage in @('static_tls','pthreads','musl_loader','dynamic_tls','dlopen_dlclose')) {
 if($r.stages.$stage -cne 'pass') {throw "M7 stage not passed: $stage"}
}
if($RequireXbox -and ($r.deviceFamily -cne 'Windows.Xbox' -or $r.hardwarePassed -cne $true)) {throw 'Actual Xbox M7 evidence required'}
if($r.deviceFamily -cne 'Windows.Xbox' -and $r.hardwarePassed -cne $false) {throw 'Host execution cannot be reported as Xbox acceptance'}
Write-Output "PASS: M7 report $ReportPath (device=$($r.deviceFamily); osReportedFs=$($r.osReportedFs); effective=$($r.fsEffective))"
