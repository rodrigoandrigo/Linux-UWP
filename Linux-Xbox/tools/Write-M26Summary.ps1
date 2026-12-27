#requires -Version 7.0
$ErrorActionPreference='Stop'
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'));$v=Join-Path $project 'validation';$dir=Join-Path $project 'AppPackages/M26'
$proc=Get-Content "$v/m26-proc-validation.json" -Raw|ConvertFrom-Json
$foot=Get-Content "$v/m26-foot-validation.json" -Raw|ConvertFrom-Json
$jobs=Get-Content "$v/m25-foot-validation.json" -Raw|ConvertFrom-Json
$package=Get-Content "$dir/m26-package-validation.json" -Raw|ConvertFrom-Json
$signature=Get-Content "$dir/signature-validation.json" -Raw|ConvertFrom-Json
$audit=Get-Content "$dir/package-audit.json" -Raw|ConvertFrom-Json
if(!$proc.Passed -or $proc.Cases.Count -ne 2 -or $proc.ElfSha256 -ne (Get-FileHash "$project/Assets/LinuxUserspace/busybox.elf").Hash){throw 'Missing or stale /proc ps/top acceptance'}
if(!$foot.Passed -or !$foot.CheckpointActiveTop -or !$foot.QuitAndReap -or !$foot.Resize -or !$jobs.Passed){throw 'Missing terminal acceptance'}
if(!$package.Passed -or $package.Sha256 -ne (Get-FileHash $package.Package).Hash -or $signature.Sha256 -ne $package.Sha256 -or !$signature.CmsSignatureValid -or !$signature.PayloadBlockHashesValid -or $audit.ExternalPackageDependencies -ne 0){throw 'Missing signed dependency-complete package'}
$checks=@{
 'm26-regression-m25.log'='PASS: M25 BusyBox';'m26-regression-m25-foot.log'='PASS: M25 real Foot/ash';
 'm26-regression-usb.log'='PASS M17:';'m26-regression-m8.log'='PASS: M8 software TLS/FS';
 'm26-regression-threads.log'='PASS: shared-VM Linux threads';'m26-regression-signals.log'='PASS: native cross-process signals';
 'm26-regression-parallel.log'='64 processes, 0 failures';'m26-inventory.log'='47 applets'
}
$regressions=@(foreach($name in ($checks.Keys|Sort-Object)){$path=Join-Path $v $name;if(!(Get-Content $path -Raw).Contains($checks[$name])){throw "Missing regression: $name"};[pscustomobject]@{Log=$path;Sha256=(Get-FileHash $path).Hash;Passed=$true}})
[pscustomobject]@{
 Milestone='M26';Passed=$true;NativeProc=$proc;Foot=$foot;Regressions=$regressions;Package=$package;Signature=$signature
 Configuration='Debug x64';BuildLog="$v/m26-package-build.log";ExternalPackageDependencies=$audit.ExternalPackageDependencies;LocalRuntimeDlls=$audit.LocalPeDependencies;ProfiledElfs=$audit.ProfiledElfs
 XboxHardwareExecuted=$false;AppContainerExecuted=$false;PackageInstalled=$false;CertificateImported=$false
 Limits=@('native process view, not full Linux procfs','CPU is executor worker time including synchronous syscall emulation, without guest kernel/user separation','RSS is logical backed guest pages, not Windows working set; MemTotal is the 512 MiB snapshot budget','fd/fdinfo, cwd/root magic links, maps/smaps and sysctl remain unsupported','buffered FUSE inode page cache is shared by concurrent opens','physical Xbox acceptance pending')
}|ConvertTo-Json -Depth 10|Set-Content "$v/m26-summary.json"
Write-Output 'PASS: M26 native /proc, ps/top, Foot lifecycle and regressions, signed self-contained Debug x64 package; no installation.'
