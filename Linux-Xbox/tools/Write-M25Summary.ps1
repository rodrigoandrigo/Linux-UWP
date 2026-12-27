#requires -Version 7.0
param()
$ErrorActionPreference='Stop'
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'));$v=Join-Path $project 'validation';$packages=Join-Path $project 'AppPackages/M25'
$busybox=Get-Content "$v/m25-busybox-validation.json" -Raw|ConvertFrom-Json
$foot=Get-Content "$v/m25-foot-validation.json" -Raw|ConvertFrom-Json
$repro=Get-Content "$v/m25-repro-validation.json" -Raw|ConvertFrom-Json
$package=Get-Content "$packages/m25-package-validation.json" -Raw|ConvertFrom-Json
$signature=Get-Content "$packages/signature-validation.json" -Raw|ConvertFrom-Json
$closure=Get-Content "$packages/package-audit.json" -Raw|ConvertFrom-Json
$elfHash=(Get-FileHash "$project/Assets/LinuxUserspace/busybox.elf").Hash
if(!$busybox.Passed -or $busybox.Results.Count -ne 3 -or $busybox.ElfSha256 -ne $elfHash){throw 'BusyBox acceptance missing or stale'}
if(!$foot.Passed -or $foot.Runs.Count -ne 2 -or $foot.Runs[0].HostPid -eq $foot.Runs[1].HostPid){throw 'Missing independent Foot launches and existing-disk reconstruction'}
if(!$repro.IncrementalBuildReproduced -or $repro.ElfSha256 -ne $elfHash){throw 'Missing reproducible BusyBox build'}
if(!$package.Passed -or (Get-FileHash $package.Package).Hash -ne $package.Sha256 -or $signature.Sha256 -ne $package.Sha256 -or !$signature.CmsSignatureValid -or !$signature.PayloadBlockHashesValid -or $closure.ExternalPackageDependencies -ne 0){throw 'Signed package is stale or incomplete'}
$checks=@{
 'm25-native-tests.log'='PASS: memory bounds';'m25-m8-regression.log'='PASS: M8 software TLS/FS';
 'm25-m24-regression.log'='PASS: upstream Foot';'m25-descriptors-regression.log'='PASS: host-only descriptor';
 'm25-mappings-regression.log'='PASS: file-backed mappings';'m25-threads-regression.log'='PASS:';
 'm25-CrossSignals-regression.log'='PASS:';'m25-ProcessGroups-regression.log'='PASS:';'m25-Pty-regression.log'='PASS:';
 'm25-SignalInterrupt-regression.log'='PASS:';'m25-SignalPollMask-regression.log'='PASS:';'m25-SignalSuspend-regression.log'='PASS:';'m25-Timers-regression.log'='PASS:';
 'm25-gpu-regression.log'='PASS: UWP GPU composition';'m25-drm-regression.log'='PASS: virtual DRM/KMS';
 'm25-parallel-regression.log'='64 processes, 0 failures';'m25-inventory.log'='45 applets'
}
$regressions=@(foreach($name in ($checks.Keys|Sort-Object)){$path=Join-Path $v $name;if(!(Get-Content $path -Raw).Contains($checks[$name])){throw "Missing regression evidence: $name"};[pscustomobject]@{Log=$path;Sha256=(Get-FileHash $path).Hash;Passed=$true}})
[pscustomobject]@{
 Milestone='M25';Passed=$true;BusyBox=$busybox;Foot=$foot;Reproducibility=$repro;Regressions=$regressions
 Package=$package;Signature=$signature;ExternalPackageDependencies=$closure.ExternalPackageDependencies;ProfiledElfs=$closure.ProfiledElfs
 XboxHardwareExecuted=$false;AppContainerExecuted=$false;PackageInstalled=$false;CertificateImported=$false
 Limits=@('45 applets, not every BusyBox applet','native procfs view and network/administration applets remain separate','SYS_vfork remains unsupported; BusyBox spawn/tar use explicit fork adaptations','realtime signals, wait4 rusage and advanced VMIN/VTIME modes are not complete','physical Xbox/dashboard acceptance pending')
}|ConvertTo-Json -Depth 10|Set-Content "$v/m25-summary.json"
Write-Output 'PASS: M25 tools, scripts, job control, Foot, reproducibility, regressions and signed self-contained Debug x64 package; no installation.'
