#requires -Version 7.0
param([string]$PackagePath)
$ErrorActionPreference='Stop'
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'));$validation=Join-Path $project 'validation'
if(!$PackagePath){$PackagePath=Join-Path $project 'AppPackages/M12/Linux-Xbox_M12_1.0.0.0_x64_Debug.msix'}
$PackagePath=[IO.Path]::GetFullPath($PackagePath);$folder=Split-Path $PackagePath
function Read-Report($name){Get-Content (Join-Path $validation $name) -Raw|ConvertFrom-Json}
$audio=Read-Report 'm12-all-validation.json';$notifications=Read-Report 'm10-all-validation.json';$network=Read-Report 'm11-all-validation.json';$m8=Read-Report 'm8-validation.json';$functional=@(Read-Report 'm9-4-all-validation.json');$recovery=Read-Report 'm9-5-validation.json'
if(!$audio.Passed -or $audio.Cases.Count -ne 11 -or @($audio.Cases|Where-Object {!$_.Passed}).Count){throw 'Audio validation incomplete'}
if(!$notifications.Passed -or !$network.Passed -or @($network.Cases|Where-Object {!$_.Passed}).Count){throw 'Shared readiness regressions failed'}
if($m8.M6Checks -ne 49 -or $m8.M6GpuReadbacks -ne 2 -or @($m8.M7Cases|Where-Object {!$_.passed}).Count){throw 'M6/M7 regression incomplete'}
$resume=@($functional|Where-Object Case -eq 'Resume');$cancel=@($functional|Where-Object Case -eq 'Cancel')
if($resume.Count -ne 1 -or !$resume[0].Passed -or $cancel.Count -ne 1 -or !$cancel[0].Cancelled -or !$recovery.Passed -or !$recovery.OriginalDiskPreserved){throw 'Desktop lifecycle regression incomplete'}
$signature=Get-Content (Join-Path $folder 'signature-validation.json') -Raw|ConvertFrom-Json
$contents=Get-Content (Join-Path $folder 'current-build-content-validation.json') -Raw|ConvertFrom-Json
$closure=Get-Content (Join-Path $folder 'dependency-closure.json') -Raw|ConvertFrom-Json
$hash=(Get-FileHash $PackagePath -Algorithm SHA256).Hash
if(!$signature.CmsSignatureValid -or !$signature.PayloadBlockHashesValid -or $signature.AuthenticodeStatus -ne 'Valid' -or $signature.Sha256 -ne $hash -or $contents.Sha256 -ne $hash -or $closure.ExternalPackageDependencies -ne 0){throw 'Package signature/content/closure validation failed'}
& C:/msys64/ucrt64/bin/python.exe -X utf8 "$PSScriptRoot/Test-M6PackageNegatives.py" $PackagePath *> "$validation/m12-package-negatives.log"
if($LASTEXITCODE){throw 'Negative package validation failed'}
$components=Get-Content "$validation/m12-native-components.log" -Raw
if($components.Contains('FAIL') -or !$components.Contains('PASS: memory bounds, zero fill')){throw 'Native components incomplete'}
[pscustomobject]@{
 Milestone='M12';Passed=$true;GuestApi='OSS /dev/dsp playback';HostApi='XAudio2 UWP';Audio=$audio
 NativeComponents='m12-native-components.log';NotificationCases=$notifications.Cases.Count;NetworkCases=$network.Cases.Count
 M7Cases=$m8.M7Cases.Count;M6Checks=$m8.M6Checks;M6GpuReadbacks=$m8.M6GpuReadbacks
 FunctionalResumePassed=$resume[0].Passed;FunctionalCancellationPassed=$cancel[0].Cancelled;RecoveryPassed=$recovery.Passed;OriginalDiskPreserved=$recovery.OriginalDiskPreserved
 Package=$PackagePath;PackageSha256=$hash;PackageBytes=(Get-Item $PackagePath).Length;Signature=$signature.AuthenticodeStatus
 CurrentBuildFilesMatched=$contents.CurrentBuildFilesMatched;NegativePackageCases=5;ExternalPackageDependencies=$closure.ExternalPackageDependencies;LocalPeDependencies=$closure.LocalPeDependencies
 DebugBuildLog='m12-debug-x64-build.log';HostBuildLog='m12-host-build.log';HardwareExecuted=$false;AppContainerExecuted=$false;AudibleValidated=$false;PackageInstalled=$false;CertificateImported=$false
}|ConvertTo-Json -Depth 10|Set-Content "$validation/m12-summary.json"
Write-Output 'PASS: M12 audio, regressions, signed Debug x64 payload and dependency closure; no package installation.'
