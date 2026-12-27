#requires -Version 7.0
param([switch]$Software,[string]$RootfsSeedPath)
$ErrorActionPreference='Stop'
$p=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'));$m=[IO.Path]::GetFullPath("$p/../MoCoLinux");$work="$p/validation/rootfs-desktop-$([guid]::NewGuid().ToString('N'))";New-Item -ItemType Directory $work|Out-Null
if(!$RootfsSeedPath){$RootfsSeedPath="$p/Assets/LinuxRootfs/LinuxRootfsSeed.img"}
Copy-Item $RootfsSeedPath "$work/root.img";Copy-Item "$p/Assets/LinuxHomeSeed.img" "$work/home.img"
$oldTls=$env:MOCO_FORCE_SOFTWARE_TLS;$oldLog=$env:MOCO_DIAGNOSTIC_LOG
try{
 $env:MOCO_FORCE_SOFTWARE_TLS=$(if($Software){'1'}else{$null});$env:MOCO_DIAGNOSTIC_LOG="$work/runtime.jsonl"
 $loader="$m/.native-kernel/musl-shared/lib/libc.so";$probe="$m/.native-kernel/host/kernel_boot_probe.exe"
 $arguments=@('desktop-rootfs',"$work/root.img",$loader,($loader+'.moco'),"$p/Assets/LinuxGraphics","$work/frame.bgra","$p/Assets/LinuxUserspace/busybox.elf","$work/home.img")|ForEach-Object{'"'+$_+'"'}
 $proc=Start-Process $probe -ArgumentList $arguments -WindowStyle Hidden -PassThru -RedirectStandardOutput "$work/run.log" -RedirectStandardError "$work/run.stderr"
 try{if(!$proc.WaitForExit(240000)){$proc.Kill($true);$proc.WaitForExit();throw "Rootfs desktop timeout; $work"};$code=$proc.ExitCode}finally{$proc.Dispose()}
 $text=Get-Content "$work/run.log" -Raw
 if($code -or !$text.Contains('DESKTOP status=0; exit=0; stage=10; capture=1;')-or !$text.Contains('sync=0; flush=0')){Get-Content "$work/run.log" -Tail 20|Out-Host;throw "Rootfs desktop failed: $code; $work"}
 if(!(Get-Content "$work/runtime.jsonl" -Raw).Contains('distribution root active; same LKL kernel')){throw 'Distribution root was not active'}
 & "$PSScriptRoot/Test-LinuxHomeImage.ps1" -ImagePath "$work/root.img"|Out-Host;& "$PSScriptRoot/Test-LinuxHomeImage.ps1" -ImagePath "$work/home.img"|Out-Host
 [pscustomobject]@{Milestone='M38';Passed=$true;Software=[bool]$Software;DesktopStage=10;Capture=$true;SeedSha256=(Get-FileHash $RootfsSeedPath).Hash;Root="$work/root.img";HomeImage="$work/home.img";Log="$work/run.log";Frame="$work/frame.bgra";ProbeSha256=(Get-FileHash $probe).Hash;PackageInstalled=$false;CertificateImported=$false;HardwareExecuted=$false}|ConvertTo-Json -Depth 5|Set-Content "$p/validation/rootfs-desktop-$Software.json"
 "PASS: desktop session and applications on prepared native rootfs, scripted input/capture/persistence; $work"
}finally{$env:MOCO_FORCE_SOFTWARE_TLS=$oldTls;$env:MOCO_DIAGNOSTIC_LOG=$oldLog}
