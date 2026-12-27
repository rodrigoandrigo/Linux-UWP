#requires -Version 7.0
param([string]$PackagePath)
$ErrorActionPreference='Stop'
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'));$validation=Join-Path $project 'validation'
if(!$PackagePath){$PackagePath=Join-Path $project 'AppPackages/M15/Linux-Xbox_M15_1.0.0.0_x64_Debug.msix'}
$PackagePath=[IO.Path]::GetFullPath($PackagePath);$folder=Split-Path $PackagePath
function Report($name){Get-Content (Join-Path $validation $name) -Raw|ConvertFrom-Json}
$gpu=Report 'm15-gpu-validation.json';$m8=Report 'm8-validation.json';$functional=@(Report 'm9-4-all-validation.json');$recovery=Report 'm9-5-validation.json'
$fs=Report 'm14-all-validation.json';$alsa=Report 'm13-all-validation.json';$oss=Report 'm12-all-validation.json';$notifications=Report 'm10-all-validation.json';$network=Report 'm11-all-validation.json'
foreach($r in @($fs,$alsa,$oss,$notifications,$network)){if(!$r.Passed -or @($r.Cases|Where-Object {!$_.Passed}).Count){throw 'GPU/component regression incomplete'}}
if(!$gpu.Passed -or !$gpu.HardwareExecuted -or !$gpu.WarpExecuted -or $gpu.CpuGpuPixels.MaxRgbError -ne 0 -or $m8.M6Checks -ne 49 -or $m8.M6GpuReadbacks -ne 2 -or @($m8.M7Cases|Where-Object {!$_.passed}).Count){throw 'GPU or M6/M7 evidence missing'}
$resume=@($functional|Where-Object Case -eq 'Resume');$cancel=@($functional|Where-Object Case -eq 'Cancel')
if($resume.Count -ne 1 -or !$resume[0].Passed -or $cancel.Count -ne 1 -or !$cancel[0].Cancelled -or !$recovery.Passed -or !$recovery.OriginalDiskPreserved){throw 'Desktop lifecycle regression incomplete'}
foreach($name in @('gpu-validation','m8-regression','m94-regression','m95-regression')) {
 $log=Get-Content "$validation/m15-$name.log" -Raw
 if(!$log.Contains('PASS:') -or $log.Contains('TEST FAIL')){throw "Regression log incomplete: $name"}
}
$signature=Get-Content "$folder/signature-validation.json" -Raw|ConvertFrom-Json
$contents=Get-Content "$folder/current-build-content-validation.json" -Raw|ConvertFrom-Json
$closure=Get-Content "$folder/dependency-closure.json" -Raw|ConvertFrom-Json
$payload=Get-Content "$folder/gpu-package-validation.json" -Raw|ConvertFrom-Json
$hash=(Get-FileHash $PackagePath -Algorithm SHA256).Hash
if(!$signature.CmsSignatureValid -or !$signature.PayloadBlockHashesValid -or $signature.AuthenticodeStatus -ne 'Valid' -or $signature.Sha256 -ne $hash -or $contents.Sha256 -ne $hash -or !$payload.Passed -or $closure.ExternalPackageDependencies -ne 0 -or !$closure.FatNtfsRequired -or !$closure.AlsaRequired){throw 'Package signature/content/closure failed'}
foreach($test in @('Test-M6PackageNegatives.py','Test-M13Package.py','Test-M14Package.py','Test-M15Package.py')) {
 & C:/msys64/ucrt64/bin/python.exe -X utf8 "$PSScriptRoot/$test" $PackagePath *> "$validation/m15-$test.log"
 if($LASTEXITCODE){throw "Package validation failed: $test"}
}
[pscustomobject]@{
 Milestone='M15';Passed=$true;Gpu=$gpu;Composition='Weston scene -> Direct2D/D3D11 -> same-device DXGI texture -> UWP'
 CpuFullFrameCompositionBypassed=$true;PresentationReadbackRequired=$false;ExplicitCaptureReadbackSupported=$true
 M7Cases=$m8.M7Cases.Count;M6Checks=$m8.M6Checks;M6GpuReadbacks=$m8.M6GpuReadbacks
 FunctionalResumePassed=$resume[0].Passed;FunctionalCancellationPassed=$cancel[0].Cancelled;RecoveryPassed=$recovery.Passed;OriginalHomeDiskPreserved=$recovery.OriginalDiskPreserved
 FilesystemCases=$fs.Cases.Count;FilesystemNegatives=$fs.Negatives.Count;AlsaCases=$alsa.Cases.Count;OssCases=$oss.Cases.Count;NotificationCases=$notifications.Cases.Count;NetworkCases=$network.Cases.Count
 Package=$PackagePath;PackageSha256=$hash;PackageBytes=(Get-Item $PackagePath).Length;Signature=$signature.AuthenticodeStatus
 CurrentBuildFilesMatched=$contents.CurrentBuildFilesMatched;ExternalPackageDependencies=$closure.ExternalPackageDependencies;LocalPeDependencies=$closure.LocalPeDependencies
 PcGpuHardwareExecuted=$true;XboxExecuted=$false;AppContainerExecuted=$false;ApplicationOpenGlVulkanImplemented=$false;PackageInstalled=$false;CertificateImported=$false
}|ConvertTo-Json -Depth 12|Set-Content "$validation/m15-summary.json"
Write-Output 'PASS: GPU composition, real Weston differential, M6/M7, desktop/component regressions and signed self-contained Debug x64 package; no installation.'
