. "$PSScriptRoot/M91AcceptanceReport.ps1"
function Get-M92ContinuityDiagnosis {
 param([Parameter(Mandatory)]$Report)
 if($Report.schema -cne 'moco-m9-continuity-v1' -or $Report.milestone -cnotin @('M9.2','M9.3')) {throw 'Invalid M9 continuity diagnostic schema'}
 foreach($field in @('sessionVerified','activeCheckpoint','resumeHookEntered','resumeHookExited','schedulerAwake','graphicsReady','presentObserved')) {if($Report.$field -isnot [bool]){throw "M9.2 invalid diagnostic flag: $field"}}
 $diagnosis=if($Report.sessionVerified) {'session-verified'}
 elseif(!$Report.activeCheckpoint -and $Report.previous.outcome -in @('process-restarted-before-resume','process-restarted-during-resume')) {$Report.previous.outcome}
 elseif($Report.activeCheckpoint -and !$Report.resumeHookEntered) {'checkpoint-complete-awaiting-resume-hook'}
 elseif($Report.resumeHookEntered -and !$Report.resumeHookExited) {'resume-hook-entered-incomplete'}
 elseif($Report.resumeHookEntered -and !$Report.schedulerAwake -and $Report.activeCheckpoint) {'awaiting-scheduler-wake'}
 elseif($Report.resumeHookEntered -and (!$Report.graphicsReady -or (!$Report.presentObserved -and $Report.source -ceq 'uwp-hooks'))) {'awaiting-graphics'}
 else {'no-verified-active-session'}
 [pscustomobject]@{Diagnosis=$diagnosis;DashboardOutcome=$Report.dashboardOutcome;RunId=$Report.runId;Pid=$Report.pid;LastStage=$Report.lastStage;SessionVerified=$Report.sessionVerified;PreviousRunId=$Report.previous.runId;PreviousOutcome=$Report.previous.outcome}
}
function Assert-M92ContinuityReport {
 param([Parameter(Mandatory)]$Report,[Parameter(Mandatory)]$Acceptance,[Parameter(Mandatory)][string]$Nonce,[switch]$Script)
 $null=Assert-M91AcceptanceReport $Acceptance $Nonce -Script:$Script
 $null=Get-M92ContinuityDiagnosis $Report
 foreach($value in @($Report.pid,$Report.generation,$Report.startedTicks,$Acceptance.processId)) {if($value -isnot [int] -and $value -isnot [long] -and $value -isnot [uint] -and $value -isnot [ulong]){throw 'M9.2 numeric evidence must contain integers'}}
 if($Report.source -cne $(if($Script){'script'}else{'uwp-hooks'}) -or $Report.runId -cne $Acceptance.runId -or [string]::IsNullOrEmpty($Report.runId) -or $Report.pid -le 0 -or $Report.pid -ne $Acceptance.processId -or $Report.nonce -cne $Nonce -or $Report.generation -ne $Acceptance.generation -or $Acceptance.diagnosticVersion -cnotin @('M9.2','M9.3')) {throw 'M9.2 process identity, source, generation or correlation mismatch'}
 foreach($field in @('activeCheckpoint','resumeHookEntered','resumeHookExited','sameProcessResume','schedulerAwake','graphicsReady','gpuReadback','sessionVerified','storageHealthy')) {if($Report.$field -isnot [bool] -or !$Report.$field){throw "M9.2 missing evidence: $field"}}
 if(!$Script -and ($Report.presentObserved -isnot [bool] -or !$Report.presentObserved)) {throw 'M9.2 actual post-resume Present missing'}
 foreach($stage in @('resume.hook.enter','scheduler.wake.request','scheduler.wake.return','scheduler.awake','graphics.validate.begin','graphics.validate.exit','render.start.exit','resume.hook.exit','acceptance.passed')) {
  if(!@($Report.events | Where-Object stage -CEQ $stage).Count) {throw "M9.2 stage missing: $stage"}
 }
 $events=@($Report.events)
 for($i=1;$i -lt $events.Count;++$i) {if($events[$i].sequence -le $events[$i-1].sequence -or $events[$i].ticksMs -lt $events[$i-1].ticksMs) {throw 'M9.2 diagnostic event order invalid'}}
 return $Report
}
