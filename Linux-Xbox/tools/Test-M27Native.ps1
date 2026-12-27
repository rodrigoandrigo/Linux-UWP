#requires -Version 7.0
param([switch]$NoBuild,[ValidateSet('All','native','tools')][string]$Case='All')
$ErrorActionPreference='Stop'
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'));$moco=[IO.Path]::GetFullPath((Join-Path $project '../MoCoLinux'));$v=Join-Path $project 'validation'
if(!$NoBuild){& "$PSScriptRoot/Build-LinuxBusyBox.ps1" *> "$v/m27-busybox-build.log";& "$moco/src/colinux/os/uwp/kernel/build-host.cmd" *> "$v/m27-host-build.log";if($LASTEXITCODE){throw 'Host build failed'}}
$fixture=& "$PSScriptRoot/Build-LinuxProgram.ps1" -Source "$moco/src/colinux/os/uwp/user/programs/m27_native_test.c" -Name m27-native -Libc
$work=Join-Path $v ('m27-proc-'+[guid]::NewGuid().ToString('N'));New-Item -ItemType Directory $work|Out-Null
$image="$work/home.img";Copy-Item "$project/Assets/LinuxHomeSeed.img" $image
$probe="$moco/.native-kernel/host/kernel_boot_probe.exe";$busybox="$project/Assets/LinuxUserspace/busybox.elf"
function Probe([string[]]$Arguments,[string]$Name){
 $p=Start-Process $probe -ArgumentList @($Arguments|ForEach-Object{'"'+$_+'"'}) -WindowStyle Hidden -PassThru -RedirectStandardOutput "$work/$Name.log" -RedirectStandardError "$work/$Name.stderr"
 try{if(!$p.WaitForExit(180000)){$p.Kill($true);$p.WaitForExit();throw "M27 timeout: $Name; $work"};$code=$p.ExitCode}finally{$p.Dispose()}
 $text=Get-Content "$work/$Name.log" -Raw
 if($code -or $text.Contains('LKL HOST PANIC')){Get-Content "$work/$Name.log" -Tail 45|Out-Host;throw "M27 $Name failed exit=$code; $work"};return $text
}
$oldTls=$env:MOCO_FORCE_SOFTWARE_TLS;$oldLog=$env:MOCO_DIAGNOSTIC_LOG
try{
 $env:MOCO_FORCE_SOFTWARE_TLS='1';$env:MOCO_DIAGNOSTIC_LOG="$work/runtime.jsonl"
 $null=Probe @('install',$image,$fixture.ElfPath,$fixture.ProfilePath,'m27-native') 'prepare'
 $commands=@{
 native="exec /home/apps/m27-native/program`n"
 tools=@'
exec /bin/sh
set -e
ps -o pid,ppid,pgid,sid,stat,vsz,rss,args > /home/m27-ps.txt
cat /home/m27-ps.txt
grep '/bin/sh' /home/m27-ps.txt
ps -T
top -b -n 2 -d 0.2 > /home/m27-top.txt
cat /home/m27-top.txt
test "$(grep -c 'CPU:' /home/m27-top.txt)" -eq 2
grep '/bin/sh' /home/m27-top.txt
cat /proc/moco
echo M27 TOOLS PASS
exit 0
'@
 }
 $cases=@();foreach($name in @('native','tools')|Where-Object{$Case -eq 'All' -or $_ -eq $Case}){
  $script="$work/$name.txt";[IO.File]::WriteAllText($script,($commands[$name]+"`n").Replace("`r",''))
  $text=Probe @('script-busybox',$image,$script,$busybox) $name
  $marker=if($name -eq 'native'){'M27 NATIVE PASS'}else{'M27 TOOLS PASS'}
  if(!$text.Contains($marker)-or !$text.Contains('SCRIPT status=0; exit=0;')){Get-Content "$work/$name.log" -Tail 45|Out-Host;throw "Missing M27 completion: $name; $work"}
  $cases+=[pscustomobject]@{Case=$name;Passed=$true;Log="$work/$name.log"}
 }
 & "$PSScriptRoot/Test-LinuxHomeImage.ps1" -ImagePath $image|Out-Host
 [pscustomobject]@{Milestone='M27';Passed=$true;Work=$work;Cases=$cases;ElfSha256=(Get-FileHash $busybox).Hash;HardwareExecuted=$false;AppContainerExecuted=$false;PackageInstalled=$false;CertificateImported=$false}|ConvertTo-Json -Depth 5|Set-Content (Join-Path $v $(if($Case -eq 'All'){'m27-proc-validation.json'}else{"m27-proc-$Case-validation.json"}))
 Write-Output "PASS: M27 cases $Case; $work"
}finally{$env:MOCO_FORCE_SOFTWARE_TLS=$oldTls;$env:MOCO_DIAGNOSTIC_LOG=$oldLog}


