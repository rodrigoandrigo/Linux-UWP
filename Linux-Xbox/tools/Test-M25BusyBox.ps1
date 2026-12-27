#requires -Version 7.0
param([switch]$NoBuild,[ValidateSet('All','tools','jobs','exec')][string]$Case='All')
$ErrorActionPreference='Stop'
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'));$moco=[IO.Path]::GetFullPath((Join-Path $project '../MoCoLinux'));$v=Join-Path $project 'validation'
if(!$NoBuild){& "$PSScriptRoot/Build-LinuxBusyBox.ps1" *> "$v/m25-busybox-build.log";& "$moco/src/colinux/os/uwp/kernel/build-host.cmd" *> "$v/m25-host-build.log";if($LASTEXITCODE){throw 'Host build failed'}}
$work=Join-Path $v ('m25-busybox-'+[guid]::NewGuid().ToString('N'));New-Item -ItemType Directory $work|Out-Null
$image="$work/home.img";Copy-Item "$project/Assets/LinuxHomeSeed.img" $image
$probe="$moco/.native-kernel/host/kernel_boot_probe.exe";$busybox="$project/Assets/LinuxUserspace/busybox.elf"
function Probe([string[]]$Arguments,[string]$Name,[int]$Expected=0){
 $quoted=@($Arguments|ForEach-Object{'"'+$_+'"'});$stdout="$work/$Name.log";$stderr="$work/$Name.stderr"
 $p=Start-Process $probe -ArgumentList $quoted -WindowStyle Hidden -PassThru -RedirectStandardOutput $stdout -RedirectStandardError $stderr
 try{if(!$p.WaitForExit(45000)){$p.Kill($true);$p.WaitForExit();throw "M25 timeout: $Name; $work"};$status=$p.ExitCode}finally{$p.Dispose()}
 $text=Get-Content $stdout -Raw;if($status -ne $Expected){Get-Content $stdout -Tail 60|Out-Host;throw "M25 failed $Name exit=$status; $work"};return $text
}
$oldTls=$env:MOCO_FORCE_SOFTWARE_TLS;$oldLog=$env:MOCO_DIAGNOSTIC_LOG
try{
 $env:MOCO_FORCE_SOFTWARE_TLS='1';$env:MOCO_DIAGNOSTIC_LOG="$work/runtime.jsonl"
 $jobs=& "$PSScriptRoot/Build-LinuxProgram.ps1" -Source "$moco/src/colinux/os/uwp/user/programs/m25_jobs_test.c" -Name m25-jobs -Libc
 $null=Probe @('install',$image,$jobs.ElfPath,$jobs.ProfilePath,'m25-jobs') 'prepare-jobs'
 $exec=& "$PSScriptRoot/Build-LinuxProgram.ps1" -Source "$moco/src/colinux/os/uwp/user/programs/m25_exec_test.c" -Name m25-exec -Libc
 $null=Probe @('install',$image,$exec.ElfPath,$exec.ProfilePath,'m25-exec') 'prepare-exec'
 $cases=@{
  tools=@'
set -e
mkdir -p /home/m25
cd /home/m25
printf 'beta\nalpha\nbeta\n' > input
cp -p input copied
chmod 600 copied
ls -l copied | grep 'rw-------'
touch copied
mv copied moved
ln moved hard
ln -s moved symbolic
test "$(readlink symbolic)" = moved
cat hard | sort | grep alpha | tee selected
sed 's/alpha/ALPHA/' selected | grep ALPHA
awk '{print $1}' selected | grep alpha
printf 'abc:def\n' | cut -d: -f2 | tr a-z A-Z | grep DEF
tail -n 1 input | grep beta
find /home/m25 -name input | grep /home/m25/input
printf 'one two three\n' | xargs -n 2 echo
env M25_VALUE=present /bin/sh -c 'test "$M25_VALUE" = present'
sleep 0.01
tar -czf archive.tar.gz input
mkdir extracted
cd extracted
tar -xzf ../archive.tar.gz
test "$(cat input)" = "$(cat ../input)"
cd ..
rm symbolic hard moved selected
rmdir extracted 2>/dev/null && exit 22
rm extracted/input
rmdir extracted
if cp no-such-file rejected; then exit 23; fi
echo M25 TOOLS PASS
exit 0
'@
  jobs="exec /home/apps/m25-jobs/program`n"
  exec="exec /home/apps/m25-exec/program`n"
 }
 $results=@()
 foreach($name in @('tools','jobs','exec')|Where-Object{$Case -eq 'All' -or $_ -eq $Case}){
  $commands=if($name -eq 'tools'){"exec /bin/sh`n"+$cases[$name]+"`n"}else{$cases[$name]}
  $script="$work/$name.txt";[IO.File]::WriteAllText($script,$commands)
  $text=Probe @('script-busybox',$image,$script,$busybox) $name
  if(!$text.Contains("M25 $($name.ToUpper()) PASS") -or !$text.Contains('SCRIPT status=0; exit=0;')){Get-Content "$work/$name.log" -Tail 45|Out-Host;throw "M25 missing completion $name; $work"}
  $results+=[pscustomobject]@{Case=$name;Passed=$true;Log="$work/$name.log"}
 }
 & "$PSScriptRoot/Test-LinuxHomeImage.ps1" -ImagePath $image|Out-Host
 $report=if($Case -eq 'All'){'m25-busybox-validation.json'}else{"m25-busybox-$Case-validation.json"}
 [pscustomobject]@{Milestone='M25';Passed=$true;Work=$work;Results=$results;ElfSha256=(Get-FileHash $busybox).Hash;AppletCount=@(Get-Content "$project/Assets/LinuxUserspace/busybox.applets.json" -Raw|ConvertFrom-Json).Count;HardwareExecuted=$false;AppContainerExecuted=$false;PackageInstalled=$false;CertificateImported=$false}|ConvertTo-Json -Depth 5|Set-Content "$v/$report"
 Write-Output "PASS: M25 BusyBox tools and native job/TTY semantics; $work"
}finally{$env:MOCO_FORCE_SOFTWARE_TLS=$oldTls;$env:MOCO_DIAGNOSTIC_LOG=$oldLog}
