#requires -Version 7.0
param([string]$ReportPath,[string]$Nonce)
$ErrorActionPreference='Stop'
. "$PSScriptRoot/M91AcceptanceReport.ps1"
if($ReportPath) {
 if(!$Nonce) {throw 'Supply the expected nonce to reject stale reports'}
 $null=Assert-M91AcceptanceReport (Get-Content $ReportPath -Raw | ConvertFrom-Json) $Nonce
 Write-Output 'PASS: Xbox M9.1 active desktop suspension/resume report'
 return
}
$valid=@{schema='moco-m9-acceptance-v1';milestone='M9.1';nonce='current-test';deviceFamily='Windows.Xbox';source='uwp-hooks';phase='passed';armed=$true;complete=$true;passed=$true;hardwarePassed=$true;checkpointPassed=$true;resumeObserved=$true;samePidsAndTls=$true;gpuPassed=$true;inputPassed=$true;generation=1;required=31;acknowledged=31;suspendHooks=1;resumeHooks=1;boots=1;pauses=1;resumes=1;pids=@(1001,1003,1004,1005,1002);pausedFrame=10;resumedFrame=11;error=''}
$cases=@(@{},@{nonce='old'},@{generation=0},@{acknowledged=15},@{required=0},@{boots=2},@{pauses=0},@{resumeHooks=0},@{suspendHooks=2},@{samePidsAndTls=$false},@{gpuPassed=$false},@{inputPassed=$false},@{resumedFrame=10},@{pids=@(1,1,1,1,1)},@{complete=$false},@{passed='true'},@{deviceFamily='Windows.Desktop'},@{source='script'},@{hardwarePassed=$false},@{error='checkpoint failed'},@{phase='armed'},@{boots='1'},@{generation=$true},@{resumedFrame='zzz'})
for($i=0;$i -lt $cases.Count;++$i) {
 $candidate=$valid.Clone();foreach($key in $cases[$i].Keys){$candidate[$key]=$cases[$i][$key]}
 $accepted=$false;try {$null=Assert-M91AcceptanceReport ([pscustomobject]$candidate) 'current-test';$accepted=$true}catch{}
 if($accepted -ne ($i -eq 0)) {throw "Unexpected M9.1 report result: case $i"}
}
$scriptCase=$valid.Clone();$scriptCase.source='script';$scriptCase.deviceFamily='Windows.Desktop';$scriptCase.hardwarePassed=$false
$null=Assert-M91AcceptanceReport ([pscustomobject]$scriptCase) 'current-test' -Script
Write-Output "PASS: $($cases.Count) M9.1 report cases and explicit script/hardware separation"
