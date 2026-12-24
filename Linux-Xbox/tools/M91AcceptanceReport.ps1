function Assert-M91AcceptanceReport {
 param([Parameter(Mandatory)]$Report,[Parameter(Mandatory)][string]$Nonce,[switch]$Script)
 if($Report.schema -cne 'moco-m9-acceptance-v1' -or $Report.milestone -cne 'M9.1' -or $Report.nonce -cne $Nonce -or $Report.phase -cne 'passed' -or $Report.error -cne '') {throw 'M9.1 report schema, correlation, phase or error invalid'}
 foreach($field in @('armed','complete','passed','checkpointPassed','resumeObserved','samePidsAndTls','gpuPassed','inputPassed')) {
  if($Report.$field -isnot [bool] -or !$Report.$field) {throw "M9.1 missing evidence: $field"}
 }
 foreach($value in (@('boots','pauses','resumes','suspendHooks','resumeHooks','required','acknowledged','generation','pausedFrame','resumedFrame') | ForEach-Object {$Report.$_}) + @($Report.pids)) {
  if($value -isnot [int] -and $value -isnot [long] -and $value -isnot [uint] -and $value -isnot [ulong]) {throw 'M9.1 numeric evidence must contain integers'}
 }
 foreach($field in @('boots','pauses','resumes','suspendHooks','resumeHooks')) {if($Report.$field -ne 1) {throw "M9.1 invalid continuity: $field"}}
 if($Report.required -ne 31 -or $Report.acknowledged -ne 31 -or $Report.generation -le 0 -or $Report.pausedFrame -le 0 -or $Report.resumedFrame -le $Report.pausedFrame) {throw 'M9.1 inactive checkpoint or missing fresh frame'}
 if(@($Report.pids).Count -ne 5 -or @($Report.pids | Select-Object -Unique).Count -ne 5 -or @($Report.pids | Where-Object {$_ -le 0}).Count) {throw 'M9.1 participant PIDs invalid'}
 if($Report.hardwarePassed -isnot [bool]) {throw 'M9.1 hardware result missing'}
 if($Script) {if($Report.source -cne 'script' -or $Report.deviceFamily -cne 'Windows.Desktop' -or $Report.hardwarePassed) {throw 'Script evidence cannot approve Xbox hardware'}}
 elseif($Report.source -cne 'uwp-hooks' -or $Report.deviceFamily -cne 'Windows.Xbox' -or !$Report.hardwarePassed) {throw 'M9.1 requires actual Xbox UWP lifecycle evidence'}
 return $Report
}
