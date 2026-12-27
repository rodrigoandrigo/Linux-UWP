#requires -Version 7.0
param([switch]$NoBuild,[switch]$Dynamic,[ValidateSet('All','recv','recvmsg','peek','peek-eof','eof','timeout','empty-timeout','signal','restart','empty-signal','nonblock','datagram','rights','pins','zero','peek-timeout','msg-signal','msg-timeout','msg-peek','msg-peek-eof','msg-empty-signal','msg-restart','msg-pins','plain-timeout','addr-recv','addr-signal','addr-timeout','truncate','msg-truncate')][string]$Case='All')
$ErrorActionPreference='Stop'
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'));$moco=[IO.Path]::GetFullPath((Join-Path $project '../MoCoLinux'));$v=Join-Path $project 'validation'
if(!$NoBuild){& "$moco/src/colinux/os/uwp/kernel/build-host.cmd" *> "$v/m33-host-build.log";if($LASTEXITCODE){throw 'Host build failed'}}
$work=Join-Path $v ('m33-process-'+[guid]::NewGuid().ToString('N'));New-Item -ItemType Directory $work|Out-Null
if($Dynamic){
 $fixture=& "$PSScriptRoot/Build-LinuxMuslProgram.ps1" -NoBuildLibc -MainSource "$moco/src/colinux/os/uwp/user/programs/m33_waitall_test.c" -OutputDirectory "$work/build"
 $fixture|Add-Member ProfilePath ($fixture.ElfPath+'.moco')
}else{
 $fixture=& "$PSScriptRoot/Build-LinuxProgram.ps1" -Source "$moco/src/colinux/os/uwp/user/programs/m33_waitall_test.c" -Name m33-process -Libc
}
# Every raw SYSCALL in this trusted fixture must pass through a named profile
# site; test programs never issue unprofiled host syscalls.
$symbols=& 'C:/Program Files/LLVM/bin/llvm-nm.exe' --defined-only $fixture.ElfPath
$sites=@($symbols|ForEach-Object{if($_ -match '^([0-9a-fA-F]+)\s+\w\s+moco_[A-Za-z0-9_]+_site$'){[Convert]::ToUInt64($Matches[1],16)}})
$disassembly=& 'C:/Program Files/LLVM/bin/llvm-objdump.exe' -d --no-show-raw-insn $fixture.ElfPath
foreach($line in $disassembly){if($line -match '^\s*([0-9a-fA-F]+):\s+syscall\s*$'){if([Convert]::ToUInt64($Matches[1],16) -notin $sites){throw "Unprofiled syscall in M33 fixture: $line"}}}

$image="$work/home.img";Copy-Item "$project/Assets/LinuxHomeSeed.img" $image
$probe="$moco/.native-kernel/host/kernel_boot_probe.exe";$busybox="$project/Assets/LinuxUserspace/busybox.elf"
function Probe([string[]]$Arguments,[string]$Name){
 $p=Start-Process $probe -ArgumentList @($Arguments|ForEach-Object{'"'+$_+'"'}) -WindowStyle Hidden -PassThru -RedirectStandardOutput "$work/$Name.log" -RedirectStandardError "$work/$Name.stderr"
 try{if(!$p.WaitForExit(180000)){$p.Kill($true);$p.WaitForExit();throw "M33 timeout: $Name; $work"};$code=$p.ExitCode}finally{$p.Dispose()}
 $text=Get-Content "$work/$Name.log" -Raw
 if($code -or $text.Contains('LKL HOST PANIC')){Get-Content "$work/$Name.log" -Tail 45|Out-Host;throw "M33 $Name failed exit=$code; $work"};return $text
}
$oldTls=$env:MOCO_FORCE_SOFTWARE_TLS;$oldLog=$env:MOCO_DIAGNOSTIC_LOG
try{
 $env:MOCO_FORCE_SOFTWARE_TLS='1';$env:MOCO_DIAGNOSTIC_LOG="$work/runtime.jsonl"
 $null=Probe @('install',$image,$fixture.ElfPath,$fixture.ProfilePath,'m33-process') 'prepare'
 if($Dynamic){
  $null=Probe @('install',$image,$fixture.Needed,($fixture.Needed+'.moco'),'m33-needed') 'needed'
  $null=Probe @('install',$image,$fixture.Plugin,($fixture.Plugin+'.moco'),'m33-late') 'late'
  $setup="$work/setup.txt";[IO.File]::WriteAllText($setup,"cp /home/apps/m33-needed/program /home/apps/m33-process/libneeded.so`ncp /home/apps/m33-needed/program.moco /home/apps/m33-process/libneeded.so.moco`ncp /home/apps/m33-late/program /home/apps/m33-process/liblate.so`ncp /home/apps/m33-late/program.moco /home/apps/m33-process/liblate.so.moco`n")
  $null=Probe @('script-musl',$image,$setup,$fixture.Interpreter,($fixture.Interpreter+'.moco')) 'setup'
 }
 $cases=@();foreach($name in @('recv','recvmsg','peek','peek-eof','eof','timeout','empty-timeout','signal','restart','empty-signal','nonblock','datagram','rights','pins','zero','peek-timeout','msg-signal','msg-timeout','msg-peek','msg-peek-eof','msg-empty-signal','msg-restart','msg-pins','plain-timeout','addr-recv','addr-signal','addr-timeout','truncate','msg-truncate')|Where-Object{$Case -eq 'All' -or $_ -eq $Case}){
  foreach($family in @(1,2,10)|Where-Object{$name -ne 'rights' -or $_ -eq 1}){
  $testName="$name-$family"
  $script="$work/$testName.txt";[IO.File]::WriteAllText($script,"exec /home/apps/m33-process/program $name $family`n")
  $text=if($Dynamic){Probe @('script-musl',$image,$script,$fixture.Interpreter,($fixture.Interpreter+'.moco')) $testName}else{Probe @('script-busybox',$image,$script,$busybox) $testName}
  if(!$text.Contains('M33 WAITALL PASS')-or !$text.Contains('SCRIPT status=0; exit=0;')){Get-Content "$work/$testName.log" -Tail 45|Out-Host;throw "Missing M33 completion: $name; $work"}
  $cases+=[pscustomobject]@{Case=$testName;Passed=$true;Log="$work/$testName.log"}
  }
 }
 & "$PSScriptRoot/Test-LinuxHomeImage.ps1" -ImagePath $image|Out-Host
 [pscustomobject]@{Milestone='M33';Passed=$true;Work=$work;Cases=$cases;Dynamic=[bool]$Dynamic;StaticMuslSha256=(Get-FileHash "$moco/.native-kernel/musl-native/lib/libc.a").Hash;SharedMuslSha256=(Get-FileHash "$moco/.native-kernel/musl-shared/lib/libc.so").Hash;ElfPath=$fixture.ElfPath;ElfSha256=(Get-FileHash $fixture.ElfPath).Hash;ProbeSha256=(Get-FileHash $probe).Hash;FixtureSourceSha256=(Get-FileHash "$moco/src/colinux/os/uwp/user/programs/m33_waitall_test.c").Hash;HardwareExecuted=$false;AppContainerExecuted=$false;PackageInstalled=$false;CertificateImported=$false}|ConvertTo-Json -Depth 5|Set-Content (Join-Path $v $(if($Dynamic){"m33-dynamic-$Case-validation.json"}elseif($Case -eq 'All'){'m33-process-validation.json'}else{"m33-process-$Case-validation.json"}))
 Write-Output "PASS: M33 cases $Case; $work"
}finally{$env:MOCO_FORCE_SOFTWARE_TLS=$oldTls;$env:MOCO_DIAGNOSTIC_LOG=$oldLog}


