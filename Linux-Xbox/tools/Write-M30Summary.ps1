#requires -Version 7.0
$ErrorActionPreference='Stop'
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'));$v=Join-Path $project 'validation';$dir=Join-Path $project 'AppPackages/M30';$moco=[IO.Path]::GetFullPath((Join-Path $project '../MoCoLinux'))
$native=Get-Content "$v/m30-ipc-validation.json" -Raw|ConvertFrom-Json
$dynamic=Get-Content "$v/m30-dynamic-All-validation.json" -Raw|ConvertFrom-Json
foreach($run in @($native,$dynamic)){
 if(!$run.Passed -or $run.Cases.Count -ne 6 -or @($run.Cases|Where-Object {!$_.Passed}).Count -or $run.ProbeSha256 -ne (Get-FileHash "$moco/.native-kernel/host/kernel_boot_probe.exe").Hash -or $run.FixtureSourceSha256 -ne (Get-FileHash "$moco/src/colinux/os/uwp/user/programs/m30_ipc_test.c").Hash -or $run.ElfSha256 -ne (Get-FileHash $run.ElfPath).Hash){throw 'Missing or stale M30 validation'}
 foreach($case in $run.Cases){$text=Get-Content $case.Log -Raw;if(!$text.Contains('M30 IPC PASS')-or !$text.Contains('SCRIPT status=0; exit=0;')-or $text.Contains('LKL HOST PANIC')){throw "Invalid case: $($case.Log)"}}
}
if($native.Dynamic -or !$dynamic.Dynamic){throw 'Both static and dynamic musl runs are required'}
$package=Get-Content "$dir/m30-package-validation.json" -Raw|ConvertFrom-Json
$signature=Get-Content "$dir/signature-validation.json" -Raw|ConvertFrom-Json
$audit=Get-Content "$dir/package-audit.json" -Raw|ConvertFrom-Json
if(!$package.Passed -or $package.NegativeCases -ne 9 -or $package.Sha256 -ne (Get-FileHash $package.Package).Hash -or $signature.Sha256 -ne $package.Sha256 -or !$signature.CmsSignatureValid -or !$signature.PayloadBlockHashesValid -or !$signature.SignedBlockmapDigestValid -or $audit.ExternalPackageDependencies -ne 0){throw 'Missing valid signed self-contained M30 package'}
& 'C:/msys64/ucrt64/bin/python.exe' "$PSScriptRoot/Test-M30Package.py" $package.Package|Out-Host
if($LASTEXITCODE){throw 'Package source provenance changed'}
$checks=@{
 'm30-regression-m29.log'='PASS: M29 cases All';'m30-regression-m29dynamic.log'='PASS: M29 cases All';
 'm30-regression-m28.log'='PASS: M28 cases All';'m30-regression-m28dynamic.log'='PASS: M28 cases All';
 'm30-regression-threads.log'='PASS: shared-VM Linux threads';'m30-regression-notifications.log'='PASS: M10 cross-signals';
 'm30-regression-m27.log'='PASS: M27 cases All';'m30-regression-m27dynamic.log'='PASS: M27 actual musl';
 'm30-regression-foot.log'='PASS: M26 interactive top';'m30-regression-m8.log'='PASS: M8 software TLS/FS';
 'm30-regression-parallel.log'='64 processes, 0 failures';'m30-components.log'='PASS: memory bounds, zero fill, allocation preservation, block persistence'
}
$regressions=@(foreach($name in ($checks.Keys|Sort-Object)){$path=Join-Path $v $name;if(!(Get-Content $path -Raw).Contains($checks[$name])){throw "Missing regression: $name"};[pscustomobject]@{Log=$path;Sha256=(Get-FileHash $path).Hash;Passed=$true}})
$foot=Get-Content "$v/m26-foot-validation.json" -Raw|ConvertFrom-Json
$m8=Get-Content "$v/m8-validation.json" -Raw|ConvertFrom-Json
if(!$foot.Passed -or !$foot.CheckpointActiveTop -or !$foot.QuitAndReap -or $m8.M6GpuReadbacks -ne 2 -or $m8.M6Phases.Count -ne 2){throw 'Missing desktop persistence/GPU/checkpoint validation'}
$patch=Get-Content "$v/m30-kernel-idempotence.json" -Raw|ConvertFrom-Json
if(!$patch.Passed -or $patch.NamespaceSha256 -ne (Get-FileHash "$moco/.native-kernel/lkl-source/ipc/namespace.c").Hash -or $patch.MqueueSha256 -ne (Get-FileHash "$moco/.native-kernel/lkl-source/ipc/mqueue.c").Hash -or $patch.DispatcherSha256 -ne (Get-FileHash "$moco/.native-kernel/lkl-source/arch/lkl/kernel/syscalls.c").Hash){throw 'Missing kernel patch idempotence/provenance'}
$build=Get-Content "$v/m30-package-build.log" -Raw
if(!$build.Contains('Linux-Xbox_1.0.0.0_x64_Debug.msix')-or $build -match '(?im)\berror\s+[A-Z]+\d+'){throw 'Missing successful Debug x64 build'}
[pscustomobject]@{
 Milestone='M30';Passed=$true;Native=$native;Dynamic=$dynamic;Scenarios=12;Regressions=$regressions;Foot=$foot;M6M7=$m8;KernelPatch=$patch
 Package=$package;Signature=$signature;Configuration='Debug x64';BuildLog="$v/m30-package-build.log";BuildWarnings=@(if($build.Contains('PRI249')){'PRI249 license filename qualifiers; licenses retained and audited'})
 ExternalPackageDependencies=$audit.ExternalPackageDependencies;LocalRuntimeDlls=$audit.LocalPeDependencies;ProfiledElfs=$audit.ProfiledElfs
 IpcContract=(Get-Content "$project/Assets/LinuxKernel/ipc-namespaces.json" -Raw|ConvertFrom-Json)
 XboxHardwareExecuted=$false;AppContainerExecuted=$false;PackageInstalled=$false;CertificateImported=$false
 Limits=@('native API exposes only CLONE_NEWIPC; no user/PID/network/mount namespace creation','canonical absolute IPC namespace paths only; no namespace directory listing added','existing multithread fork/exec restrictions remain; one callback collector thread per notifying process','callback workers internally joinable and automatically collected; general pthread_detach unchanged','existing cooperative task, descriptor, queue and memory limits','kernel diagnostic proc tables retain LKL task PIDs','physical Xbox acceptance pending')
}|ConvertTo-Json -Depth 12|Set-Content "$v/m30-summary.json"
Write-Output 'PASS: M30 IPC, 12 static/dynamic musl namespace/callback scenarios, regressions and signed Debug x64 package; no installation.'
