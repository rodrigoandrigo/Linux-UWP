#requires -Version 7.0
param([switch]$NoBuild,[switch]$Software)
$ErrorActionPreference='Stop'
$p=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'));$m=[IO.Path]::GetFullPath("$p/../MoCoLinux");$work="$p/validation/rootfs-accept-$([guid]::NewGuid().ToString('N'))";New-Item -ItemType Directory $work|Out-Null
if(!$NoBuild){& "$m/src/colinux/os/uwp/kernel/build-host.cmd" *> "$work/build.log";if($LASTEXITCODE){throw 'Host build failed'}}
$probe="$m/.native-kernel/host/kernel_boot_probe.exe";$root="$work/root.img";$homeImage="$work/home.img"
Copy-Item "$p/Assets/LinuxRootfs/LinuxRootfsSeed.img" $root;Copy-Item "$p/Assets/LinuxHomeSeed.img" $homeImage
$meta=Get-Content "$p/Assets/LinuxRootfs/rootfs.json" -Raw|ConvertFrom-Json
$oldTls=$env:MOCO_FORCE_SOFTWARE_TLS;$oldLog=$env:MOCO_DIAGNOSTIC_LOG
function Probe([string[]]$Arguments,[string]$Name){
 $env:MOCO_DIAGNOSTIC_LOG="$work/$Name.runtime.jsonl"
 $proc=Start-Process $probe -ArgumentList @($Arguments|ForEach-Object{'"'+$_+'"'}) -WindowStyle Hidden -PassThru -RedirectStandardOutput "$work/$Name.log" -RedirectStandardError "$work/$Name.stderr"
 try{if(!$proc.WaitForExit(60000)){$proc.Kill($true);$proc.WaitForExit();throw "Rootfs timeout: $Name; $work"};$code=$proc.ExitCode}finally{$proc.Dispose()}
 $text=Get-Content "$work/$Name.log" -Raw
 if($code -or $text.Contains('LKL HOST PANIC')){Get-Content "$work/$Name.log" -Tail 18|Out-Host;throw "Rootfs failed $Name code=$code; $work"};return $text
}
try{
 $env:MOCO_FORCE_SOFTWARE_TLS=$(if($Software){'1'}else{$null})
 [IO.File]::WriteAllText("$work/home.txt","write /home/rootfs-existing-home original-home`nexit`n")
 $null=Probe @('script',$homeImage,"$work/home.txt") 'existing-home'
 $fixture=& "$PSScriptRoot/Build-LinuxProgram.ps1" -Source "$m/src/colinux/os/uwp/user/programs/rootfs_vfork_test.c" -Name rootfs-vfork -Libc -OutputDirectory "$work/fixture"
 $null=Probe @('install',$homeImage,$fixture.ElfPath,$fixture.ProfilePath,'rootfs-vfork') 'fixture'
 $commands=@'
exec /bin/sh
set -e
test "$(cat /etc/alpine-release)" = 3.25.1
test "$(cat /home/rootfs-existing-home)" = original-home
echo ROOTFS_NATIVE_ALPINE
test "$(printf 'one\ntwo\n' | wc -l)" = 2
/home/apps/rootfs-vfork/program
apk --version
echo distribution-kept > /etc/rootfs-acceptance
echo home-kept > /home/rootfs-acceptance
sha256sum /bin/busybox
echo ROOTFS_CLI_OK
exit 0
'@
 [IO.File]::WriteAllText("$work/commands.txt",$commands+"`n")
 $text=Probe @('rootfs-script',$root,"$work/commands.txt",$homeImage,'-') 'initial'
 foreach($marker in @('ROOTFS_NATIVE_ALPINE','ROOTFS_VFORK PASS','apk-tools 3.0.12','ROOTFS_CLI_OK','ROOTFS status=0; exit=0; root=0; unroot=0; home=0; home_unmount=0; flush=0;')){if(!$text.Contains($marker)){throw "Missing $marker"}}
 if(!$text.Contains($meta.UpstreamFiles.'bin/busybox'.ToLowerInvariant())){throw 'Upstream BusyBox hash changed'}
 $reopen=@'
exec /bin/sh
set -e
test "$(cat /etc/rootfs-acceptance)" = distribution-kept
test "$(cat /home/rootfs-acceptance)" = home-kept
test "$(cat /home/rootfs-existing-home)" = original-home
for i in 1 2 3; do (echo rootfs-child-$i)& done
wait
test -d /proc/self/task
echo ROOTFS_PERSISTENCE_OK
exit 0
'@
 [IO.File]::WriteAllText("$work/reopen.txt",$reopen+"`n")
 $text=Probe @('rootfs-script',$root,"$work/reopen.txt",$homeImage,'-') 'reopen'
 if(!$text.Contains('ROOTFS_PERSISTENCE_OK')-or !$text.Contains('ROOTFS status=0; exit=0;')){throw 'Rootfs persistence failed'}
 & "$PSScriptRoot/Test-LinuxHomeImage.ps1" -ImagePath $root|Out-Host;& "$PSScriptRoot/Test-LinuxHomeImage.ps1" -ImagePath $homeImage|Out-Host
 [pscustomobject]@{Milestone='M38';Passed=$true;Software=[bool]$Software;Distribution='Alpine 3.25.1';NativeVendorBusyBox=$true;ShellPipeline=$true;VforkParentWait=$true;RootPersistence=$true;ExistingHomePreserved=$true;Work=$work;ProbeSha256=(Get-FileHash $probe).Hash;SeedSha256=(Get-FileHash "$p/Assets/LinuxRootfs/LinuxRootfsSeed.img").Hash;PackageInstalled=$false;CertificateImported=$false;HardwareExecuted=$false}|ConvertTo-Json -Depth 5|Set-Content "$p/validation/rootfs-$Software-acceptance.json"
 "PASS: native Alpine rootfs, ash/vfork, pipeline, apk version and independent root/home persistence; $work"
}finally{$env:MOCO_FORCE_SOFTWARE_TLS=$oldTls;$env:MOCO_DIAGNOSTIC_LOG=$oldLog}
