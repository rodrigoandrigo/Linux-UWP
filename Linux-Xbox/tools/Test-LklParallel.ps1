#requires -Version 7.0
param([ValidateRange(1,16)][int]$Workers=8,[ValidateRange(1,100)][int]$Iterations=16,[switch]$NoBuild,[switch]$AllowFailure)
$ErrorActionPreference='Stop'
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'));$moco=[IO.Path]::GetFullPath((Join-Path $project '../MoCoLinux'));$validation=Join-Path $project 'validation'
if(!$NoBuild){& "$moco/src/colinux/os/uwp/kernel/build-host.cmd" *> "$validation/m18-host-build.log";if($LASTEXITCODE){throw 'Host build failed'}}
$source=(Get-Content "$validation/m14-all-validation.json" -Raw|ConvertFrom-Json).Work
if(!(Test-Path "$source/fat12.img") -or !(Test-Path "$source/home.img")){throw 'Run Test-FatNtfs3.ps1 first to prepare disposable filesystem fixtures'}
$work=Join-Path $validation ('m18-parallel-'+[guid]::NewGuid().ToString('N'));New-Item -ItemType Directory $work|Out-Null
$probe=Join-Path $moco '.native-kernel/host/kernel_boot_probe.exe'
$oldTls=$env:MOCO_FORCE_SOFTWARE_TLS;$oldLog=$env:MOCO_DIAGNOSTIC_LOG
try{
 $env:MOCO_FORCE_SOFTWARE_TLS='1';$env:MOCO_DIAGNOSTIC_LOG=$null
 $results=@(1..$Workers|ForEach-Object -Parallel {
  $ErrorActionPreference='Stop';$worker=$_;$directory=Join-Path $using:work "worker-$worker";New-Item -ItemType Directory $directory|Out-Null
  $source=$using:source;$probe=$using:probe;Copy-Item "$source/home.img" "$directory/home.img";Copy-Item "$source/fat12.img" "$directory/fat12.img"
  $commands=Join-Path $directory 'commands.txt';[IO.File]::WriteAllText($commands,"exec /home/apps/volume/program remount vfat`n")
  for($i=0;$i -lt $using:Iterations;$i++){
   $stdout=Join-Path $directory "$i.log";$stderr=Join-Path $directory "$i.stderr"
   $arguments=@('script-volume',"$directory/home.img",$commands,"$directory/fat12.img",'auto','rw')|ForEach-Object{'"'+$_+'"'}
   $p=Start-Process $probe -ArgumentList $arguments -WindowStyle Hidden -PassThru -RedirectStandardOutput $stdout -RedirectStandardError $stderr
   try{if(!$p.WaitForExit(30000)){$p.Kill($true);$p.WaitForExit();$status=-1}else{$status=$p.ExitCode}}finally{$p.Dispose()}
   $text=Get-Content $stdout -Raw
   $releases=0;if($text -match 'CPU_HANDOFF_RECOVERY releases=([0-9]+)'){$releases=[int64]$Matches[1]}
   [pscustomobject]@{Worker=$worker;Iteration=$i;Status=$status;NoHandoffReleases=$releases;Passed=($status -eq 0 -and $text.Contains('SCRIPT status=0; exit=0;') -and $text.Contains('volume Linux remount ro/rw and syncfs OK') -and $text.Contains('unmount=0; sync=0; flush=0; signal=0;') -and !$text.Contains('PANIC'));Log=$stdout}
  }
 } -ThrottleLimit $Workers)
 $failures=@($results|Where-Object {!$_.Passed})
 [pscustomobject]@{Milestone='M18';Passed=($failures.Count -eq 0);Workers=$Workers;Iterations=$Iterations;Completed=$results.Count;NoHandoffReleases=($results|Measure-Object NoHandoffReleases -Sum).Sum;Work=$work;Failures=$failures;Cases=$results;KernelObjectSha256=(Get-FileHash "$moco/.native-kernel/build-lkl-native/lkl-msvc.obj").Hash;HardwareExecuted=$false;PackageInstalled=$false;CertificateImported=$false}|ConvertTo-Json -Depth 8|Set-Content "$validation/m18-parallel-validation.json"
 Write-Output "LKL parallel: $($results.Count) processes, $($failures.Count) failures; evidence=$work"
 if($failures.Count -and !$AllowFailure){throw 'Parallel LKL regression failed'}
}finally{$env:MOCO_FORCE_SOFTWARE_TLS=$oldTls;$env:MOCO_DIAGNOSTIC_LOG=$oldLog}
