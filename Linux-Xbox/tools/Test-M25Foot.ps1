#requires -Version 7.0
param([switch]$NoBuild)
$ErrorActionPreference='Stop'
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'));$moco=[IO.Path]::GetFullPath((Join-Path $project '../MoCoLinux'));$v=Join-Path $project 'validation'
if(!$NoBuild){& "$moco/src/colinux/os/uwp/kernel/build-host.cmd" *> "$v/m25-host-build.log";if($LASTEXITCODE){throw 'Host build failed'}}
$work=Join-Path $v ('m25-foot-'+[guid]::NewGuid().ToString('N'));New-Item -ItemType Directory $work|Out-Null
$image="$work/home.img";Copy-Item "$project/Assets/LinuxHomeSeed.img" $image
$oldTls=$env:MOCO_FORCE_SOFTWARE_TLS;$oldLog=$env:MOCO_DIAGNOSTIC_LOG;$oldCommand=$env:MOCO_FOOT_TEST_COMMAND;$oldAuto=$env:MOCO_FOOT_AUTOSTART
try{
 $env:MOCO_FORCE_SOFTWARE_TLS='1';$env:MOCO_FOOT_TEST_COMMAND=$null;$env:MOCO_FOOT_AUTOSTART=$null;$runs=@()
 for($cycle=1;$cycle -le 2;$cycle++){
  $env:MOCO_DIAGNOSTIC_LOG="$work/runtime-$cycle.jsonl";$loader="$moco/.native-kernel/musl-shared/lib/libc.so";$frame="$work/foot-$cycle.bgra"
  $arguments=@('foot-m25',$image,$loader,($loader+'.moco'),"$project/Assets/LinuxGraphics",$frame,"$project/Assets/LinuxUserspace/busybox.elf")|ForEach-Object{'"'+$_+'"'}
  $p=Start-Process "$moco/.native-kernel/host/kernel_boot_probe.exe" -ArgumentList $arguments -WindowStyle Hidden -PassThru -RedirectStandardOutput "$work/foot-$cycle.log" -RedirectStandardError "$work/foot-$cycle.stderr"
  try{if(!$p.WaitForExit(150000)){$p.Kill($true);$p.WaitForExit();throw "M25 Foot timed out; $work"};$status=$p.ExitCode;$owner=$p.Id}finally{$p.Dispose()}
  $text=Get-Content "$work/foot-$cycle.log" -Raw
  $markers=@('FOOT status=0; exit=0; mapped=1; capture=1; lifecycle=1; resized=1;','Stopped','Running','m25-fg-after-int','m25-job-collected','m25-reopened','session: reaped foot status=0')
  foreach($marker in $markers){if(!$text.Contains($marker)){Get-Content "$work/foot-$cycle.log" -Tail 75|Out-Host;throw "Missing M25 Foot evidence: $marker; exit=$status; $work"}}
  if($status -or $text.Contains('shutdown deadline') -or $text.Contains('LKL HOST PANIC')){throw "M25 Foot failed: $status; $work"}
  $before=[regex]::Match($text,'(?m)^shell-before=(\d+)\r?$').Groups[1].Value;$after=[regex]::Match($text,'(?m)^shell-after=(\d+)\r?$').Groups[1].Value
  if(!$before -or $before -ne $after){throw 'Shell PID changed during resume'}
  $trace=Get-Content "$work/runtime-$cycle.jsonl" -Raw
  if(!$trace.Contains("deliver pid=$before signal=28")){throw 'SIGWINCH was not delivered to the actual shell/line-editor handler'}
  $jobFile=[regex]::Match($text,'linux\$ cat /home/m25-jobs.txt\r?\n(.*?)linux\$ cat /home/m25-edit.txt',[Text.RegularExpressions.RegexOptions]::Singleline).Groups[1].Value
  if(!$jobFile.Contains('Stopped') -or [regex]::Matches($jobFile,'Running').Count -lt 3){throw 'Stopped/running job states were not preserved through the checkpoint'}
  # Match file contents after the native cat, not command echoes in history.
  $edit=[regex]::Match($text,'linux\$ cat /home/m25-edit.txt\r?\n(.*?)linux\$ cat /home/\.ash_history',[Text.RegularExpressions.RegexOptions]::Singleline).Groups[1].Value
  foreach($marker in @('edit-ok','complete-ok')){if(!$edit.Contains($marker)){throw "Editing/completion missing: $marker; $work"}}
  if([regex]::Matches($edit,'(?m)^history-ok\r?$').Count -ne 2){throw "Up-arrow history was not executed twice; $work"}
  if(!$text.Contains('echo complete-ok >> /home/m25-edit.txt')){throw 'History was not saved on EOF'}
  if($cycle -eq 2 -and !$text.Contains('session: restored Foot launcher preference')){throw 'Desktop reconstruction did not preserve the existing disk preference'}
  & "$PSScriptRoot/Test-LinuxHomeImage.ps1" -ImagePath $image|Out-Host
  $runs+=[pscustomobject]@{Cycle=$cycle;HostPid=$owner;ShellPid=$before;Log="$work/foot-$cycle.log";Frame=$frame;Passed=$true}
 }
 [pscustomobject]@{Milestone='M25';Passed=$true;Work=$work;Runs=$runs;InteractiveJobs=$true;KernelTtySignals=$true;LineEditingHistoryCompletion=$true;CheckpointActiveJob=$true;ReopenSameDisk=$true;HardwareExecuted=$false;AppContainerExecuted=$false;PackageInstalled=$false;CertificateImported=$false}|ConvertTo-Json -Depth 5|Set-Content "$v/m25-foot-validation.json"
 Write-Output "PASS: M25 real Foot/ash jobs, Ctrl+Z/bg/fg/Ctrl+C, active-job checkpoint, editing/history/completion/EOF and same-disk reopen; $work"
}finally{$env:MOCO_FORCE_SOFTWARE_TLS=$oldTls;$env:MOCO_DIAGNOSTIC_LOG=$oldLog;$env:MOCO_FOOT_TEST_COMMAND=$oldCommand;$env:MOCO_FOOT_AUTOSTART=$oldAuto}
