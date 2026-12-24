#requires -Version 7.0
param([switch]$NoBuild,[ValidateSet('All','signal','signal-fork','signal-thread','inotify','inotify-fork','exec','capacity','threads','epoll','cross-signals')][string]$Case='All')
$ErrorActionPreference='Stop'
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$moco=[IO.Path]::GetFullPath((Join-Path $project '../MoCoLinux'))
$validation=Join-Path $project 'validation'
if(!$NoBuild) {
 & "$moco/src/colinux/os/uwp/kernel/build-host.cmd" *> "$validation/m10-host-build.log";if($LASTEXITCODE){throw 'Native host build failed'}
 & "$PSScriptRoot/Test-NativeHost.cmd" *> "$validation/m10-components.log";if($LASTEXITCODE){throw 'Component tests failed'}
}
$config=Get-Content "$moco/.native-kernel/build-lkl-native/.config" -Raw
foreach($option in @('SIGNALFD','INOTIFY_USER','EPOLL','EVENTFD')) {if($config -notmatch "(?m)^CONFIG_$option=y`r?$"){throw "Kernel option missing: $option"}}
$work=Join-Path $validation ('m10-notifications-'+[guid]::NewGuid().ToString('N'));New-Item -ItemType Directory $work|Out-Null
$image=Join-Path $work 'home.img';Copy-Item "$project/Assets/LinuxHomeSeed.img" $image
$probe=Join-Path $moco '.native-kernel/host/kernel_boot_probe.exe'
function Invoke-Probe($arguments,$name,$timeout=120000) {
 $stdout=Join-Path $work ($name+'.log');$stderr=Join-Path $work ($name+'.stderr')
 $quoted=@($arguments|ForEach-Object {'"'+$_+'"'})
 $process=Start-Process $probe -ArgumentList $quoted -WindowStyle Hidden -PassThru -RedirectStandardOutput $stdout -RedirectStandardError $stderr
 try {if(!$process.WaitForExit($timeout)){$process.Kill($true);$process.WaitForExit();throw "Probe timeout: $name"};$status=$process.ExitCode}finally{$process.Dispose()}
 $text=Get-Content $stdout -Raw
 if($status){Get-Content $stdout -Tail 35|Out-Host;throw "Probe failed: $name status=$status"}
 $text
}
$previousTls=$env:MOCO_FORCE_SOFTWARE_TLS;$previousLog=$env:MOCO_DIAGNOSTIC_LOG
try {
 $env:MOCO_FORCE_SOFTWARE_TLS='1';$results=@();$installed=@{}
 $cases=if($Case -eq 'All'){@('signal','signal-fork','signal-thread','inotify','inotify-fork','exec','capacity','threads','epoll','cross-signals')}else{@($Case)}
 foreach($kind in $cases) {
  $name=if($kind -in @('capacity','threads','epoll','cross-signals')){$kind}else{'notifications'}
  $source=switch($name){'capacity'{'task_capacity_test.c'};'threads'{'thread_test.c'};'epoll'{'epoll_test.c'};'cross-signals'{'cross_signal_test.c'};default{'notifications_test.c'}}
  if(!$installed.ContainsKey($name)) {
   $artifact=& "$PSScriptRoot/Build-LinuxProgram.ps1" -Source "$moco/src/colinux/os/uwp/user/programs/$source" -Name $name -OutputDirectory "$work/$name" -Libc
   $env:MOCO_DIAGNOSTIC_LOG=Join-Path $work ($name+'-prepare.jsonl')
   $null=Invoke-Probe @('install',$image,$artifact.ElfPath,$artifact.ProfilePath,$name) ($name+'-prepare')
   $installed[$name]=$true
  }
  $argument=if($name -eq 'notifications'){' '+$kind}else{''}
  $commands=Join-Path $work ($kind+'.txt');[IO.File]::WriteAllText($commands,"exec /home/apps/$name/program$argument`n")
  $env:MOCO_DIAGNOSTIC_LOG=Join-Path $work ($kind+'.jsonl')
  $text=Invoke-Probe @('script',$image,$commands) $kind 180000
  if(!$text.Contains('SCRIPT status=0; exit=0;') -or !$text.Contains('unmount=0; sync=0; flush=0; signal=0;') -or $text.Contains('FAIL')){throw "Incomplete or failed case: $kind"}
  $marker=switch($name){'capacity'{'capacity: 16 concurrent child processes'};'threads'{'threads: fork after last join preserves process isolation and wait OK'};'epoll'{'epoll: inherited registrations, native exec and CLOEXEC OK'};'cross-signals'{'cross-signals:'};default{'notifications:'}}
  if(!$text.Contains($marker)){Get-Content "$work/$kind.log" -Tail 35|Out-Host;throw "Missing evidence: $kind ($marker)"}
  $results+=[pscustomobject]@{Case=$kind;Passed=$true;Log=(Join-Path $work ($kind+'.log'));SoftwareTls=$true}
  Write-Output "PASS: M10 $kind"
 }
 & "$PSScriptRoot/Test-LinuxHomeImage.ps1" -ImagePath $image|Out-Host
 [pscustomobject]@{Milestone='M10';Passed=$true;Case=$Case;Work=$work;TaskLimit=64;ForkSnapshotAdmissionBudgetMiB=512;Cases=$results;HardwareExecuted=$false;PackageInstalled=$false;CertificateImported=$false}|ConvertTo-Json -Depth 7|Set-Content "$validation/m10-$($Case.ToLower())-validation.json"
}finally{$env:MOCO_FORCE_SOFTWARE_TLS=$previousTls;$env:MOCO_DIAGNOSTIC_LOG=$previousLog}
