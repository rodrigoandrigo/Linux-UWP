$ErrorActionPreference='Stop'
. (Join-Path $PSScriptRoot 'XboxAcceptanceReport.ps1')
$valid=@{schema='moco-xbox-acceptance-v1';nonce='m6-test';phase='initial';complete=$true;functionalPassed=$true;hardwareFunctionalPassed=$true;gpuPassed=$true;smokePassed=$true;fsgsbase=$true;lifecycleStable=$true;deviceFamily='Windows.Xbox';kernelStatus=0;terminalExit=0;halt=0;mount=0;unmount=0;sync=0;flush=0;logErrors=0;logCallbacks=100;logRecords=100;memoryLimitBefore=1024;memoryLimitAfter=1024;memoryAfter=512;acceptanceComplete=$false;manualGates=@('suspend-resume','memory-pressure','long-soak','physical-input')}
$valid.memoryBefore=256
$cases=@(@{},@{nonce='old'},@{phase='persistence'},@{deviceFamily='Windows.Desktop'},@{complete=$false},@{functionalPassed=$false},@{gpuPassed=$false},@{logCallbacks=0},@{logErrors=1},@{memoryAfter=2048},@{lifecycleStable=$false},@{acceptanceComplete=$true},@{manualGates=@()},@{halt=-5},@{memoryBefore=0},@{functionalPassed='true'})
for($i=0;$i -lt $cases.Count;++$i) {
 $candidate=$valid.Clone();foreach($key in $cases[$i].Keys){$candidate[$key]=$cases[$i][$key]}
 $accepted=$false;try{$null=Assert-XboxAcceptanceReport ([pscustomobject]$candidate) 'm6-test' 'initial';$accepted=$true}catch{}
 if($accepted -ne ($i -eq 0)){throw "Unexpected acceptance report result: case $i"}
}
Write-Output "PASS: $($cases.Count) acceptance report cases; stale/non-Xbox/failure/lifecycle/budget rejection; manual gates retained."
$software=$valid.Clone();$software.runtimeVersion='M8';$software.tlsBackend='software';$software.fsgsbase=$false;$software.softwareTlsInstructions=123
$null=Assert-XboxAcceptanceReport ([pscustomobject]$software) 'm6-test' 'initial'
$software.softwareTlsInstructions=0;$rejected=$false
try {$null=Assert-XboxAcceptanceReport ([pscustomobject]$software) 'm6-test' 'initial'} catch {$rejected=$true}
if(!$rejected) {throw 'Software backend accepted without execution evidence'}
$software.tlsBackend='native';$software.softwareTlsInstructions=123;$rejected=$false
try {$null=Assert-XboxAcceptanceReport ([pscustomobject]$software) 'm6-test' 'initial'} catch {$rejected=$true}
if(!$rejected) {throw 'Native backend accepted without FS capability'}
Write-Output 'PASS: M8 software fallback without FSGSBASE, missing-counter rejection and native-capability rejection.'
