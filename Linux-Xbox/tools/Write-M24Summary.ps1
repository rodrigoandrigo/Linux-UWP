#requires -Version 7.0
param()
$ErrorActionPreference='Stop'
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'));$v=Join-Path $project 'validation';$packageDirectory=Join-Path $project 'AppPackages/M24'
$foot=Get-Content "$v/m24-foot-validation.json" -Raw|ConvertFrom-Json
if(!$foot.Passed -or $foot.Runs.Count -ne 3){throw 'Missing complete M24 Foot validation'}
$package=Get-Content "$packageDirectory/m24-package-validation.json" -Raw|ConvertFrom-Json
if((Get-FileHash $package.Package).Hash -ne $package.Sha256 -or !$package.FootPayloadIntegrity -or !$package.ElfAndPeClosure){throw 'Package validation is stale'}
$checks=@{
 'm24-native-tests.log'='PASS: memory bounds';
 'm24-m8-regression.log'='PASS: M8 software TLS/FS';
 'm24-descriptor-regression.log'='PASS: host-only descriptor';
 'm24-mappings-regression.log'='PASS: file-backed mappings';
 'm24-gpu-regression.log'='PASS: UWP GPU composition';
 'm24-drm-regression.log'='PASS: virtual DRM/KMS';
 'm24-d3d12-regression.log'='PASS: Linux -> D3D12';
 'm24-alsa-regression.log'='PASS: M13 signals';
 'm24-network-regression.log'='PASS: M11 pins';
 'm24-parallel-regression.log'='64 processes, 0 failures'
}
$regressions=@(foreach($name in ($checks.Keys|Sort-Object)){
 $path=Join-Path $v $name
 if(!(Get-Content $path -Raw).Contains($checks[$name])){throw "Missing regression evidence: $name"}
 [pscustomobject]@{Log=$path;Sha256=(Get-FileHash $path).Hash;Passed=$true}
})
$pixels=Get-Content (Join-Path $foot.Work 'pixels.json') -Raw|ConvertFrom-Json
if(!$pixels.VisibleText -or !$pixels.TextPixelsEqualAfterReopen){throw 'Missing captured pixel evidence'}
[pscustomobject]@{
 Milestone='M24';Passed=$true;Upstream='Foot 1.13.1';Foot=$foot;Pixels=$pixels;Regressions=$regressions
 Package=$package;PackageSignature=(Get-Content "$packageDirectory/signature-validation.json" -Raw|ConvertFrom-Json)
 DefaultInteractiveShellTested=$true;XboxHardwareExecuted=$false;AppContainerExecuted=$false
 PackageInstalled=$false;CertificateImported=$false
 Limits=@('render workers disabled through upstream configuration','full terminal job control and IME/complex shaping not included','physical Xbox suspend/resume acceptance pending')
}|ConvertTo-Json -Depth 10|Set-Content "$v/m24-summary.json"
Write-Output 'PASS: M24 runtime, three launches, interactive shell, pixel comparison, regressions and signed package consolidated; no installation.'
