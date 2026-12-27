#requires -Version 7.0
param([switch]$NoBuild,[ValidateRange(1,50)][int]$Repetitions=10)
$ErrorActionPreference='Stop'
$p=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'));$m="$p/../MoCoLinux"
if(!$NoBuild){& "$m/src/colinux/os/uwp/kernel/build-host.cmd" *> "$p/validation/pool-host-build.log";if($LASTEXITCODE){throw 'Host build failed'}}
$runs=@()
for($i=1;$i -le $Repetitions;++$i){foreach($software in @($false,$true)){
 & "$PSScriptRoot/Test-M363Acceptance.ps1" -Software:$software *> "$p/validation/pool-repeat-$i-$software.log"
 $r=Get-Content "$p/validation/pool-$(if($software){'software'}else{'native'})-acceptance.json" -Raw|ConvertFrom-Json
 if(!$r.Passed){throw "Worker pool failed iteration $i; software=$software"};$runs+=$r
}}
[pscustomobject]@{Milestone='M36.4';Passed=$true;Repetitions=$Repetitions;Runs=$runs;ProbeSha256=(Get-FileHash "$m/.native-kernel/host/kernel_boot_probe.exe").Hash;Scope='two concurrent Linux tasks, shared VM, private TLS, 20000 shared atomic increments and three-participant pthread barrier';PackageInstalled=$false;CertificateImported=$false;HardwareExecuted=$false}|ConvertTo-Json -Depth 6|Set-Content "$p/validation/pool-repetitions.json"
"PASS: worker pool; $($runs.Count) native/software TLS rendezvous runs"
