#requires -Version 7.0
param([string]$PackagePath)
$ErrorActionPreference='Stop'
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'));$validation=Join-Path $project 'validation'
if(!$PackagePath){$PackagePath=Join-Path $project 'AppPackages/M13/Linux-Xbox_M13_1.0.0.0_x64_Debug.msix'}
$PackagePath=[IO.Path]::GetFullPath($PackagePath);$folder=Split-Path $PackagePath
function Read-Report($name){Get-Content (Join-Path $validation $name) -Raw|ConvertFrom-Json}
$alsa=Read-Report 'm13-all-validation.json';$oss=Read-Report 'm12-all-validation.json';$notifications=Read-Report 'm10-all-validation.json';$network=Read-Report 'm11-all-validation.json';$m8=Read-Report 'm8-validation.json';$functional=@(Read-Report 'm9-4-all-validation.json');$recovery=Read-Report 'm9-5-validation.json'
foreach($r in @($alsa,$oss,$notifications,$network)){if(!$r.Passed -or @($r.Cases|Where-Object {!$_.Passed}).Count){throw 'ALSA/transport regression incomplete'}}
if($alsa.Cases.Count -ne 12 -or $oss.Cases.Count -ne 11 -or !$alsa.DynamicLibrary){throw 'Missing ALSA/OSS coverage'}
if($m8.M6Checks -ne 49 -or $m8.M6GpuReadbacks -ne 2 -or @($m8.M7Cases|Where-Object {!$_.passed}).Count){throw 'M6/M7 incomplete'}
$resume=@($functional|Where-Object Case -eq 'Resume');$cancel=@($functional|Where-Object Case -eq 'Cancel')
if($resume.Count -ne 1 -or !$resume[0].Passed -or $cancel.Count -ne 1 -or !$cancel[0].Cancelled -or !$recovery.Passed -or !$recovery.OriginalDiskPreserved){throw 'Desktop lifecycle regression incomplete'}
$signature=Get-Content (Join-Path $folder 'signature-validation.json') -Raw|ConvertFrom-Json
$contents=Get-Content (Join-Path $folder 'current-build-content-validation.json') -Raw|ConvertFrom-Json
$closure=Get-Content (Join-Path $folder 'dependency-closure.json') -Raw|ConvertFrom-Json
$hash=(Get-FileHash $PackagePath -Algorithm SHA256).Hash
if(!$signature.CmsSignatureValid -or !$signature.PayloadBlockHashesValid -or $signature.AuthenticodeStatus -ne 'Valid' -or $signature.Sha256 -ne $hash -or $contents.Sha256 -ne $hash -or $closure.ExternalPackageDependencies -ne 0 -or !$closure.AlsaRequired){throw 'Package signature/content/closure validation failed'}
& C:/msys64/ucrt64/bin/python.exe -X utf8 "$PSScriptRoot/Test-M6PackageNegatives.py" $PackagePath *> "$validation/m13-package-negatives.log"
if($LASTEXITCODE){throw 'Generic negative package validation failed'}
& C:/msys64/ucrt64/bin/python.exe -X utf8 "$PSScriptRoot/Test-M13Package.py" $PackagePath *> "$validation/m13-alsa-package-validation.log"
if($LASTEXITCODE){throw 'ALSA package validation failed'}
[pscustomobject]@{
 Milestone='M13';Passed=$true;Alsa=$alsa;OssCases=$oss.Cases.Count;NotificationCases=$notifications.Cases.Count;NetworkCases=$network.Cases.Count
 M7Cases=$m8.M7Cases.Count;M6Checks=$m8.M6Checks;M6GpuReadbacks=$m8.M6GpuReadbacks
 FunctionalResumePassed=$resume[0].Passed;FunctionalCancellationPassed=$cancel[0].Cancelled;RecoveryPassed=$recovery.Passed;OriginalDiskPreserved=$recovery.OriginalDiskPreserved
 Package=$PackagePath;PackageSha256=$hash;PackageBytes=(Get-Item $PackagePath).Length;Signature=$signature.AuthenticodeStatus
 CurrentBuildFilesMatched=$contents.CurrentBuildFilesMatched;GenericNegativePackageCases=5;AlsaNegativePackageCases=5;ExternalPackageDependencies=$closure.ExternalPackageDependencies;LocalPeDependencies=$closure.LocalPeDependencies
 AlsaBundled=$closure.AlsaRequired;ProfiledElfs=$closure.ProfiledElfs;DebugBuildLog='m13-debug-x64-build.log';HostBuildLog='m13-host-build.log';HardwareExecuted=$false;AppContainerExecuted=$false;AudibleValidated=$false;PackageInstalled=$false;CertificateImported=$false
}|ConvertTo-Json -Depth 10|Set-Content "$validation/m13-summary.json"
Write-Output 'PASS: M13 ALSA/OSS, regressions, signed Debug x64 payload and bundled dependency closure; no package installation.'
