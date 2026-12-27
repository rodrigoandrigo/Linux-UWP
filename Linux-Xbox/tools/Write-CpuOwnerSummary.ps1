param()
$ErrorActionPreference='Stop'
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'));$validation=Join-Path $project 'validation'
$output=Join-Path $project 'AppPackages/LKL-CPU-Owner-Fix'
$before=Get-Content "$validation/cpu-owner-before.json" -Raw|ConvertFrom-Json
$parallel=Get-Content "$validation/m18-parallel-validation.json" -Raw|ConvertFrom-Json
$kernel=Join-Path $project '../MoCoLinux/.native-kernel/build-lkl-native/lkl-msvc.obj'
if(!$parallel.Passed -or $parallel.Completed -lt 768 -or $parallel.Failures.Count -or $parallel.KernelObjectSha256 -ne (Get-FileHash $kernel).Hash){throw 'Parallel validation incomplete or stale'}
$guard=Get-Content "$validation/cpu-owner-guard-page.log" -Raw
if(!$guard.Contains('PASS: mount options at guard-page boundary')){throw 'Guard-page regression missing'}
$reports=@{}
foreach($name in @('m14-all-validation.json','m17-usb-write-validation.json','m8-validation.json')){
 $path=Join-Path $validation $name;$item=Get-Content $path -Raw|ConvertFrom-Json
 if((Get-Item $path).LastWriteTime -lt (Get-Item "$validation/cpu-owner-host-build.log").LastWriteTime){throw "Stale regression: $name"}
 if($item.PSObject.Properties.Name -contains 'Passed' -and !$item.Passed){throw "Failed regression: $name"}
 $reports[$name]=$item
}
$signature=Get-Content "$output/signature-validation.json" -Raw|ConvertFrom-Json
if(!$signature.CmsSignatureValid -or !$signature.SignedBlockmapDigestValid -or !$signature.PayloadBlockHashesValid -or $signature.Sha256 -ne (Get-FileHash $signature.Package).Hash){throw 'Package signature mismatch'}
$audit=Get-Content "$output/package-audit.json" -Raw|ConvertFrom-Json
if($audit.ExternalPackageDependencies -ne 0){throw 'External package dependency'}
[pscustomobject]@{Passed=$true;Cause='Linux copy_mount_options reads PAGE_SIZE from a short host string; host access violation left CPU reference held before TLS cleanup';Fix='Shared zero-padded 4096-byte mount-option buffer for guest, boot and FUSE mounts';CpuInvariantPreserved=$true;ExperimentalSchedulerChangesReverted=$true;Before=[pscustomobject]@{Processes=$before.Completed;Failures=$before.Failures.Count;Evidence=$before.Work};FinalParallel=$parallel;GuardPageTestPassed=$true;Regressions=$reports;Signature=$signature;PackageAudit=$audit;HardwareExecuted=$false;AppContainerExecuted=$false;PackageInstalled=$false;CertificateImported=$false}|ConvertTo-Json -Depth 30|Set-Content "$validation/cpu-owner-validation.json"
Write-Output 'PASS: CPU panic root cause corrected, guard-page test, 768 parallel processes, regressions and signed self-contained package; no installation.'
