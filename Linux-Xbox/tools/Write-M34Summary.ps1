#requires -Version 7.0
$ErrorActionPreference='Stop'
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'));$v=Join-Path $project 'validation';$dir=Join-Path $project 'AppPackages/M34';$moco=[IO.Path]::GetFullPath((Join-Path $project '../MoCoLinux'))
$native=Get-Content "$v/m34-process-validation.json" -Raw|ConvertFrom-Json
$dynamic=Get-Content "$v/m34-dynamic-All-validation.json" -Raw|ConvertFrom-Json
foreach($run in @($native,$dynamic)){
 if(!$run.Passed -or $run.Cases.Count -ne $(if($run.Dynamic){6}else{12}) -or @($run.Cases|Where-Object {!$_.Passed}).Count -or $run.ProbeSha256 -ne (Get-FileHash "$moco/.native-kernel/host/kernel_boot_probe.exe").Hash -or $run.FixtureSourceSha256 -ne (Get-FileHash "$moco/src/colinux/os/uwp/user/programs/m34_inventory_test.c").Hash -or $run.StaticMuslSha256 -ne (Get-FileHash "$moco/.native-kernel/musl-native/lib/libc.a").Hash -or $run.SharedMuslSha256 -ne (Get-FileHash "$moco/.native-kernel/musl-shared/lib/libc.so").Hash -or $run.ElfSha256 -ne (Get-FileHash $run.ElfPath).Hash){throw 'Missing or stale M34 validation'}
 foreach($case in $run.Cases){$text=Get-Content $case.Log -Raw;if(!$text.Contains('M34 INVENTORY PASS')-or !$text.Contains('SCRIPT status=0; exit=0;')-or $text.Contains('LKL HOST PANIC')){throw "Invalid case: $($case.Log)"}}
}
if($native.Dynamic -or !$dynamic.Dynamic){throw 'Both static and dynamic musl runs are required'}
$package=Get-Content "$dir/m34-package-validation.json" -Raw|ConvertFrom-Json
$signature=Get-Content "$dir/signature-validation.json" -Raw|ConvertFrom-Json
$audit=Get-Content "$dir/package-audit.json" -Raw|ConvertFrom-Json
if(!$package.Passed -or $package.NegativeCases -ne 9 -or $package.Sha256 -ne (Get-FileHash $package.Package).Hash -or $signature.Sha256 -ne $package.Sha256 -or !$signature.CmsSignatureValid -or !$signature.PayloadBlockHashesValid -or !$signature.SignedBlockmapDigestValid -or $audit.ExternalPackageDependencies -ne 0){throw 'Missing valid signed self-contained M34 package'}
& 'C:/msys64/ucrt64/bin/python.exe' "$PSScriptRoot/Test-M34Package.py" $package.Package|Out-Host
if($LASTEXITCODE){throw 'Package source provenance changed'}
$checks=@{
 'm34-regression-alsa.log'='PASS: M13';'m34-regression-audio.log'='PASS: M12';
 'm34-regression-drm.log'='PASS: virtual DRM/KMS Linux UAPI';'m34-regression-proc.log'='PASS: M26 cases All';
 'm34-regression-m27.log'='PASS: M27 cases All';'m34-regression-m27dynamic.log'='PASS: M27 actual musl';
 'm34-regression-external.log'='PASS M16: real Windows.Storage';'m34-regression-externalwrite.log'='PASS M17: Windows.Storage writes';
 'm34-regression-foot.log'='PASS: M26 interactive top';'m34-regression-m8.log'='PASS: M8 software TLS/FS';
 'm34-regression-parallel.log'='64 processes, 0 failures';'m34-components.log'='PASS: memory bounds, zero fill, allocation preservation, block persistence'
}
$regressions=@(foreach($name in ($checks.Keys|Sort-Object)){$path=Join-Path $v $name;if(!(Get-Content $path -Raw).Contains($checks[$name])){throw "Missing regression: $name"};[pscustomobject]@{Log=$path;Sha256=(Get-FileHash $path).Hash;Passed=$true}})
$alsa=Get-Content "$v/m13-all-validation.json" -Raw|ConvertFrom-Json
$audio=Get-Content "$v/m12-all-validation.json" -Raw|ConvertFrom-Json
$drm=Get-Content "$v/m18-kms-validation.json" -Raw|ConvertFrom-Json
foreach($report in @($alsa,$audio)){if(!$report.Passed -or !$report.Cases.Count -or @($report.Cases|Where-Object {!$_.Passed}).Count){throw 'Missing audio backend regression'};foreach($case in $report.Cases){if(!(Get-Content $case.Log -Raw).Contains($(if($case.Case -eq 'host-lifecycle'){'audio host bounded streams/reset/cleanup OK'}else{'SCRIPT status=0; exit=0;'}))){throw 'Missing audio client completion'}}}
if(!$drm.Passed -or !$drm.RealSharedLibdrm -or !$drm.GpuPixelReadback){throw 'Missing real libdrm and GPU regression'}
$foot=Get-Content "$v/m26-foot-validation.json" -Raw|ConvertFrom-Json
$m8=Get-Content "$v/m8-validation.json" -Raw|ConvertFrom-Json
if(!$foot.Passed -or !$foot.CheckpointActiveTop -or !$foot.QuitAndReap -or $m8.M6GpuReadbacks -ne 2 -or $m8.M6Phases.Count -ne 2){throw 'Missing desktop persistence/GPU/checkpoint validation'}
$build=Get-Content "$v/m34-package-build.log" -Raw
if(!$build.Contains('Linux-Xbox_1.0.0.0_x64_Debug.msix')-or $build -match '(?im)\berror\s+[A-Z]+\d+'){throw 'Missing successful Debug x64 build'}
[pscustomobject]@{
 Milestone='M34';Passed=$true;Native=$native;Dynamic=$dynamic;Scenarios=18;Regressions=$regressions;Alsa=$alsa;Audio=$audio;Drm=$drm;Foot=$foot;M6M7=$m8
 Package=$package;Signature=$signature;Configuration='Debug x64';BuildLog="$v/m34-package-build.log";BuildWarnings=@(if($build.Contains('PRI249')){'PRI249 license filename qualifiers; licenses retained and audited'})
 ExternalPackageDependencies=$audit.ExternalPackageDependencies;LocalRuntimeDlls=$audit.LocalPeDependencies;ProfiledElfs=$audit.ProfiledElfs
 BackendInventoryContract=(Get-Content "$project/Assets/LinuxKernel/backend-inventory.json" -Raw|ConvertFrom-Json)
 XboxHardwareExecuted=$false;AppContainerExecuted=$false;PackageInstalled=$false;CertificateImported=$false
}|ConvertTo-Json -Depth 12|Set-Content "$v/m34-summary.json"
Write-Output 'PASS: M34, 18 backend inventory scenarios, 12 regression groups and signed Debug x64 package; no installation.'
