#requires -Version 7.0
param([ValidateRange(1,20)][int]$Repetitions=3)
$ErrorActionPreference='Stop'
$p=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'));$runs=@()
for($i=1;$i -le $Repetitions;++$i){foreach($dynamic in @($false,$true)){foreach($software in @($false,$true)){
 & "$PSScriptRoot/Test-LinuxPreemption.ps1" -NoBuild -Dynamic:$dynamic -Software:$software *> "$p/validation/preemption-repeat-$i-$dynamic-$software.log"
 $r=Get-Content "$p/validation/preemption-$dynamic-$software.json" -Raw|ConvertFrom-Json
 if(!$r.Passed){throw 'Preemption stress failed'};$runs+=$r
}}}
[pscustomobject]@{Passed=$true;Repetitions=$Repetitions;Runs=$runs;PackageInstalled=$false;CertificateImported=$false;HardwareExecuted=$false}|ConvertTo-Json -Depth 8|Set-Content "$p/validation/preemption-stress.json"
"PASS: preemption stress; $($runs.Count) static/dynamic and native/software configurations"
