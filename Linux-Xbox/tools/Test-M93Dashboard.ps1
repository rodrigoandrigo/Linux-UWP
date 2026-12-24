#requires -Version 7.0
param([switch]$NoBuild,[switch]$NoRun,[string]$CollectionPath)
$ErrorActionPreference='Stop'
. "$PSScriptRoot/M92ContinuityReport.ps1"
function Test-M93Collection([string]$Path) {
 $manifest=Get-Content (Join-Path $Path 'collection.json') -Raw|ConvertFrom-Json
 if($manifest.schema -cne 'moco-m93-collection-v1' -or !$manifest.complete -or !$manifest.snapshotOnly) {throw 'Incomplete dashboard collection'}
 foreach($file in $manifest.files) {
  if($file.name -match '[/\\:]' -or $file.name -in @('.','..') -or !$file.copied) {throw 'Invalid collection entry'}
  $local=Get-Item -LiteralPath (Join-Path $Path $file.name)
  if($local.Length -ne $file.bytes){throw 'Collection file size mismatch'}
 }
 foreach($name in @('m9-continuity.json','linux-runtime.jsonl')) {if(!(Test-Path (Join-Path $Path $name))){throw 'Collection evidence missing'}}
 return $manifest
}
if($CollectionPath) {
 $manifest=Test-M93Collection $CollectionPath
 $report=Get-Content (Join-Path $CollectionPath 'm9-continuity.json') -Raw|ConvertFrom-Json
 Get-M92ContinuityDiagnosis $report | Format-List | Out-Host
 Write-Output "Collection complete: $($manifest.files.Count) files. Collection alone does not approve Xbox acceptance."
 return
}
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'));$evidence=Join-Path $project 'validation'
if(!$NoRun) {& "$PSScriptRoot/Test-M9Lifecycle.ps1" -Dashboard -NoBuild:$NoBuild *> (Join-Path $evidence 'm9-3-lifecycle.log')}
$summary=Get-Content (Join-Path $evidence 'm9-3-validation.json') -Raw|ConvertFrom-Json
$work=$summary.Work;$collection=Join-Path $work 'collection';$manifest=Test-M93Collection $collection
$report=Get-Content (Join-Path $collection 'm9-continuity.json') -Raw|ConvertFrom-Json
$acceptance=Get-Content (Join-Path $collection 'm9-acceptance.json') -Raw|ConvertFrom-Json
$null=Assert-M92ContinuityReport $report $acceptance 'host-component-validation' -Script
if(!$report.departureRequested -or !$report.returnConfirmed -or !$report.hiddenObserved -or !$report.visibleAgain -or $report.dashboardOutcome -cne 'same-process-resume-observed' -or $manifest.runId -cne $report.runId) {throw 'Controlled dashboard transition missing'}
$records=@(Get-Content (Join-Path $work 'linux-runtime.jsonl') | ForEach-Object {$_|ConvertFrom-Json})
foreach($marker in @('M9.3 console UTF-8 response and desktop launch PASS','M9.3 dashboard collection PASS','M9.3 BusyBox PTY UTF-8 response and rendered frame PASS')) {if(!@($records|Where-Object message -CEQ $marker).Count){throw "Missing flow evidence: $marker"}}
& C:/msys64/ucrt64/bin/python.exe "$PSScriptRoot/test_m93_unicode.py" $work
if($LASTEXITCODE){throw 'Portuguese console/render validation failed'}
$probe=[IO.Path]::GetFullPath((Join-Path $project '../MoCoLinux/.native-kernel/host/kernel_boot_probe.exe'))
$state=Join-Path $work 'm93-restart.state';$nextPath=Join-Path $work 'm93-restart.json'
Copy-Item (Join-Path $work 'desktop.bgra.continuity.paused.state') $state -Force
$p=Start-Process $probe -ArgumentList @('continuity-start',('"'+$state+'"'),('"'+$nextPath+'"')) -WindowStyle Hidden -PassThru -RedirectStandardOutput (Join-Path $work 'm93-restart.log')
try {if(!$p.WaitForExit(15000)){$p.Kill($true);$p.WaitForExit();throw 'Restart timeout'};$status=$p.ExitCode}finally{$p.Dispose()}
$next=Get-Content $nextPath -Raw|ConvertFrom-Json
if($status -or $next.runId -ceq $report.runId -or $next.dashboardOutcome -cne 'new-process-after-dashboard-request' -or $next.sessionVerified) {throw 'New launch misclassified as resume'}
[pscustomobject]@{Milestone='M9.3';Work=$work;ControlledLifecycle=$summary;Collection=$collection;CollectionFiles=$manifest.files.Count;DashboardOutcome=$report.dashboardOutcome;NewLaunchOutcome=$next.dashboardOutcome;Unicode=(Get-Content (Join-Path $work 'unicode-validation.json') -Raw|ConvertFrom-Json);HardwareExecuted=$false;PackageInstalled=$false;CertificateImported=$false}|ConvertTo-Json -Depth 8|Set-Content (Join-Path $evidence 'm9-3-dashboard-validation.json')
Write-Output 'PASS: M9.3 controlled dashboard collection, fresh launch distinction, console response, real desktop launch and Portuguese glyph pixels. No installation.'
