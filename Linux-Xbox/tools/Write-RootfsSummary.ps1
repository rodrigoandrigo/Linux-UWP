#requires -Version 7.0
$ErrorActionPreference='Stop'
$p=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'));$v="$p/validation";$d="$p/AppPackages/M38"
$hash=(Get-FileHash "$p/../MoCoLinux/.native-kernel/host/kernel_boot_probe.exe").Hash
$seed=(Get-FileHash "$p/Assets/LinuxRootfs/LinuxRootfsSeed.img").Hash
$accept=@();foreach($software in @($false,$true)){$r=Get-Content "$v/rootfs-$software-acceptance.json" -Raw|ConvertFrom-Json;if(!$r.Passed -or $r.ProbeSha256 -ne $hash -or $r.SeedSha256 -ne $seed){throw 'Stale or failed rootfs acceptance'};$accept+=$r}
$desktop=Get-Content "$v/rootfs-desktop-True.json" -Raw|ConvertFrom-Json;if(!$desktop.Passed -or $desktop.ProbeSha256 -ne $hash){throw 'Missing current rootfs desktop acceptance'}
$negative=Get-Content "$v/rootfs-negatives.json" -Raw|ConvertFrom-Json;if(!$negative.Passed -or $negative.ProbeSha256 -ne $hash -or $negative.NegativeCases -ne 10){throw 'Missing import rejection tests'}
$checks=@{'rootfs-seed-check.log'='PASS: independent Minix seed';'rootfs-m31.log'='PASS: M31 cases All';'rootfs-m31-dynamic.log'='PASS: M31 cases All';'rootfs-threads.log'='PASS: shared-VM Linux threads';'rootfs-m30.log'='PASS: M30 cases All';'rootfs-preemption.log'='PASS: timed Linux preemption';'rootfs-preemption-dynamic.log'='PASS: timed Linux preemption';'rootfs-network.log'='PASS: M11 pins';'rootfs-m7.log'='PASS: M7 shared controller';'rootfs-lkl.log'='64 processes, 0 failures';'rootfs-storage.log'='PASS: M14 ntfs3 readonly'}
foreach($key in $checks.Keys){if(!(Get-Content "$v/$key" -Raw).Contains($checks[$key])){throw "Missing $key"}}
$storage=Get-Content "$v/m14-all-validation.json" -Raw|ConvertFrom-Json;if(!$storage.Passed){throw 'Storage regression failed'}
& C:/msys64/ucrt64/bin/python.exe -X utf8 "$PSScriptRoot/Test-RootfsPackage.py" "$d/Linux-Xbox_M38_1.0.0.0_x64_Debug.msix"|Out-Host
if($LASTEXITCODE){throw 'Rootfs package validation failed'}
$s=Get-Content "$d/signature-validation.json" -Raw|ConvertFrom-Json;$pkg=Get-Content "$d/rootfs-package-validation.json" -Raw|ConvertFrom-Json;$a=Get-Content "$d/package-audit.json" -Raw|ConvertFrom-Json
if(!$s.CmsSignatureValid -or !$s.SignedBlockmapDigestValid -or !$s.PayloadBlockHashesValid -or $s.Sha256 -ne $pkg.Sha256 -or $a.ExternalPackageDependencies -or $a.LocalPeDependencies.Count -ne 6){throw 'Invalid signature/dependencies'}
[pscustomobject]@{Milestone='M38';Passed=$true;Distribution='Alpine Linux 3.25.1';NativeX64=$true;SameLkl=$true;MachineEmulation=$false;RootfsAcceptance=$accept;Desktop=$desktop;ImportNegatives=$negative;Checks=$checks;SeedSha256=$seed;ProbeSha256=$hash;Configuration='Debug x64';Package=$pkg;Signature=$s;LocalRuntimeDlls=$a.LocalPeDependencies;PackageInstalled=$false;CertificateImported=$false;XboxHardwareExecuted=$false;AppContainerExecuted=$false;Limits=@('validated Alpine/musl profile; arbitrary glibc distributions not declared','active loader is the existing ported musl; original vendor loader retained','fork-backed vfork waits for exec/exit without shared user memory','existing native ABI and syscall limits remain')}|ConvertTo-Json -Depth 9|Set-Content "$v/rootfs-summary.json"
'PASS: native distribution rootfs, root/home persistence, desktop, regressions and signed Debug x64 package; no installation.'
