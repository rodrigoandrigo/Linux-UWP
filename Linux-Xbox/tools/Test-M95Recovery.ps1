#requires -Version 7.0
param([switch]$NoBuild)
$ErrorActionPreference='Stop'
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$moco=[IO.Path]::GetFullPath((Join-Path $project '../MoCoLinux'))
$evidence=Join-Path $project 'validation'
if(!$NoBuild) {
 & "$moco/src/colinux/os/uwp/user/programs/Build-Terminal.ps1" *> "$evidence/m9-5-terminal-build.log"
 & "$PSScriptRoot/Build-LinuxCompositor.ps1" -NoBuildDependencies *> "$evidence/m9-5-frontend-build.log"
 & "$moco/src/colinux/os/uwp/kernel/build-host.cmd" *> "$evidence/m9-5-host-build.log";if($LASTEXITCODE){throw 'Host build failed'}
 & "$PSScriptRoot/Test-NativeHost.cmd" *> "$evidence/m9-5-components.log";if($LASTEXITCODE){throw 'Components failed'}
}
$work=Join-Path $evidence ('m9-5-recovery-'+[guid]::NewGuid().ToString('N'));New-Item -ItemType Directory $work|Out-Null
$backend=$env:MOCO_FORCE_SOFTWARE_TLS;$diagnostic=$env:MOCO_DIAGNOSTIC_LOG
$probe=Join-Path $moco '.native-kernel/host/kernel_boot_probe.exe'
$disk=Join-Path $work 'session.img';$seedFrame=Join-Path $work 'checkpoint.bgra'
$loader=Join-Path $moco '.native-kernel/musl-shared/lib/libc.so'
function Start-Probe($arguments,$name) {
 $quoted=@($arguments|ForEach-Object {'"'+$_+'"'})
 Start-Process $probe -ArgumentList $quoted -WindowStyle Hidden -PassThru -RedirectStandardOutput (Join-Path $work ($name+'.log')) -RedirectStandardError (Join-Path $work ($name+'.stderr'))
}
function Wait-Probe($process) {
 try {if(!$process.WaitForExit(60000)){$process.Kill($true);$process.WaitForExit();throw 'Recovery probe timeout'};$process.ExitCode}finally{$process.Dispose()}
}
function Read-LiveLog($path) {
 $stream=[IO.FileStream]::new($path,[IO.FileMode]::Open,[IO.FileAccess]::Read,[IO.FileShare]::ReadWrite -bor [IO.FileShare]::Delete)
 $reader=[IO.StreamReader]::new($stream)
 try {$reader.ReadToEnd()}finally{$reader.Dispose()}
}
try {
 $env:MOCO_FORCE_SOFTWARE_TLS='1';$env:MOCO_DIAGNOSTIC_LOG=Join-Path $work 'seed-runtime.jsonl'
 $args=@('desktop-recovery-seed',$disk,$loader,($loader+'.moco'),(Join-Path $project 'Assets/LinuxGraphics'),$seedFrame,(Join-Path $project 'Assets/LinuxUserspace/busybox.elf'),(Join-Path $project 'Assets/LinuxHomeSeed.img'))
 $p=Start-Probe $args 'seed'
 try {
  $ready=$false;$deadline=[DateTime]::UtcNow.AddSeconds(90)
  while([DateTime]::UtcNow -lt $deadline -and !$p.HasExited) {
   if((Test-Path $env:MOCO_DIAGNOSTIC_LOG) -and (Read-LiveLog $env:MOCO_DIAGNOSTIC_LOG).Contains('M95_CHECKPOINT_READY')){$ready=$true;break}
   Start-Sleep -Milliseconds 200
  }
  if(!$ready){Get-Content "$work/seed.log" -Tail 35|Out-Host;throw 'Producer did not reach flushed checkpoint'}
  $producerPid=$p.Id
 }finally{if(!$p.HasExited){$p.Kill($true);$p.WaitForExit()};$p.Dispose()}
 & "$PSScriptRoot/Test-LinuxHomeImage.ps1" -ImagePath $disk|Out-Host
 $original=Get-Item $disk;$created=$original.CreationTimeUtc;$size=$original.Length
 $env:MOCO_DIAGNOSTIC_LOG=Join-Path $work 'recovery-runtime.jsonl';$frame=Join-Path $work 'recovered.bgra'
 $args=@('desktop-recover',$disk,$loader,($loader+'.moco'),(Join-Path $project 'Assets/LinuxGraphics'),$frame,(Join-Path $project 'Assets/LinuxUserspace/busybox.elf'),($seedFrame+'.continuity.paused.state'))
 $status=Wait-Probe (Start-Probe $args 'recovery')
 $report=Get-Content ($frame+'.recovery.json') -Raw|ConvertFrom-Json
 if($status -or !$report.passed){Get-Content "$work/recovery.log" -Tail 60|Out-Host;throw 'Desktop recovery failed'}
 foreach($field in @('complete','existingDisk','recoveredAfterRestart','documentLoaded','savedDocumentUnchanged','terminalReady','gpuPassed')) {if(!$report.$field){throw "Missing recovery evidence: $field"}}
 if($report.diskRecreated -or $report.sameProcessResume -or $report.hardwarePassed -or $report.processId -eq $producerPid -or $report.appsMask -ne 7 -or $report.savedBytes -ne 19 -or $report.draftBytes -ne 32 -or $report.cursor -ne 32 -or $report.theme -cne 'light' -or $report.legacyCheckpoint){throw 'Incorrect recovery state'}
 $after=Get-Item $disk;if($after.Length -ne $size -or $after.CreationTimeUtc -ne $created){throw 'Original disk file was replaced'}
 $text=Get-Content "$work/recovery.log" -Raw
 foreach($marker in @('desktop persist ok','unsaved draft','theme=light','M95 status=0; exit=0; mount=0; sync=0; flush=0; recovered=1')){if(!$text.Contains($marker)){throw "Missing preserved data: $marker"}}
 & C:/msys64/ucrt64/bin/python.exe "$PSScriptRoot/test_m95_pixels.py" $work;if($LASTEXITCODE){throw 'Recovered pixels or saved data validation failed'}
 & "$PSScriptRoot/Test-LinuxHomeImage.ps1" -ImagePath $disk|Out-Host
 $fixture=& "$PSScriptRoot/Build-LinuxProgram.ps1" -Source "$PSScriptRoot/fixtures/m95_checkpoint_fixture.c" -Name m95-fixture -OutputDirectory "$work/fixture"
 $cases=@()
 foreach($kind in @('legacy','corrupt','closed-apps','saved-document')) {
  $copy=Join-Path $work ($kind+'.img');Copy-Item ($seedFrame+'.checkpoint.img') $copy
  $installArgs=@('install',$copy,$fixture.ElfPath,$fixture.ProfilePath,'m95-fixture')
  if((Wait-Probe (Start-Probe $installArgs ($kind+'-fixture')))){throw 'Guest test fixture staging failed'}
  $commands=Join-Path $work ($kind+'.txt')
  $command=switch($kind) {
   'legacy' {'exec /home/apps/m95-fixture/program legacy'}
   'corrupt' {"write /home/.local/state/moco/editor-checkpoint invalid`nexit"}
   'closed-apps' {'exec /home/apps/m95-fixture/program closed-apps'}
   'saved-document' {'exec /home/apps/m95-fixture/program saved-document'}
  }
  [IO.File]::WriteAllText($commands,$command+"`n")
  $env:MOCO_DIAGNOSTIC_LOG=Join-Path $work ($kind+'-prepare-runtime.jsonl')
  $editArgs=@('script',$copy,$commands)
  if((Wait-Probe (Start-Probe $editArgs ($kind+'-prepare')))){throw "Fixture preparation failed: $kind"}
  $caseFrame=Join-Path $work ($kind+'.bgra');$caseArgs=@('desktop-recover',$copy,$loader,($loader+'.moco'),(Join-Path $project 'Assets/LinuxGraphics'),$caseFrame,(Join-Path $project 'Assets/LinuxUserspace/busybox.elf'),($seedFrame+'.continuity.paused.state'))
  $env:MOCO_DIAGNOSTIC_LOG=Join-Path $work ($kind+'-runtime.jsonl')
  $caseStatus=Wait-Probe (Start-Probe $caseArgs $kind)
  $caseReport=Get-Content ($caseFrame+'.recovery.json') -Raw|ConvertFrom-Json
  if($kind -eq 'corrupt') {
   if(!$caseStatus -or $caseReport.passed -or !$caseReport.complete){throw 'Corrupt metadata was accepted'}
  }elseif($caseStatus -or !$caseReport.passed -or ($kind -eq 'legacy' -and (!$caseReport.legacyCheckpoint -or $caseReport.draftBytes -ne 32)) -or ($kind -eq 'closed-apps' -and ($caseReport.appsMask -ne 1 -or $caseReport.documentLoaded -or $caseReport.terminalReady))){Get-Content "$work/$kind.log" -Tail 40|Out-Host;throw "Recovery case failed: $kind"}
  $caseText=Get-Content "$work/$kind.log" -Raw
  if($kind -eq 'saved-document' -and (!$caseReport.documentLoaded -or $caseReport.savedBytes -ne 19 -or $caseReport.draftBytes -ne 0 -or $caseReport.cursor -ne 5)){throw 'A stale draft replaced a saved document or the saved cursor was lost'}
  if(!$caseText.Replace("`r",'').Contains("linux`$ cat /home/Documents/note.txt`ndesktop persist ok`n`nlinux`$ ")){throw "Saved file changed in $kind case"}
  & "$PSScriptRoot/Test-LinuxHomeImage.ps1" -ImagePath $copy|Out-Host
  $cases+=[pscustomobject]@{Case=$kind;Passed=$true;Report=$caseReport}
 }
 # Missing image must fail before boot without creating a file or modifying the seed.
 $before=(Get-FileHash $disk).Hash;$missing=Join-Path $work 'missing.img';$args[1]=$missing;$args[5]=Join-Path $work 'missing.bgra'
 $env:MOCO_DIAGNOSTIC_LOG=Join-Path $work 'missing-runtime.jsonl'
 $status=Wait-Probe (Start-Probe $args 'missing')
 if(!$status -or (Test-Path $missing) -or (Get-FileHash $disk).Hash -ne $before){throw 'Missing-disk guard failed'}
 [pscustomobject]@{Milestone='M9.5';Passed=$true;Work=$work;ProducerPid=$producerPid;Recovery=$report;Cases=$cases;OriginalDiskPreserved=$true;MissingImageRejected=$true;HardwareExecuted=$false;PackageInstalled=$false;CertificateImported=$false}|ConvertTo-Json -Depth 8|Set-Content "$evidence/m9-5-validation.json"
 Write-Output "PASS: M9.5 checkpoint, killed producer, new process recovery, unchanged saved document, draft, cursor, applications, theme and GPU; missing image rejected. Evidence: $work"
}finally{$env:MOCO_FORCE_SOFTWARE_TLS=$backend;$env:MOCO_DIAGNOSTIC_LOG=$diagnostic}
