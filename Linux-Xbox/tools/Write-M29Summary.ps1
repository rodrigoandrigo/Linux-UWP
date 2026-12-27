#requires -Version 7.0
$ErrorActionPreference='Stop'
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'));$v=Join-Path $project 'validation';$dir=Join-Path $project 'AppPackages/M29';$moco=[IO.Path]::GetFullPath((Join-Path $project '../MoCoLinux'))
$native=Get-Content "$v/m29-ipc-validation.json" -Raw|ConvertFrom-Json
$dynamic=Get-Content "$v/m29-dynamic-All-validation.json" -Raw|ConvertFrom-Json
foreach($run in @($native,$dynamic)){
 if(!$run.Passed -or $run.Cases.Count -ne 6 -or @($run.Cases|Where-Object {!$_.Passed}).Count -or $run.ProbeSha256 -ne (Get-FileHash "$moco/.native-kernel/host/kernel_boot_probe.exe").Hash -or $run.FixtureSourceSha256 -ne (Get-FileHash "$moco/src/colinux/os/uwp/user/programs/m29_ipc_test.c").Hash -or $run.ElfSha256 -ne (Get-FileHash $run.ElfPath).Hash){throw 'Missing or stale M29 validation'}
 foreach($case in $run.Cases){$text=Get-Content $case.Log -Raw;if(!$text.Contains('M29 IPC PASS')-or !$text.Contains('SCRIPT status=0; exit=0;')-or $text.Contains('LKL HOST PANIC')){throw "Invalid case: $($case.Log)"}}
}
if($native.Dynamic -or !$dynamic.Dynamic){throw 'Both static and dynamic musl runs are required'}
$package=Get-Content "$dir/m29-package-validation.json" -Raw|ConvertFrom-Json
$signature=Get-Content "$dir/signature-validation.json" -Raw|ConvertFrom-Json
$audit=Get-Content "$dir/package-audit.json" -Raw|ConvertFrom-Json
if(!$package.Passed -or $package.NegativeCases -ne 9 -or $package.Sha256 -ne (Get-FileHash $package.Package).Hash -or $signature.Sha256 -ne $package.Sha256 -or !$signature.CmsSignatureValid -or !$signature.PayloadBlockHashesValid -or !$signature.SignedBlockmapDigestValid -or $audit.ExternalPackageDependencies -ne 0){throw 'Missing valid signed self-contained M29 package'}
& 'C:/msys64/ucrt64/bin/python.exe' "$PSScriptRoot/Test-M29Package.py" $package.Package|Out-Host
if($LASTEXITCODE){throw 'Package source provenance changed'}
$checks=@{
 'm29-regression-m28.log'='PASS: M28 cases All';'m29-regression-m28dynamic.log'='PASS: M28 cases All';
 'm29-regression-cross.log'='PASS: native cross-process signals';'m29-regression-interrupt.log'='PASS: native EINTR';
 'm29-regression-threads.log'='PASS: shared-VM Linux threads';'m29-regression-notifications.log'='PASS: M10 cross-signals';
 'm29-regression-m27.log'='PASS: M27 cases All';'m29-regression-m27dynamic.log'='PASS: M27 actual musl';
 'm29-regression-foot.log'='PASS: M26 interactive top';'m29-regression-m8.log'='PASS: M8 software TLS/FS';
 'm29-regression-parallel.log'='64 processes, 0 failures';'m29-components.log'='PASS: memory bounds, zero fill, allocation preservation, block persistence'
}
$regressions=@(foreach($name in ($checks.Keys|Sort-Object)){$path=Join-Path $v $name;if(!(Get-Content $path -Raw).Contains($checks[$name])){throw "Missing regression: $name"};[pscustomobject]@{Log=$path;Sha256=(Get-FileHash $path).Hash;Passed=$true}})
$foot=Get-Content "$v/m26-foot-validation.json" -Raw|ConvertFrom-Json
$m8=Get-Content "$v/m8-validation.json" -Raw|ConvertFrom-Json
if(!$foot.Passed -or !$foot.CheckpointActiveTop -or !$foot.QuitAndReap -or $m8.M6GpuReadbacks -ne 2 -or $m8.M6Phases.Count -ne 2){throw 'Missing desktop persistence/GPU/checkpoint validation'}
$patch=Get-Content "$v/m29-kernel-idempotence.json" -Raw|ConvertFrom-Json
if(!$patch.Passed -or $patch.ShmSha256 -ne (Get-FileHash "$moco/.native-kernel/lkl-source/ipc/shm.c").Hash -or $patch.DispatcherSha256 -ne (Get-FileHash "$moco/.native-kernel/lkl-source/arch/lkl/kernel/syscalls.c").Hash){throw 'Missing kernel patch idempotence/provenance'}
$build=Get-Content "$v/m29-package-build.log" -Raw
if(!$build.Contains('Linux-Xbox_1.0.0.0_x64_Debug.msix')-or $build -match '(?im)\berror\s+[A-Z]+\d+'){throw 'Missing successful Debug x64 build'}
[pscustomobject]@{
 Milestone='M29';Passed=$true;Native=$native;Dynamic=$dynamic;Scenarios=12;Regressions=$regressions;Foot=$foot;M6M7=$m8;KernelPatch=$patch
 Package=$package;Signature=$signature;Configuration='Debug x64';BuildLog="$v/m29-package-build.log";BuildWarnings=@(if($build.Contains('PRI249')){'PRI249 license filename qualifiers; licenses retained and audited'})
 ExternalPackageDependencies=$audit.ExternalPackageDependencies;LocalRuntimeDlls=$audit.LocalPeDependencies;ProfiledElfs=$audit.ProfiledElfs
 IpcContract=(Get-Content "$project/Assets/LinuxKernel/native-ipc.json" -Raw|ConvertFrom-Json)
 XboxHardwareExecuted=$false;AppContainerExecuted=$false;PackageInstalled=$false;CertificateImported=$false
 Limits=@('cooperative IPC waits and existing task/memory limits','one IPC namespace per LKL boot; no arbitrary credentials','128 SHM attachments per VM, 64 MiB per segment subject to available memory','no SHM_EXEC/SHM_REMAP, MSG_COPY or extended IPC_INFO enumeration','SIGEV_THREAD notification unsupported','control APIs use native PIDs; kernel diagnostic proc tables retain host task IDs','physical Xbox acceptance pending')
}|ConvertTo-Json -Depth 12|Set-Content "$v/m29-summary.json"
Write-Output 'PASS: M29 IPC, 12 static/dynamic musl scenarios, regressions and signed Debug x64 package; no installation.'
