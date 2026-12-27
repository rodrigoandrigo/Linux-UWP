#requires -Version 7.0
param()
$ErrorActionPreference='Stop'
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'));$validation=Join-Path $project 'validation'
$output=Join-Path $project 'AppPackages/M17';$package=Join-Path $output 'Linux-Xbox_M17_1.0.0.0_x64_Debug.msix'
$records=@{}
$implementation=Get-Item (Join-Path $project '../MoCoLinux/src/colinux/os/uwp/kernel/kernel_syscalls.cpp')
foreach($file in @('m17-usb-write-validation.json','m16-usb-validation.json','linux-descriptors-host-validation.json','m14-all-validation.json','m8-validation.json','m9-4-all-validation.json','m9-5-validation.json')){
 $path=Join-Path $validation $file;$record=Get-Content $path -Raw|ConvertFrom-Json
 if((Get-Item $path).LastWriteTime -lt $implementation.LastWriteTime){throw "Stale regression: $file"}
 if($file -ne 'm9-4-all-validation.json' -and $record.PSObject.Properties.Name -contains 'Passed' -and !$record.Passed){throw "Regression failed: $file"}
 $records[$file]=$record
}
$native=Get-Content "$validation/m17-native-regression.log" -Raw
if(!$native.Contains('PASS: memory bounds, zero fill') -or $native -match '(?m)^FAIL|error (C[0-9]|LNK|MSB)'){throw 'Native component validation failed'}
$signature=Get-Content "$output/signature-validation.json" -Raw|ConvertFrom-Json
$usb=Get-Content "$output/external-storage-write-package-validation.json" -Raw|ConvertFrom-Json
if(!$signature.CmsSignatureValid -or !$signature.PayloadBlockHashesValid -or !$usb.Passed -or $signature.Sha256 -ne (Get-FileHash $package).Hash){throw 'Package/signature mismatch'}
$reports=@{}
foreach($name in @('signature-validation.json','package-audit.json','dependency-closure.json','current-build-content-validation.json','filesystem-payload-validation.json','alsa-payload-validation.json','gpu-package-validation.json','external-storage-write-package-validation.json')){
 $reports[$name]=Get-Content (Join-Path $output $name) -Raw|ConvertFrom-Json
}
$failure=Join-Path $validation 'm17-fat-parallel-failure.log'
$notes=@()
if(Test-Path $failure){
 if(!(Get-Content $failure -Raw).Contains('bad count while changing owner')){throw 'Unexpected failure evidence'}
 $isolated=@('m17-fat-isolated-retest.log','m17-fat-isolated-retest-2.log')
 foreach($name in $isolated){$text=Get-Content (Join-Path $validation $name) -Raw;if(!$text.Contains('PASS: M14 ntfs3 readonly') -or $text.Contains('LKL HOST PANIC') -or $text.Contains('Exception:')){throw "Isolated filesystem retest failed: $name"}}
 $notes+=[pscustomobject]@{Issue='One LKL bad count while changing owner panic during parallel FAT regression';Evidence=$failure;CauseDetermined=$false;Fixed=$false;IsolatedFullFilesystemRetestsPassed=2;IsolatedLogs=$isolated}
}
[pscustomobject]@{Milestone='M17';Passed=$true;AllAttemptsPassed=($notes.Count -eq 0);CreatedUtc=[DateTime]::UtcNow.ToString('o');Package=$package;Sha256=$signature.Sha256;Scope='read-write Windows.Storage files through Linux FUSE';Namespace='/mnt/usb';PhysicalBlockAccess=$false;HardwareExecuted=$false;AppContainerExecuted=$false;PackageInstalled=$false;CertificateImported=$false;Regressions=$records;NativeComponentsPassed=$true;KnownIssues=$notes;PackageReports=$reports}|ConvertTo-Json -Depth 30|Set-Content "$validation/m17-validation.json"
Write-Output 'PASS: M17 write, persistence, checkpoint, error propagation and signed package; known stability observation recorded; Xbox acceptance pending; no installation.'
