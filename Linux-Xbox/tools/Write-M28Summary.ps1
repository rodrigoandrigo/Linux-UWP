#requires -Version 7.0
$ErrorActionPreference='Stop'
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'));$v=Join-Path $project 'validation';$dir=Join-Path $project 'AppPackages/M28';$moco=[IO.Path]::GetFullPath((Join-Path $project '../MoCoLinux'))
$native=Get-Content "$v/m28-signals-validation.json" -Raw|ConvertFrom-Json
$dynamic=Get-Content "$v/m28-dynamic-All-validation.json" -Raw|ConvertFrom-Json
foreach($run in @($native,$dynamic)){
 if(!$run.Passed -or $run.Cases.Count -ne 6 -or @($run.Cases|Where-Object {!$_.Passed}).Count -or $run.ProbeSha256 -ne (Get-FileHash "$moco/.native-kernel/host/kernel_boot_probe.exe").Hash -or $run.FixtureSourceSha256 -ne (Get-FileHash "$moco/src/colinux/os/uwp/user/programs/m28_signal_test.c").Hash -or $run.ElfSha256 -ne (Get-FileHash $run.ElfPath).Hash){throw 'Missing or stale M28 validation'}
 foreach($case in $run.Cases){$text=Get-Content $case.Log -Raw;if(!$text.Contains('M28 SIGNALS PASS')-or !$text.Contains('SCRIPT status=0; exit=0;')-or $text.Contains('LKL HOST PANIC')){throw "Invalid case: $($case.Log)"}}
}
if($native.Dynamic -or !$dynamic.Dynamic){throw 'Both static and dynamic musl runs are required'}
$package=Get-Content "$dir/m28-package-validation.json" -Raw|ConvertFrom-Json
$signature=Get-Content "$dir/signature-validation.json" -Raw|ConvertFrom-Json
$audit=Get-Content "$dir/package-audit.json" -Raw|ConvertFrom-Json
if(!$package.Passed -or $package.NegativeCases -ne 9 -or $package.Sha256 -ne (Get-FileHash $package.Package).Hash -or $signature.Sha256 -ne $package.Sha256 -or !$signature.CmsSignatureValid -or !$signature.PayloadBlockHashesValid -or !$signature.SignedBlockmapDigestValid -or $audit.ExternalPackageDependencies -ne 0){throw 'Missing valid signed self-contained M28 package'}
& 'C:/msys64/ucrt64/bin/python.exe' "$PSScriptRoot/Test-M28Package.py" $package.Package|Out-Host
if($LASTEXITCODE){throw 'Package source provenance changed'}
$checks=@{
 'm28-regression-Signals.log'='PASS: native signal handlers';'m28-regression-CrossSignals.log'='PASS: native cross-process signals';
 'm28-regression-SignalInterrupt.log'='PASS: native EINTR';'m28-regression-SignalPollMask.log'='PASS: native atomic poll signal masks';
 'm28-regression-SignalSuspend.log'='PASS: native sigsuspend';'m28-regression-Timers.log'='PASS: cooperative Linux timers';
 'm28-regression-threads.log'='PASS: shared-VM Linux threads';'m28-regression-notifications.log'='PASS: M10 cross-signals';
 'm28-regression-m27.log'='PASS: M27 cases All';'m28-regression-m27dynamic.log'='PASS: M27 actual musl';
 'm28-regression-foot.log'='PASS: M26 interactive top';'m28-regression-m8.log'='PASS: M8 software TLS/FS';
 'm28-regression-parallel.log'='64 processes, 0 failures';'m28-components.log'='PASS: memory bounds, zero fill, allocation preservation, block persistence'
}
$regressions=@(foreach($name in ($checks.Keys|Sort-Object)){$path=Join-Path $v $name;if(!(Get-Content $path -Raw).Contains($checks[$name])){throw "Missing regression: $name"};[pscustomobject]@{Log=$path;Sha256=(Get-FileHash $path).Hash;Passed=$true}})
$foot=Get-Content "$v/m26-foot-validation.json" -Raw|ConvertFrom-Json
$m8=Get-Content "$v/m8-validation.json" -Raw|ConvertFrom-Json
if(!$foot.Passed -or !$foot.CheckpointActiveTop -or !$foot.QuitAndReap -or $m8.M6GpuReadbacks -ne 2 -or $m8.M6Phases.Count -ne 2){throw 'Missing desktop persistence/GPU/checkpoint validation'}
$build=Get-Content "$v/m28-package-build.log" -Raw
if(!$build.Contains('Linux-Xbox_1.0.0.0_x64_Debug.msix')-or $build -match '(?im)\berror\s+[A-Z]+\d+'){throw 'Missing successful Debug x64 build'}
[pscustomobject]@{
 Milestone='M28';Passed=$true;Native=$native;Dynamic=$dynamic;Scenarios=12;Regressions=$regressions;Foot=$foot;M6M7=$m8
 Package=$package;Signature=$signature;Configuration='Debug x64';BuildLog="$v/m28-package-build.log";BuildWarnings=@('existing PRI249 license filename qualifiers 1-FTL and 1-GPLV2; licenses retained and audited')
 ExternalPackageDependencies=$audit.ExternalPackageDependencies;LocalRuntimeDlls=$audit.LocalPeDependencies;ProfiledElfs=$audit.ProfiledElfs
 RuntimeContract=(Get-Content "$project/Assets/LinuxKernel/native-signals.json" -Raw|ConvertFrom-Json)
 XboxHardwareExecuted=$false;AppContainerExecuted=$false;PackageInstalled=$false;CertificateImported=$false
 Limits=@('cooperative delivery, no asynchronous instruction preemption','256 queued real-time signals per process, 16 nested handlers','16 KiB alternate stack minimum via AT_MINSIGSTKSZ; musl adds working margin','legacy 512-byte FP/SSE context, no complete AVX XSAVE','no arbitrary unregistered ucontext stack switch, ptrace or core dumps','physical Xbox acceptance pending')
}|ConvertTo-Json -Depth 12|Set-Content "$v/m28-summary.json"
Write-Output 'PASS: M28 signals, 12 static/dynamic musl scenarios, regressions and signed Debug x64 package; no installation.'
