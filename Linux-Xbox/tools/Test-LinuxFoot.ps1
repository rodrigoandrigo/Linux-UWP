#requires -Version 7.0
param([switch]$NoBuild)
$ErrorActionPreference='Stop'
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'));$moco=[IO.Path]::GetFullPath((Join-Path $project '../MoCoLinux'));$validation=Join-Path $project 'validation'
if(!$NoBuild){
 & "$PSScriptRoot/Build-LinuxFoot.ps1" *> "$validation/m24-foot-build.log"
 & "$PSScriptRoot/Build-LinuxCompositor.ps1" -NoBuildDependencies *> "$validation/m24-frontend-build.log"
 & "$moco/src/colinux/os/uwp/kernel/build-host.cmd" *> "$validation/m24-host-build.log";if($LASTEXITCODE){throw 'Host build failed'}
}
$work=Join-Path $validation ('m24-foot-'+[guid]::NewGuid().ToString('N'));New-Item -ItemType Directory $work|Out-Null
$image=Join-Path $work 'home.img';Copy-Item "$project/Assets/LinuxHomeSeed.img" $image
$oldTls=$env:MOCO_FORCE_SOFTWARE_TLS;$oldLog=$env:MOCO_DIAGNOSTIC_LOG;$oldFoot=$env:MOCO_FOOT_AUTOSTART;$oldCommand=$env:MOCO_FOOT_TEST_COMMAND
try{
 $env:MOCO_FORCE_SOFTWARE_TLS='1';$env:MOCO_DIAGNOSTIC_LOG="$work/runtime.jsonl";$env:MOCO_FOOT_AUTOSTART=$null
 $pty=& "$PSScriptRoot/Build-LinuxProgram.ps1" -Source "$moco/src/colinux/os/uwp/user/programs/pty_session_test.c" -Name pty-session-test -Libc
 $ptyImage="$work/pty.img";Copy-Item "$project/Assets/LinuxHomeSeed.img" $ptyImage
 & "$moco/.native-kernel/host/kernel_boot_probe.exe" install $ptyImage $pty.ElfPath $pty.ProfilePath pty-session *> "$work/pty-install.log"
 if($LASTEXITCODE){throw 'PTY fixture preparation failed'}
 [IO.File]::WriteAllText("$work/pty.txt","exec /home/apps/pty-session/program`n")
 & "$moco/.native-kernel/host/kernel_boot_probe.exe" script $ptyImage "$work/pty.txt" *> "$work/pty.log"
 if($LASTEXITCODE -or !(Get-Content "$work/pty.log" -Raw).Contains('pty-session: controlling terminal, native SID/pgrp, master query, fork isolation and invalid targets OK')){throw 'Controlling terminal regression failed'}
 $env:MOCO_FOOT_TEST_COMMAND="printf 'M24 Foot upstream UTF-8: a\303\247\303\243o \303\265 \303\243\n' > /home/foot-proof.txt; cat /home/foot-proof.txt; read m24before; printf 'input-before=%s\n' "+'"$m24before"'+" > /home/foot-input.txt; read m24after; printf 'input-after=%s\n' "+'"$m24after"'+" >> /home/foot-input.txt; cat /home/foot-input.txt; read m24hold"
 $loader="$moco/.native-kernel/musl-shared/lib/libc.so";$runs=@()
 for($cycle=1;$cycle -le 3;$cycle++){
 if($cycle -eq 3){$env:MOCO_FOOT_TEST_COMMAND=$null}
 $frame="$work/foot-$cycle.bgra";$env:MOCO_DIAGNOSTIC_LOG="$work/runtime-$cycle.jsonl"
 $arguments=@('foot',$image,$loader,($loader+'.moco'),"$project/Assets/LinuxGraphics",$frame,"$project/Assets/LinuxUserspace/busybox.elf")|ForEach-Object{'"'+$_+'"'}
 $stdout="$work/foot-$cycle.log";$stderr="$work/foot-$cycle.stderr"
 $p=Start-Process "$moco/.native-kernel/host/kernel_boot_probe.exe" -ArgumentList $arguments -WindowStyle Hidden -PassThru -RedirectStandardOutput $stdout -RedirectStandardError $stderr
 try{if(!$p.WaitForExit(180000)){$p.Kill($true);$p.WaitForExit();throw "Foot timeout: $work"};$status=$p.ExitCode;$ownedPid=$p.Id}finally{$p.Dispose()}
 $text=Get-Content $stdout -Raw
 $before=if($cycle -eq 3){'input-before=interactive-before'}else{'input-before=before'}
 $after=if($cycle -eq 3){'input-after=interactive-after'}else{'input-after=after'}
 if($status -or !$text.Contains('FOOT status=0; exit=0; mapped=1; capture=1; lifecycle=1; resized=1;') -or !$text.Contains($before) -or !$text.Contains($after) -or !$text.Contains('M24 Foot upstream UTF-8:') -or $text.Contains('LKL HOST PANIC') -or $text.Contains('shutdown deadline')){Get-Content $stdout -Tail 65|Out-Host;Get-Content $stderr -Tail 25|Out-Host;throw "Foot integration failed: $status; evidence=$work"}
 if(!$text.Contains('M24 Foot upstream UTF-8: ação õ ã')){throw 'PTY file did not preserve UTF-8 bytes'}
 if(([regex]::Matches($text,'session: launched foot pid=')).Count -ne 1){throw 'Repeated launcher request duplicated the Foot process'}
 $owner=[regex]::Match($text,'session: launched foot pid=(\d+)').Groups[1].Value
 if(!$text.Contains("lifecycle: role=32 resumed=1 pid=$owner tls=1")){throw 'Foot did not resume in its original process with intact TLS'}
 if($cycle -ge 2 -and !$text.Contains('session: restored Foot launcher preference')){throw 'Foot preference was not recovered from the existing image'}
 & "$PSScriptRoot/Test-LinuxHomeImage.ps1" -ImagePath $image|Out-Host
 $runs+=[pscustomobject]@{Cycle=$cycle;InteractiveShell=($cycle -eq 3);HostPid=$ownedPid;Log=$stdout;Frame=$frame;DiskSha256=(Get-FileHash $image).Hash}
 }
 if(@($runs.HostPid|Select-Object -Unique).Count -ne 3){throw 'Missing separate process recovery evidence'}
 & C:/msys64/ucrt64/bin/python.exe "$PSScriptRoot/test_m24_pixels.py" $runs[0].Frame $runs[1].Frame|Out-Host
 if($LASTEXITCODE){throw 'Foot captured pixel validation failed'}
 [pscustomobject]@{Milestone='M24';Passed=$true;Work=$work;Upstream='Foot 1.13.1';WaylandSurface=$true;PtyCommand=$true;KeyboardBeforeAndAfterResume=$true;Resize=$true;LifecycleRoles=63;ReopenSameDisk=$true;Runs=$runs;SoftwareTls=$true;HardwareExecuted=$false;AppContainerExecuted=$false;PackageInstalled=$false;CertificateImported=$false}|ConvertTo-Json -Depth 5|Set-Content "$validation/m24-foot-validation.json"
 Write-Output "PASS: upstream Foot, PTY/keyboard/UTF-8, resize, suspend/resume and recovery in a new process on the same image; evidence=$work"
}finally{$env:MOCO_FORCE_SOFTWARE_TLS=$oldTls;$env:MOCO_DIAGNOSTIC_LOG=$oldLog;$env:MOCO_FOOT_AUTOSTART=$oldFoot;$env:MOCO_FOOT_TEST_COMMAND=$oldCommand}
