#requires -Version 7.0
$ErrorActionPreference='Stop'
$p=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'));$v="$p/validation";$d="$p/AppPackages/M36.2"
$checks=@{'worker-state-contexts.log'='PASS: worker TLS/signal state';'worker-state-signals.log'='PASS: M28 cases All';'worker-state-signals-dynamic.log'='PASS: M28 cases All';'worker-state-process.log'='PASS: M31 cases All';'worker-state-threads.log'='PASS: shared-VM Linux threads';'worker-state-m7-native.log'='PASS: M7 shared controller';'worker-state-foot.log'='PASS: M26 interactive top'}
foreach($key in $checks.Keys){if(!(Get-Content "$v/$key" -Raw).Contains($checks[$key])){throw "Missing $key"}}
& C:/msys64/ucrt64/bin/python.exe -X utf8 "$PSScriptRoot/Test-WorkerStatePackage.py" "$d/Linux-Xbox_M36.2_1.0.0.0_x64_Debug.msix"|Out-Host
if($LASTEXITCODE){throw 'Worker state package validation failed'}
$s=Get-Content "$d/signature-validation.json" -Raw|ConvertFrom-Json;$pkg=Get-Content "$d/worker-state-package-validation.json" -Raw|ConvertFrom-Json;$a=Get-Content "$d/package-audit.json" -Raw|ConvertFrom-Json
if(!$s.CmsSignatureValid -or !$s.PayloadBlockHashesValid -or !$s.SignedBlockmapDigestValid -or $s.Sha256 -ne $pkg.Sha256 -or $a.ExternalPackageDependencies){throw 'Invalid signature or dependency closure'}
[pscustomobject]@{WorkerStateSeparated=$true;RuntimeGuestExecutors=1;GuestParallelEnabled=$false;ConcurrentHostExceptions=200;PassedChecks=$checks;Configuration='Debug x64';Package=$pkg;Signature=$s;LocalRuntimeDlls=$a.LocalPeDependencies;FullValidationCompleted=$false;BlockedValidation='native host_tests.exe aggregate blocked by executable sharing violation; Restart Manager identified Kaspersky Service 21.27 PID 5116';PackageInstalled=$false;CertificateImported=$false;XboxHardwareExecuted=$false}|ConvertTo-Json -Depth 9|Set-Content "$v/worker-state-summary.json"
'Worker state separation verified; aggregate component test blocked by host antivirus; no installation.'
