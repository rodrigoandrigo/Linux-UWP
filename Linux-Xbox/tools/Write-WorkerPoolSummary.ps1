#requires -Version 7.0
$ErrorActionPreference='Stop'
$p=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'));$v="$p/validation";$d="$p/AppPackages/M36.4"
$checks=@{
 'pool-components.log'='PASS: shared VM ownership'
 'pool-threads.log'='PASS: shared-VM Linux threads'
 'pool-m28.log'='PASS: M28 cases All';'pool-m28-dynamic.log'='PASS: M28 cases All'
 'pool-m30.log'='PASS: M30 cases All'
 'pool-m31.log'='PASS: M31 cases All';'pool-m31-dynamic.log'='PASS: M31 cases All'
 'pool-m35.log'='PASS: M35 cases All';'pool-m35-dynamic.log'='PASS: M35 cases All'
 'pool-network.log'='PASS: M11 pins';'pool-lkl.log'='64 processes, 0 failures'
 'pool-foot.log'='PASS: M26 interactive top';'pool-m7.log'='PASS: M7 shared controller'
}
foreach($key in $checks.Keys){if(!(Get-Content "$v/$key" -Raw).Contains($checks[$key])){throw "Missing $key"}}
$r=Get-Content "$v/pool-repetitions.json" -Raw|ConvertFrom-Json
$hash=(Get-FileHash "$p/../MoCoLinux/.native-kernel/host/kernel_boot_probe.exe").Hash
if(!$r.Passed -or $r.Repetitions -lt 10 -or $r.Runs.Count -ne 2*$r.Repetitions -or $r.ProbeSha256 -ne $hash){throw 'Missing current repeated runtime acceptance'}
foreach($run in $r.Runs){if(!$run.Passed -or $run.ProbeSha256 -ne $hash){throw 'Stale or failed runtime acceptance'}}
& C:/msys64/ucrt64/bin/python.exe -X utf8 "$PSScriptRoot/Test-WorkerPoolPackage.py" "$d/Linux-Xbox_M36.4_1.0.0.0_x64_Debug.msix"|Out-Host
if($LASTEXITCODE){throw 'Worker pool package validation failed'}
$s=Get-Content "$d/signature-validation.json" -Raw|ConvertFrom-Json;$pkg=Get-Content "$d/worker-pool-package-validation.json" -Raw|ConvertFrom-Json;$a=Get-Content "$d/package-audit.json" -Raw|ConvertFrom-Json
if(!$s.CmsSignatureValid -or !$s.PayloadBlockHashesValid -or !$s.SignedBlockmapDigestValid -or $s.Sha256 -ne $pkg.Sha256 -or $a.ExternalPackageDependencies -or $a.LocalPeDependencies.Count -ne 6){throw 'Invalid package signature or runtime closure'}
[pscustomobject]@{Milestone='M36.4';Passed=$true;Workers=2;SameVm=$true;ControlledGuestParallel=$true;RuntimeAcceptance=$r;Checks=$checks;ProbeSha256=$hash;Configuration='Debug x64';Package=$pkg;Signature=$s;LocalRuntimeDlls=$a.LocalPeDependencies;PackageInstalled=$false;CertificateImported=$false;XboxHardwareExecuted=$false;AppContainerExecuted=$false;Limitations=@('cooperative safe points; no forced preemption of pure computation','general services, VM changes and caught signal handlers retain serial fallback','no general progress guarantee for arbitrary spin locks depending on deferred work')}|ConvertTo-Json -Depth 9|Set-Content "$v/worker-pool-summary.json"
'PASS: two concurrent Linux guest workers, runtime regressions and signed Debug x64 package; no installation.'
