#requires -Version 7.0
$ErrorActionPreference='Stop'
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'));$v=Join-Path $project 'validation';$dir=Join-Path $project 'AppPackages/M27'
$native=Get-Content "$v/m27-proc-validation.json" -Raw|ConvertFrom-Json
$dynamic=Get-Content "$v/m27-dynamic-validation.json" -Raw|ConvertFrom-Json
$foot=Get-Content "$v/m26-foot-validation.json" -Raw|ConvertFrom-Json
$patch=Get-Content "$v/m27-kernel-idempotence.json" -Raw|ConvertFrom-Json
$package=Get-Content "$dir/m27-package-validation.json" -Raw|ConvertFrom-Json
$signature=Get-Content "$dir/signature-validation.json" -Raw|ConvertFrom-Json
$audit=Get-Content "$dir/package-audit.json" -Raw|ConvertFrom-Json
if(!$native.Passed -or $native.Cases.Count -ne 2 -or !$dynamic.Passed -or !$patch.Passed -or $native.ElfSha256 -ne (Get-FileHash "$project/Assets/LinuxUserspace/busybox.elf").Hash){throw 'Missing or stale M27 validation'}
if(!$foot.Passed -or !$foot.CheckpointActiveTop -or !$foot.QuitAndReap){throw 'Missing interactive desktop validation'}
if(!$package.Passed -or $package.Sha256 -ne (Get-FileHash $package.Package).Hash -or $signature.Sha256 -ne $package.Sha256 -or !$signature.CmsSignatureValid -or !$signature.PayloadBlockHashesValid -or $audit.ExternalPackageDependencies -ne 0){throw 'Missing valid self-contained signed package'}
$checks=@{
 'm27-regression-m26.log'='PASS: M26 cases All';'m27-regression-m25.log'='PASS: M25 BusyBox';
 'm27-regression-foot.log'='PASS: M26 interactive top';'m27-regression-threads.log'='PASS: shared-VM Linux threads';
 'm27-regression-usb.log'='PASS M17:';'m27-regression-m8.log'='PASS: M8 software TLS/FS';
 'm27-regression-parallel.log'='64 processes, 0 failures';'m27-regression-mappings.log'='PASS: file-backed mappings';
 'm27-regression-descriptors.log'='PASS: host-only descriptor'
}
$regressions=@(foreach($name in ($checks.Keys|Sort-Object)){$path=Join-Path $v $name;if(!(Get-Content $path -Raw).Contains($checks[$name])){throw "Missing regression: $name"};[pscustomobject]@{Log=$path;Sha256=(Get-FileHash $path).Hash;Passed=$true}})
[pscustomobject]@{
 Milestone='M27';Passed=$true;Native=$native;Dynamic=$dynamic;Foot=$foot;KernelPatch=$patch;Regressions=$regressions;Package=$package;Signature=$signature
 Configuration='Debug x64';BuildLog="$v/m27-package-build.log";KernelBuildLog="$v/m27-kernel-build.log";ExternalPackageDependencies=$audit.ExternalPackageDependencies;LocalRuntimeDlls=$audit.LocalPeDependencies;ProfiledElfs=$audit.ProfiledElfs
 XboxHardwareExecuted=$false;AppContainerExecuted=$false;PackageInstalled=$false;CertificateImported=$false
 Limits=@('CPU is executor worker time including synchronous syscall emulation; no user/kernel split','peak RSS is logical guest backing/presence, not Windows physical working set','faults, physical block I/O and involuntary context switch counters unavailable','proc magic opens do not support O_CREAT/O_EXCL/O_TRUNC or synthetic host/anon handles','full statx magic-link semantics, smaps, ptrace and chroot not implemented','buffered FUSE inode page cache is shared by concurrent opens','physical Xbox acceptance pending')
}|ConvertTo-Json -Depth 10|Set-Content "$v/m27-summary.json"
Write-Output 'PASS: M27 descriptors/maps/accounting, dynamic ELF anchors, desktop/regressions and signed Debug x64 package; no installation.'
