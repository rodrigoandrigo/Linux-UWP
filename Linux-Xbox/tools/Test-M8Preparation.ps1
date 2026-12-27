#requires -Version 7.0
param([switch]$NoBuild,[string]$HostTestsPath)
$ErrorActionPreference='Stop'
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$evidence=Join-Path $project 'validation'
if(!$HostTestsPath){$HostTestsPath=Join-Path $project 'x64/HostTests/host_tests.exe'}
if(!$NoBuild) {
 & "$PSScriptRoot/Build-M8Profiles.ps1" *> (Join-Path $evidence 'm8-profile-build.log')
 & (Join-Path $project '../MoCoLinux/src/colinux/os/uwp/kernel/build-host.cmd') *> (Join-Path $evidence 'm8-host-build.log')
 if($LASTEXITCODE) {throw 'M8 host build failed'}
 & "$PSScriptRoot/Test-NativeHost.cmd" *> (Join-Path $evidence 'm8-native-tests.log')
 if($LASTEXITCODE) {throw 'M8 component build/tests failed'}
}
$previousBackend=$env:MOCO_FORCE_SOFTWARE_TLS;$previousLog=$env:MOCO_DIAGNOSTIC_LOG;$previousFrame=$env:MOCO_COMPOSITOR_FRAME
try {
 # This only disables the native fast path. CPUID/probe results are never changed.
 $env:MOCO_FORCE_SOFTWARE_TLS='1'
 & "$PSScriptRoot/Test-M7Probe.ps1" -NoBuild -NoBuildAssets *> (Join-Path $evidence 'm8-m7-software.log')
 Copy-Item (Join-Path $evidence 'm7-validation.json') (Join-Path $evidence 'm8-m7-software-validation.json') -Force
 $cases=Get-Content (Join-Path $evidence 'm8-m7-software-validation.json') -Raw | ConvertFrom-Json
 $positive=Get-Content ($cases | Where-Object case -eq 'positive').report -Raw | ConvertFrom-Json
 if($positive.tlsBackend -cne 'software' -or $positive.softwareTlsInstructions -lt 16 -or !$positive.passed) {throw 'Software TLS was not exercised'}
 $env:MOCO_DIAGNOSTIC_LOG=Join-Path $evidence 'm8-m6-runtime.jsonl'
 & "$PSScriptRoot/Test-LinuxDesktop.ps1" -CliOnly -NoBuild -NoPresenter *> (Join-Path $evidence 'm8-m6-software.log')
 $desktop=Get-Content (Join-Path $evidence 'm5-summary.json') -Raw | ConvertFrom-Json
 if($desktop.AcceptanceGpuReadbackChecks -ne 2) {throw 'Both M6 GPU readbacks are required'}
 $counts=@()
 foreach($name in @('m5-runtime.log','m5-persistence.log')) {
  $text=Get-Content (Join-Path $evidence $name) -Raw
  if($text -notmatch 'M8 backend=software; software_tls=(\d+)' -or [long]$Matches[1] -le 0) {throw "M6 software backend not executed: $name"}
  $counts += [long]$Matches[1]
  Copy-Item (Join-Path $evidence $name) (Join-Path $evidence ('m8-'+$name)) -Force
 }
 $env:MOCO_COMPOSITOR_FRAME=Join-Path $evidence 'm5-scene.bgra'
 & $HostTestsPath *> (Join-Path $evidence 'm8-components-software.log')
 if($LASTEXITCODE) {throw 'Software TLS or composed-frame components failed'}
 [pscustomobject]@{Milestone='M8';Backend='software';M7Cases=$cases;M7SoftwareTlsInstructions=$positive.softwareTlsInstructions;M6Phases=@('initial','persistence');M6SoftwareTlsInstructions=$counts;M6Checks=$desktop.Checks.Count;M6GpuReadbacks=$desktop.AcceptanceGpuReadbackChecks;FullFrameWarpReadback=$true;HardwareExecuted=$false;PackageInstalled=$false;CertificateImported=$false} | ConvertTo-Json -Depth 7 | Set-Content (Join-Path $evidence 'm8-validation.json')
} finally {
 $env:MOCO_FORCE_SOFTWARE_TLS=$previousBackend;$env:MOCO_DIAGNOSTIC_LOG=$previousLog;$env:MOCO_COMPOSITOR_FRAME=$previousFrame
}
Write-Output 'PASS: M8 software TLS/FS, M7 ladder and negative cases, M6 initial/persistence, shared GPU readback and native ALU/flags differential tests. No package installation.'
