#requires -Version 7.0
$ErrorActionPreference='Stop'
$p=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'));$v="$p/validation";$d="$p/AppPackages/M37"
$checks=@{
 'preemption-component.log'='PASS: timed RX revocation'
 'preemption-threads.log'='PASS: shared-VM Linux threads'
 'preemption-m31.log'='PASS: M31 cases All';'preemption-m31-dynamic.log'='PASS: M31 cases All'
 'preemption-m28.log'='PASS: M28 cases All';'preemption-m28-dynamic.log'='PASS: M28 cases All'
 'preemption-m30.log'='PASS: M30 cases All'
 'preemption-m35.log'='PASS: M35 cases All';'preemption-m35-dynamic.log'='PASS: M35 cases All'
 'preemption-network.log'='PASS: M11 pins';'preemption-m7.log'='PASS: M7 shared controller'
 'preemption-lkl.log'='64 processes, 0 failures';'preemption-foot.log'='PASS: M26 interactive top'
 'preemption-pool.log'='PASS: worker pool; 20'
}
foreach($i in 1..5){$checks["preemption-mq-repeat-$i.log"]='PASS: M31 cases mq-fork'}
foreach($key in $checks.Keys){if(!(Get-Content "$v/$key" -Raw).Contains($checks[$key])){throw "Missing $key"}}
$stress=Get-Content "$v/preemption-stress.json" -Raw|ConvertFrom-Json
$hash=(Get-FileHash "$p/../MoCoLinux/.native-kernel/host/kernel_boot_probe.exe").Hash
$fixture=(Get-FileHash "$p/../MoCoLinux/src/colinux/os/uwp/user/programs/preemption_test.c").Hash
$module=(Get-FileHash "$p/../MoCoLinux/src/colinux/os/uwp/user/programs/preemption_module.c").Hash
if(!$stress.Passed -or $stress.Repetitions -lt 3 -or $stress.Runs.Count -ne 4*$stress.Repetitions){throw 'Missing preemption stress'}
$cases=0;$interrupts=0
foreach($r in $stress.Runs){
 if(!$r.Passed -or $r.ProbeSha256 -ne $hash -or $r.FixtureSha256 -ne $fixture -or $r.ModuleSourceSha256 -ne $module -or $r.Cases.Count -ne $(if($r.Dynamic){4}else{3})){throw 'Stale/failed preemption report'}
 foreach($c in $r.Cases){if(!$c.Passed -or $c.Preemptions -lt 1){throw 'Missing actual timed interruption'};$cases++;$interrupts+=$c.Preemptions}
}
$pool=Get-Content "$v/pool-repetitions.json" -Raw|ConvertFrom-Json
if(!$pool.Passed -or $pool.ProbeSha256 -ne $hash -or $pool.Runs.Count -ne 20){throw 'Missing current worker pool acceptance'}
& C:/msys64/ucrt64/bin/python.exe -X utf8 "$PSScriptRoot/Test-PreemptionPackage.py" "$d/Linux-Xbox_M37_1.0.0.0_x64_Debug.msix"|Out-Host
if($LASTEXITCODE){throw 'Preemption package validation failed'}
$s=Get-Content "$d/signature-validation.json" -Raw|ConvertFrom-Json;$pkg=Get-Content "$d/preemption-package-validation.json" -Raw|ConvertFrom-Json;$a=Get-Content "$d/package-audit.json" -Raw|ConvertFrom-Json
if(!$s.CmsSignatureValid -or !$s.SignedBlockmapDigestValid -or !$s.PayloadBlockHashesValid -or $s.Sha256 -ne $pkg.Sha256 -or $a.ExternalPackageDependencies -or $a.LocalPeDependencies.Count -ne 6){throw 'Invalid signature or dependencies'}
[pscustomobject]@{Milestone='M37';Passed=$true;TimedCpuOnlyPreemption=$true;QuantumTargetMs=8;Configurations=$stress.Runs.Count;AcceptedCases=$cases;ObservedPreemptions=$interrupts;Stress=$stress;WorkerPool=$pool;Checks=$checks;ProbeSha256=$hash;Configuration='Debug x64';Package=$pkg;Signature=$s;LocalRuntimeDlls=$a.LocalPeDependencies;PackageInstalled=$false;CertificateImported=$false;XboxHardwareExecuted=$false;AppContainerExecuted=$false;Limitations=@('target quantum, not hard realtime latency','host services finish at existing safe boundaries','existing x64 CONTEXT register contract')}|ConvertTo-Json -Depth 10|Set-Content "$v/preemption-summary.json"
'PASS: timed CPU-only preemption, regressions and signed Debug x64 package; no installation.'
