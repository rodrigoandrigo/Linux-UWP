#requires -Version 7.0
$ErrorActionPreference='Stop'
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'));$v=Join-Path $project 'validation';$dir=Join-Path $project 'AppPackages/M33';$moco=[IO.Path]::GetFullPath((Join-Path $project '../MoCoLinux'))
$native=Get-Content "$v/m33-process-validation.json" -Raw|ConvertFrom-Json
$dynamic=Get-Content "$v/m33-dynamic-All-validation.json" -Raw|ConvertFrom-Json
foreach($run in @($native,$dynamic)){
 if(!$run.Passed -or $run.Cases.Count -ne 85 -or @($run.Cases|Where-Object {!$_.Passed}).Count -or $run.ProbeSha256 -ne (Get-FileHash "$moco/.native-kernel/host/kernel_boot_probe.exe").Hash -or $run.FixtureSourceSha256 -ne (Get-FileHash "$moco/src/colinux/os/uwp/user/programs/m33_waitall_test.c").Hash -or $run.StaticMuslSha256 -ne (Get-FileHash "$moco/.native-kernel/musl-native/lib/libc.a").Hash -or $run.SharedMuslSha256 -ne (Get-FileHash "$moco/.native-kernel/musl-shared/lib/libc.so").Hash -or $run.ElfSha256 -ne (Get-FileHash $run.ElfPath).Hash){throw 'Missing or stale M33 validation'}
 foreach($case in $run.Cases){$text=Get-Content $case.Log -Raw;if(!$text.Contains('M33 WAITALL PASS')-or !$text.Contains('SCRIPT status=0; exit=0;')-or $text.Contains('LKL HOST PANIC')){throw "Invalid case: $($case.Log)"}}
}
if($native.Dynamic -or !$dynamic.Dynamic){throw 'Both static and dynamic musl runs are required'}
$package=Get-Content "$dir/m33-package-validation.json" -Raw|ConvertFrom-Json
$signature=Get-Content "$dir/signature-validation.json" -Raw|ConvertFrom-Json
$audit=Get-Content "$dir/package-audit.json" -Raw|ConvertFrom-Json
if(!$package.Passed -or $package.NegativeCases -ne 9 -or $package.Sha256 -ne (Get-FileHash $package.Package).Hash -or $signature.Sha256 -ne $package.Sha256 -or !$signature.CmsSignatureValid -or !$signature.PayloadBlockHashesValid -or !$signature.SignedBlockmapDigestValid -or $audit.ExternalPackageDependencies -ne 0){throw 'Missing valid signed self-contained M33 package'}
& 'C:/msys64/ucrt64/bin/python.exe' "$PSScriptRoot/Test-M33Package.py" $package.Package|Out-Host
if($LASTEXITCODE){throw 'Package source provenance changed'}
$checks=@{
 'm33-regression-m32.log'='PASS: M32 cases All';'m33-regression-m32dynamic.log'='PASS: M32 cases All';
 'm33-regression-pty.log'='PASS: native Linux PTYs in CLI.';'m33-regression-interrupt.log'='PASS: native EINTR, SA_RESTART and remaining times in CLI.';
 'm33-regression-m31.log'='PASS: M31 cases All';'m33-regression-m31dynamic.log'='PASS: M31 cases All';
 'm33-regression-m28.log'='PASS: M28 cases All';'m33-regression-notifications.log'='PASS: M10 cross-signals';
 'm33-regression-network.log'='PASS: M11 pins';'m33-regression-threads.log'='PASS: shared-VM Linux threads';
 'm33-regression-foot.log'='PASS: M26 interactive top';'m33-regression-m8.log'='PASS: M8 software TLS/FS';
 'm33-regression-parallel.log'='64 processes, 0 failures';'m33-components.log'='PASS: memory bounds, zero fill, allocation preservation, block persistence'
}
$regressions=@(foreach($name in ($checks.Keys|Sort-Object)){$path=Join-Path $v $name;if(!(Get-Content $path -Raw).Contains($checks[$name])){throw "Missing regression: $name"};[pscustomobject]@{Log=$path;Sha256=(Get-FileHash $path).Hash;Passed=$true}})
$foot=Get-Content "$v/m26-foot-validation.json" -Raw|ConvertFrom-Json
$m8=Get-Content "$v/m8-validation.json" -Raw|ConvertFrom-Json
if(!$foot.Passed -or !$foot.CheckpointActiveTop -or !$foot.QuitAndReap -or $m8.M6GpuReadbacks -ne 2 -or $m8.M6Phases.Count -ne 2){throw 'Missing desktop persistence/GPU/checkpoint validation'}
$build=Get-Content "$v/m33-package-build.log" -Raw
if(!$build.Contains('Linux-Xbox_1.0.0.0_x64_Debug.msix')-or $build -match '(?im)\berror\s+[A-Z]+\d+'){throw 'Missing successful Debug x64 build'}
[pscustomobject]@{
 Milestone='M33';Passed=$true;Native=$native;Dynamic=$dynamic;Scenarios=170;Regressions=$regressions;Foot=$foot;M6M7=$m8
 Package=$package;Signature=$signature;Configuration='Debug x64';BuildLog="$v/m33-package-build.log";BuildWarnings=@(if($build.Contains('PRI249')){'PRI249 license filename qualifiers; licenses retained and audited'})
 ExternalPackageDependencies=$audit.ExternalPackageDependencies;LocalRuntimeDlls=$audit.LocalPeDependencies;ProfiledElfs=$audit.ProfiledElfs
 ReceiveWaitAllContract=(Get-Content "$project/Assets/LinuxKernel/receive-waitall.json" -Raw|ConvertFrom-Json)
 XboxHardwareExecuted=$false;AppContainerExecuted=$false;PackageInstalled=$false;CertificateImported=$false
}|ConvertTo-Json -Depth 12|Set-Content "$v/m33-summary.json"
Write-Output 'PASS: M33, 170 static/dynamic musl WAITALL scenarios, 14 regression groups and signed Debug x64 package; no installation.'
