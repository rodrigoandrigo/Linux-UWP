#requires -Version 7.0
param([switch]$NoBuild,[string]$ReportPath,[string]$AcceptancePath,[string]$Nonce)
$ErrorActionPreference='Stop'
. "$PSScriptRoot/M92ContinuityReport.ps1"
if($ReportPath) {
 $report=Get-Content $ReportPath -Raw | ConvertFrom-Json
 Get-M92ContinuityDiagnosis $report | Format-List | Out-Host
 if($AcceptancePath) {
  if(!$Nonce) {throw 'Expected nonce is required for acceptance validation'}
  $null=Assert-M92ContinuityReport $report (Get-Content $AcceptancePath -Raw|ConvertFrom-Json) $Nonce
  Write-Output 'PASS: Xbox M9.2 continuity and M9 acceptance evidence'
 }
 return
}
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'));$evidence=Join-Path $project 'validation'
& "$PSScriptRoot/Test-M9Lifecycle.ps1" -Controlled -NoBuild:$NoBuild *> (Join-Path $evidence 'm9-2-controlled.log')
$summary=Get-Content (Join-Path $evidence 'm9-1-validation.json') -Raw|ConvertFrom-Json
$work=$summary.Work;$frame=Join-Path $work 'desktop.bgra'
$report=Get-Content ($frame+'.continuity.json') -Raw|ConvertFrom-Json
$acceptance=Get-Content (Join-Path $work 'm9-acceptance.json') -Raw|ConvertFrom-Json
$null=Assert-M92ContinuityReport $report $acceptance 'host-component-validation' -Script
$negativeCases=@(@{resumeHookEntered=$false},@{schedulerAwake=$false},@{graphicsReady=$false},@{storageHealthy=$false},@{sessionVerified=$false},@{runId='old'},@{pid=0},@{nonce='old'},@{source='uwp-hooks'},@{generation=0},@{pid='123'},@{sessionVerified='true'})
foreach($change in $negativeCases) {
 $candidate=$report|ConvertTo-Json -Depth 10|ConvertFrom-Json
 foreach($key in $change.Keys){$candidate.$key=$change[$key]}
 $accepted=$false;try{$null=Assert-M92ContinuityReport $candidate $acceptance 'host-component-validation' -Script;$accepted=$true}catch{}
 if($accepted){throw 'Invalid M9.2 continuity evidence accepted'}
}
$pendingDiagnoses=@()
foreach($case in @(
 @(@{resumeHookEntered=$false},'checkpoint-complete-awaiting-resume-hook'),
 @(@{resumeHookExited=$false},'resume-hook-entered-incomplete'),
 @(@{schedulerAwake=$false},'awaiting-scheduler-wake'),
 @(@{graphicsReady=$false},'awaiting-graphics')
)) {
 $candidate=$report|ConvertTo-Json -Depth 10|ConvertFrom-Json;$candidate.sessionVerified=$false
 foreach($key in $case[0].Keys){$candidate.$key=$case[0][$key]}
 $diagnosis=Get-M92ContinuityDiagnosis $candidate
 if($diagnosis.Diagnosis -cne $case[1]) {throw 'Pending resume diagnostic misclassified'}
 $pendingDiagnoses+=$diagnosis.Diagnosis
}
$probe=[IO.Path]::GetFullPath((Join-Path $project '../MoCoLinux/.native-kernel/host/kernel_boot_probe.exe'))
$outcomes=@()
foreach($case in @(@('paused','process-restarted-before-resume'),@('entered','process-restarted-during-resume'),@('verified','previous-session-verified'))) {
 $original=if($case[0] -eq 'verified'){$frame+'.continuity.state'}else{$frame+'.continuity.'+$case[0]+'.state'}
 $state=Join-Path $work ('restart-'+$case[0]+'.state');$json=Join-Path $work ('restart-'+$case[0]+'.json')
 Copy-Item $original $state
 $p=Start-Process $probe -ArgumentList @('continuity-start',('"'+$state+'"'),('"'+$json+'"')) -WindowStyle Hidden -PassThru -RedirectStandardOutput (Join-Path $work ('restart-'+$case[0]+'.log'))
 try{if(!$p.WaitForExit(15000)){$p.Kill($true);$p.WaitForExit();throw 'Restart diagnostic timeout'};$status=$p.ExitCode}finally{$p.Dispose()}
 $next=Get-Content $json -Raw|ConvertFrom-Json
 if($status -or $next.previous.outcome -cne $case[1] -or $next.runId -ceq $report.runId -or $next.sessionVerified -or $next.sameProcessResume -or $next.previous.runId -cne $report.runId) {throw 'Process restart misclassified as retained desktop'}
 $outcomes+=[pscustomobject]@{Case=$case[0];Outcome=$next.previous.outcome;NewPid=$next.pid;NewRunId=$next.runId}
}
Copy-Item ($frame+'.continuity.json') (Join-Path $work 'm9-continuity.json')
[pscustomobject]@{Milestone='M9.2';Work=$work;ControlledLifecycle=$summary;ProcessId=$report.pid;RunId=$report.runId;SameProcessResume=$true;SchedulerWakeObserved=$true;GpuReadback=$true;RestartCases=$outcomes;NegativeReportCases=$negativeCases.Count;PendingDiagnoses=$pendingDiagnoses;HardwareExecuted=$false;PackageInstalled=$false;CertificateImported=$false} | ConvertTo-Json -Depth 8 | Set-Content (Join-Path $evidence 'm9-2-validation.json')
Write-Output 'PASS: M9.2 same-process resume diagnostics, scheduler wake, GPU readback, invalid evidence rejection and three real process restart cases. No installation.'
