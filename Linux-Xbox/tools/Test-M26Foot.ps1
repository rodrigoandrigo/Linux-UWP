#requires -Version 7.0
param([switch]$NoBuild)
$ErrorActionPreference='Stop'
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'));$moco=[IO.Path]::GetFullPath((Join-Path $project '../MoCoLinux'));$v=Join-Path $project 'validation'
if(!$NoBuild){& "$moco/src/colinux/os/uwp/kernel/build-host.cmd" *> "$v/m26-host-build.log";if($LASTEXITCODE){throw 'Host build failed'}}
$work=Join-Path $v ('m26-foot-'+[guid]::NewGuid().ToString('N'));New-Item -ItemType Directory $work|Out-Null
$image="$work/home.img";Copy-Item "$project/Assets/LinuxHomeSeed.img" $image
$oldTls=$env:MOCO_FORCE_SOFTWARE_TLS;$oldLog=$env:MOCO_DIAGNOSTIC_LOG;$oldCommand=$env:MOCO_FOOT_TEST_COMMAND;$oldAuto=$env:MOCO_FOOT_AUTOSTART
try{
 $env:MOCO_FORCE_SOFTWARE_TLS='1';$env:MOCO_FOOT_TEST_COMMAND=$null;$env:MOCO_FOOT_AUTOSTART=$null;$env:MOCO_DIAGNOSTIC_LOG="$work/runtime.jsonl"
 $loader="$moco/.native-kernel/musl-shared/lib/libc.so";$frame="$work/foot.bgra"
 $arguments=@('foot-m26',$image,$loader,($loader+'.moco'),"$project/Assets/LinuxGraphics",$frame,"$project/Assets/LinuxUserspace/busybox.elf")|ForEach-Object{'"'+$_+'"'}
 $p=Start-Process "$moco/.native-kernel/host/kernel_boot_probe.exe" -ArgumentList $arguments -WindowStyle Hidden -PassThru -RedirectStandardOutput "$work/foot.log" -RedirectStandardError "$work/foot.stderr"
 try{if(!$p.WaitForExit(150000)){$p.Kill($true);$p.WaitForExit();throw "M26 Foot timeout; $work"};$code=$p.ExitCode}finally{$p.Dispose()}
 $text=Get-Content "$work/foot.log" -Raw
 foreach($marker in @('FOOT status=0; exit=0; mapped=1; capture=1; lifecycle=1; resized=1;','M26_TOP running=1','M26_TOP reaped=1 resumes=1','m26-top-quit','session: reaped foot status=0')){if(!$text.Contains($marker)){Get-Content "$work/foot.log" -Tail 65|Out-Host;throw "Missing $marker; exit=$code; $work"}}
 if($code -or $text.Contains('LKL HOST PANIC') -or $text.Contains('shutdown deadline')){throw "M26 Foot failed; $work"}
 $before=[regex]::Match($text,'(?m)^shell-before=(\d+)\r?$').Groups[1].Value;$after=[regex]::Match($text,'(?m)^shell-after=(\d+)\r?$').Groups[1].Value
 if(!$before -or $before -ne $after){throw "Shell changed during the top checkpoint; $work"}
 & "$PSScriptRoot/Test-LinuxHomeImage.ps1" -ImagePath $image|Out-Host
 [pscustomobject]@{Milestone='M26';Passed=$true;Work=$work;ShellPid=$before;Log="$work/foot.log";Frame=$frame;InteractiveTop=$true;Resize=$true;CheckpointActiveTop=$true;QuitAndReap=$true;HardwareExecuted=$false;AppContainerExecuted=$false;PackageInstalled=$false;CertificateImported=$false}|ConvertTo-Json -Depth 5|Set-Content "$v/m26-foot-validation.json"
 Write-Output "PASS: M26 interactive top in Foot, resize, active checkpoint and q/reap; $work"
}finally{$env:MOCO_FORCE_SOFTWARE_TLS=$oldTls;$env:MOCO_DIAGNOSTIC_LOG=$oldLog;$env:MOCO_FOOT_TEST_COMMAND=$oldCommand;$env:MOCO_FOOT_AUTOSTART=$oldAuto}
