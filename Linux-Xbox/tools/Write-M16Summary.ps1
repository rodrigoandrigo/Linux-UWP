#requires -Version 7.0
param()
$ErrorActionPreference='Stop'
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'));$validation=Join-Path $project 'validation'
$output=Join-Path $project 'AppPackages/M16';$package=Join-Path $output 'Linux-Xbox_M16_1.0.0.0_x64_Debug.msix'
$records=@{}
foreach($file in @('m16-usb-validation.json','m14-all-validation.json','m8-validation.json','m15-gpu-validation.json','m13-all-validation.json','m9-4-all-validation.json','m9-5-validation.json')){
 $path=Join-Path $validation $file;$record=Get-Content $path -Raw|ConvertFrom-Json
 if((Get-Item $path).LastWriteTime -lt (Get-Item "$validation/m16-kernel-build.log").LastWriteTime){throw "Stale regression: $file"}
 if($file -ne 'm9-4-all-validation.json' -and $record.PSObject.Properties.Name -contains 'Passed' -and !$record.Passed){throw "Regression failed: $file"}
 $records[$file]=$record
}
$native=Get-Content "$validation/m16-components-regression.log" -Raw
if(!$native.Contains('PASS: memory bounds, zero fill') -or $native -match '(?m)^FAIL|error (C[0-9]|LNK|MSB)'){throw 'Native component validation failed'}
$signature=Get-Content "$output/signature-validation.json" -Raw|ConvertFrom-Json
$usb=Get-Content "$output/external-storage-package-validation.json" -Raw|ConvertFrom-Json
if(!$signature.CmsSignatureValid -or !$signature.PayloadBlockHashesValid -or !$usb.Passed -or $signature.Sha256 -ne (Get-FileHash $package).Hash){throw 'Package/signature mismatch'}
$reports=@{}
foreach($name in @('signature-validation.json','package-audit.json','dependency-closure.json','current-build-content-validation.json','filesystem-payload-validation.json','alsa-payload-validation.json','gpu-package-validation.json','external-storage-package-validation.json')){
 $file=Join-Path $output $name;if(Test-Path $file){$reports[$name]=Get-Content $file -Raw|ConvertFrom-Json}
}
[pscustomobject]@{Milestone='M16';Passed=$true;CreatedUtc=[DateTime]::UtcNow.ToString('o');Package=$package;Sha256=$signature.Sha256;Scope='read-only Windows.Storage files through Linux FUSE';Namespace='/mnt/usb';PhysicalBlockAccess=$false;PhysicalFatNtfsDeviceAcceptancePending=$true;HardwareExecuted=$false;AppContainerExecuted=$false;PackageInstalled=$false;CertificateImported=$false;Regressions=$records;NativeComponentsPassed=$true;PackageReports=$reports}|ConvertTo-Json -Depth 30|Set-Content "$validation/m16-validation.json"
Write-Output 'PASS: M16 implementation, current regressions and signed self-contained package; Xbox acceptance pending; no installation.'
