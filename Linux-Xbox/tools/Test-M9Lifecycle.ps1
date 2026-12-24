#requires -Version 7.0
param([switch]$NoBuild,[switch]$NativeTls)
$ErrorActionPreference='Stop'
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'));$moco=[IO.Path]::GetFullPath((Join-Path $project '../MoCoLinux'))
$evidence=Join-Path $project 'validation'
if(!$NoBuild) {
 & "$PSScriptRoot/Build-LinuxCompositor.ps1" -NoBuildDependencies *> (Join-Path $evidence 'm9-frontend-build.log')
 & (Join-Path $moco 'src/colinux/os/uwp/kernel/build-host.cmd') *> (Join-Path $evidence 'm9-host-build.log')
 if($LASTEXITCODE) {throw 'M9 host build failed'}
 & "$PSScriptRoot/Test-NativeHost.cmd" *> (Join-Path $evidence 'm9-components.log')
 if($LASTEXITCODE) {throw 'M9 lifecycle component cases failed'}
}
$work=Join-Path $evidence ('m9-'+[guid]::NewGuid().ToString('N'));New-Item -ItemType Directory $work | Out-Null
$disk=Join-Path $work 'session.img';$frame=Join-Path $work 'desktop.bgra';$log=Join-Path $work 'runtime.jsonl'
$probe=Join-Path $moco '.native-kernel/host/kernel_boot_probe.exe';$loader=Join-Path $moco '.native-kernel/musl-shared/lib/libc.so'
$previousBackend=$env:MOCO_FORCE_SOFTWARE_TLS;$previousLog=$env:MOCO_DIAGNOSTIC_LOG;$previousFrame=$env:MOCO_COMPOSITOR_FRAME
try {
 if($NativeTls) {$env:MOCO_FORCE_SOFTWARE_TLS=$null} else {$env:MOCO_FORCE_SOFTWARE_TLS='1'}
 $env:MOCO_DIAGNOSTIC_LOG=$log
 $arguments=@('desktop-lifecycle',$disk,$loader,($loader+'.moco'),(Join-Path $project 'Assets/LinuxGraphics'),$frame,(Join-Path $project 'Assets/LinuxUserspace/busybox.elf'),(Join-Path $project 'Assets/LinuxHomeSeed.img')) | ForEach-Object {'"'+$_+'"'}
 $out=Join-Path $work 'desktop.log';$err=Join-Path $work 'stderr.log'
 $p=Start-Process $probe -ArgumentList $arguments -WindowStyle Hidden -PassThru -RedirectStandardOutput $out -RedirectStandardError $err
 try {if(!$p.WaitForExit(90000)) {$p.Kill($true);$p.WaitForExit();throw 'M9 active desktop timed out'};$status=$p.ExitCode} finally {$p.Dispose()}
 $text=Get-Content $out -Raw
 $backend=if($NativeTls){'native'}else{'software'}
 if(!$text.Contains("M8 backend=$backend;")) {throw "Requested TLS backend was not used: $backend"}
 foreach($marker in @('M9 boots=1; pauses=2; resumes=2; error=0','DESKTOP status=0; exit=0; stage=10; capture=1;','captures=3;','busybox-cat-ok','session: all applications and services reaped')) {
  if($status -or !$text.Contains($marker)) {Get-Content $out -Tail 45 | Out-Host;throw "M9 active desktop failed: $marker"}
 }
 $records=@(Get-Content $log | ForEach-Object {$_|ConvertFrom-Json})
 if(@($records | Where-Object {$_.message.StartsWith('M9 verified paused generation=')}).Count -ne 2 -or @($records | Where-Object {$_.message.StartsWith('M9 resume verified cycle=')}).Count -ne 2) {throw 'Both lifecycle cycles must be observed'}
 if(@($records | Where-Object {$_.message.StartsWith('WARP shared GPU readback PASS')}).Count -ne 3) {throw 'Initial and both resumed GPU captures required'}
 $snapshot=$frame+'.checkpoint.img'
 & "$PSScriptRoot/Test-LinuxHomeImage.ps1" -ImagePath $snapshot | Out-Host
 $commands=Join-Path $work 'verify-checkpoint.txt';[IO.File]::WriteAllText($commands,"cat /home/.local/state/moco/recovery.txt`ncat /home/Documents/note.txt`ncat /home/.config/moco/session.conf`nexit`n")
 $verify=Join-Path $work 'checkpoint.log'
 $env:MOCO_DIAGNOSTIC_LOG=Join-Path $work 'checkpoint-runtime.jsonl'
 $p=Start-Process $probe -ArgumentList @('script',('"'+$snapshot+'"'),('"'+$commands+'"')) -WindowStyle Hidden -PassThru -RedirectStandardOutput $verify -RedirectStandardError (Join-Path $work 'checkpoint-stderr.log')
 try {if(!$p.WaitForExit(30000)) {$p.Kill($true);$p.WaitForExit();throw 'Checkpoint verification timeout'};$status=$p.ExitCode} finally {$p.Dispose()}
 $saved=(Get-Content $verify -Raw).Replace("`r",'')
 $env:MOCO_DIAGNOSTIC_LOG=$log
 if($status -or !$saved.Contains("linux`$ cat /home/.local/state/moco/recovery.txt`ndesktop persist ok`nunsaved draft") -or !$saved.Contains("linux`$ cat /home/.config/moco/session.conf`nlight") -or !$saved.Contains('SCRIPT status=0; exit=0;')) {throw 'Active-session checkpoint was not durable before logout'}
 $documentCommand="linux`$ cat /home/Documents/note.txt`n";$start=$saved.IndexOf($documentCommand)
 if($start -lt 0) {throw 'Saved document not read from checkpoint'}
 $start+=$documentCommand.Length;$end=$saved.IndexOf("linux`$ cat /home/.config/moco/session.conf",$start)
 if($end -le $start -or $saved.Substring($start,$end-$start).Trim() -cne 'desktop persist ok') {throw 'Checkpoint overwrote the saved document with the unsaved draft'}
 $env:MOCO_COMPOSITOR_FRAME=$frame+'.resumed2.bgra'
 & (Join-Path $project 'x64/HostTests/host_tests.exe') *> (Join-Path $evidence 'm9-resumed-components.log')
 if($LASTEXITCODE) {throw 'Resumed composed frame/component tests failed'}
 $report=[pscustomobject]@{Milestone='M9';TlsBackend=$backend;DesktopBoots=1;PauseResumeCycles=2;Participants=5;SamePidsAndTls=$true;InputReleasedAndUsable=$true;GpuReadbacks=3;DirtyDraftCheckpointDurable=$true;PausedFrameStable=$true;Checkpoint=$snapshot;Work=$work;HardwareExecuted=$false;PackageInstalled=$false;CertificateImported=$false}
 $report | ConvertTo-Json | Set-Content (Join-Path $evidence 'm9-validation.json')
 $report | ConvertTo-Json | Set-Content (Join-Path $evidence "m9-$backend-validation.json")
 $report | ConvertTo-Json | Set-Content (Join-Path $work 'm9-validation.json')
} finally {$env:MOCO_FORCE_SOFTWARE_TLS=$previousBackend;$env:MOCO_DIAGNOSTIC_LOG=$previousLog;$env:MOCO_COMPOSITOR_FRAME=$previousFrame}
Write-Output 'PASS: M9 active desktop checkpoint, two pause/resume cycles, same PIDs/TLS and one boot, input reset, fresh GPU frames and durable draft before logout. No package installation.'
