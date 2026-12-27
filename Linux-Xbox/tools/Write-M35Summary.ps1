#requires -Version 7.0
$ErrorActionPreference='Stop'
$p=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'));$v="$p/validation";$dir="$p/AppPackages/M35"
$n=Get-Content "$v/m35-process-validation.json" -Raw|ConvertFrom-Json;$d=Get-Content "$v/m35-dynamic-All-validation.json" -Raw|ConvertFrom-Json
foreach($r in @($n,$d)){if(!$r.Passed -or $r.Cases.Count -ne 1 -or $r.ProbeSha256 -ne (Get-FileHash "$p/../MoCoLinux/.native-kernel/host/kernel_boot_probe.exe").Hash -or $r.FixtureSourceSha256 -ne (Get-FileHash "$p/../MoCoLinux/src/colinux/os/uwp/user/programs/m35_fairness_test.c").Hash){throw 'Stale fairness tests'}}
$checks=@{'m35-threads.log'='PASS: shared-VM';'m35-process.log'='PASS: M31 cases All';'m35-foot.log'='PASS: M26 interactive top';'m35-accounting.log'='PASS: M27 cases All';'m35-parallel.log'='64 processes, 0 failures';'m35-limits.log'='PASS: M10 cross-signals'}
foreach($key in $checks.Keys){if(!(Get-Content "$v/$key" -Raw).Contains($checks[$key])){throw "Missing $key"}}
& C:/msys64/ucrt64/bin/python.exe -X utf8 "$PSScriptRoot/Test-M35Package.py" "$dir/Linux-Xbox_M35_1.0.0.0_x64_Debug.msix"|Out-Host
if($LASTEXITCODE){throw 'Package validation failed'}
$s=Get-Content "$dir/signature-validation.json" -Raw|ConvertFrom-Json;$a=Get-Content "$dir/package-audit.json" -Raw|ConvertFrom-Json;$pkg=Get-Content "$dir/m35-package-validation.json" -Raw|ConvertFrom-Json
if(!$s.CmsSignatureValid -or !$s.PayloadBlockHashesValid -or !$s.SignedBlockmapDigestValid -or $s.Sha256 -ne $pkg.Sha256 -or $a.ExternalPackageDependencies){throw 'Signature/dependency closure failed'}
[pscustomobject]@{Milestone='M35';Passed=$true;Native=$n;Dynamic=$d;Regressions=$checks;Package=$pkg;Signature=$s;RuntimeDlls=$a.LocalPeDependencies;Configuration='Debug x64';PackageInstalled=$false;CertificateImported=$false;XboxHardwareExecuted=$false;Limits='cooperative safe points only; no timer preemption or true parallel execution'}|ConvertTo-Json -Depth 10|Set-Content "$v/m35-summary.json"
'PASS: M35 fairness, accounting, limits, regressions and signed package; no installation'
