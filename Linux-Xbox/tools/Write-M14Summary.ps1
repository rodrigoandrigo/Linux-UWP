#requires -Version 7.0
param([string]$PackagePath)
$ErrorActionPreference='Stop'
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'));$validation=Join-Path $project 'validation'
if(!$PackagePath){$PackagePath=Join-Path $project 'AppPackages/M14/Linux-Xbox_M14_1.0.0.0_x64_Debug.msix'}
$PackagePath=[IO.Path]::GetFullPath($PackagePath);$folder=Split-Path $PackagePath
function Report($name){Get-Content (Join-Path $validation $name) -Raw|ConvertFrom-Json}
$filesystems=Report 'm14-all-validation.json';$alsa=Report 'm13-all-validation.json';$oss=Report 'm12-all-validation.json';$notifications=Report 'm10-all-validation.json';$network=Report 'm11-all-validation.json';$m8=Report 'm8-validation.json';$functional=@(Report 'm9-4-all-validation.json');$recovery=Report 'm9-5-validation.json'
foreach($r in @($filesystems,$alsa,$oss,$notifications,$network)){if(!$r.Passed -or @($r.Cases|Where-Object {!$_.Passed}).Count){throw 'Filesystem/component regression incomplete'}}
if($filesystems.Cases.Count -ne 22 -or $filesystems.Negatives.Count -ne 5 -or @($filesystems.Negatives|Where-Object {!$_.Passed -or !$_.ImageUnchanged}).Count){throw 'Missing FAT/NTFS acceptance coverage'}
if($m8.M6Checks -ne 49 -or $m8.M6GpuReadbacks -ne 2 -or @($m8.M7Cases|Where-Object {!$_.passed}).Count){throw 'M6/M7 incomplete'}
$resume=@($functional|Where-Object Case -eq 'Resume');$cancel=@($functional|Where-Object Case -eq 'Cancel')
if($resume.Count -ne 1 -or !$resume[0].Passed -or $cancel.Count -ne 1 -or !$cancel[0].Cancelled -or !$recovery.Passed -or !$recovery.OriginalDiskPreserved){throw 'Desktop lifecycle regression incomplete'}
$core=Get-Content "$validation/m14-core-fs-regression.log" -Raw
if(!$core.Contains('PASS: native Linux filesystem regression; no package installation.') -or $core.Contains('TEST FAIL')){throw 'Existing VFS regression failed'}
$signature=Get-Content (Join-Path $folder 'signature-validation.json') -Raw|ConvertFrom-Json
$contents=Get-Content (Join-Path $folder 'current-build-content-validation.json') -Raw|ConvertFrom-Json
$closure=Get-Content (Join-Path $folder 'dependency-closure.json') -Raw|ConvertFrom-Json
$hash=(Get-FileHash $PackagePath -Algorithm SHA256).Hash
if(!$signature.CmsSignatureValid -or !$signature.PayloadBlockHashesValid -or $signature.AuthenticodeStatus -ne 'Valid' -or $signature.Sha256 -ne $hash -or $contents.Sha256 -ne $hash -or $closure.ExternalPackageDependencies -ne 0 -or !$closure.FatNtfsRequired -or !$closure.AlsaRequired){throw 'Package signature/content/closure validation failed'}
foreach($test in @('Test-M6PackageNegatives.py','Test-M13Package.py','Test-M14Package.py')){
 & C:/msys64/ucrt64/bin/python.exe -X utf8 (Join-Path $PSScriptRoot $test) $PackagePath *> (Join-Path $validation ('m14-'+$test+'.log'))
 if($LASTEXITCODE){throw "Package validation failed: $test"}
}
[pscustomobject]@{
 Milestone='M14';Passed=$true;Filesystems=$filesystems;ExistingVfsRegressionPassed=$true
 AlsaCases=$alsa.Cases.Count;OssCases=$oss.Cases.Count;NotificationCases=$notifications.Cases.Count;NetworkCases=$network.Cases.Count
 M7Cases=$m8.M7Cases.Count;M6Checks=$m8.M6Checks;M6GpuReadbacks=$m8.M6GpuReadbacks
 FunctionalResumePassed=$resume[0].Passed;FunctionalCancellationPassed=$cancel[0].Cancelled;RecoveryPassed=$recovery.Passed;OriginalHomeDiskPreserved=$recovery.OriginalDiskPreserved
 Package=$PackagePath;PackageSha256=$hash;PackageBytes=(Get-Item $PackagePath).Length;Signature=$signature.AuthenticodeStatus
 CurrentBuildFilesMatched=$contents.CurrentBuildFilesMatched;GenericNegativePackageCases=5;AlsaNegativePackageCases=5;FilesystemNegativePackageCases=8
 ExternalPackageDependencies=$closure.ExternalPackageDependencies;LocalPeDependencies=$closure.LocalPeDependencies;BuiltinFatNtfsConfirmed=$closure.FatNtfsRequired
 DebugBuildLog='m14-debug-x64-build.log';KernelBuildLog='m14-kernel-build.log';HostBuildLog='m14-host-build.log';HardwareExecuted=$false;AppContainerExecuted=$false;HostVolumesMounted=$false;PackageInstalled=$false;CertificateImported=$false
}|ConvertTo-Json -Depth 12|Set-Content "$validation/m14-summary.json"
Write-Output 'PASS: M14 FAT/NTFS3, regressions, built-in driver provenance and signed Debug x64 package; no package installation.'
