#requires -Version 7.0
param([switch]$NoBuild,[switch]$Dynamic,[ValidateSet('All','audio','live','video','storage','topology','readonly')][string]$Case='All')
$ErrorActionPreference='Stop'
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'));$moco=[IO.Path]::GetFullPath((Join-Path $project '../MoCoLinux'));$v=Join-Path $project 'validation'
if(!$NoBuild){& "$moco/src/colinux/os/uwp/kernel/build-host.cmd" *> "$v/m34-host-build.log";if($LASTEXITCODE){throw 'Host build failed'}}
$work=Join-Path $v ('m34-process-'+[guid]::NewGuid().ToString('N'));New-Item -ItemType Directory $work|Out-Null
if($Dynamic){
 $fixture=& "$PSScriptRoot/Build-LinuxMuslProgram.ps1" -NoBuildLibc -MainSource "$moco/src/colinux/os/uwp/user/programs/m34_inventory_test.c" -OutputDirectory "$work/build"
 $fixture|Add-Member ProfilePath ($fixture.ElfPath+'.moco')
}else{
 $fixture=& "$PSScriptRoot/Build-LinuxProgram.ps1" -Source "$moco/src/colinux/os/uwp/user/programs/m34_inventory_test.c" -Name m34-process -Libc
}
# Every raw SYSCALL in this trusted fixture must pass through a named profile
# site; test programs never issue unprofiled host syscalls.
$symbols=& 'C:/Program Files/LLVM/bin/llvm-nm.exe' --defined-only $fixture.ElfPath
$sites=@($symbols|ForEach-Object{if($_ -match '^([0-9a-fA-F]+)\s+\w\s+moco_[A-Za-z0-9_]+_site$'){[Convert]::ToUInt64($Matches[1],16)}})
$disassembly=& 'C:/Program Files/LLVM/bin/llvm-objdump.exe' -d --no-show-raw-insn $fixture.ElfPath
foreach($line in $disassembly){if($line -match '^\s*([0-9a-fA-F]+):\s+syscall\s*$'){if([Convert]::ToUInt64($Matches[1],16) -notin $sites){throw "Unprofiled syscall in M34 fixture: $line"}}}

$image="$work/home.img";Copy-Item "$project/Assets/LinuxHomeSeed.img" $image
$probe="$moco/.native-kernel/host/kernel_boot_probe.exe";$busybox="$project/Assets/LinuxUserspace/busybox.elf"
function Probe([string[]]$Arguments,[string]$Name){
 $p=Start-Process $probe -ArgumentList @($Arguments|ForEach-Object{'"'+$_+'"'}) -WindowStyle Hidden -PassThru -RedirectStandardOutput "$work/$Name.log" -RedirectStandardError "$work/$Name.stderr"
 try{if(!$p.WaitForExit(180000)){$p.Kill($true);$p.WaitForExit();throw "M34 timeout: $Name; $work"};$code=$p.ExitCode}finally{$p.Dispose()}
 $text=Get-Content "$work/$Name.log" -Raw
 if($code -or $text.Contains('LKL HOST PANIC')){Get-Content "$work/$Name.log" -Tail 45|Out-Host;throw "M34 $Name failed exit=$code; $work"};return $text
}
$oldTls=$env:MOCO_FORCE_SOFTWARE_TLS;$oldLog=$env:MOCO_DIAGNOSTIC_LOG
try{
 $env:MOCO_FORCE_SOFTWARE_TLS='1';$env:MOCO_DIAGNOSTIC_LOG="$work/runtime.jsonl"
 $null=Probe @('install',$image,$fixture.ElfPath,$fixture.ProfilePath,'m34-process') 'prepare'
 if($Dynamic){
  $null=Probe @('install',$image,$fixture.Needed,($fixture.Needed+'.moco'),'m34-needed') 'needed'
  $null=Probe @('install',$image,$fixture.Plugin,($fixture.Plugin+'.moco'),'m34-late') 'late'
  $setup="$work/setup.txt";[IO.File]::WriteAllText($setup,"cp /home/apps/m34-needed/program /home/apps/m34-process/libneeded.so`ncp /home/apps/m34-needed/program.moco /home/apps/m34-process/libneeded.so.moco`ncp /home/apps/m34-late/program /home/apps/m34-process/liblate.so`ncp /home/apps/m34-late/program.moco /home/apps/m34-process/liblate.so.moco`n")
  $null=Probe @('script-musl',$image,$setup,$fixture.Interpreter,($fixture.Interpreter+'.moco')) 'setup'
 }
 $cases=@();foreach($name in @('audio','live','video','storage','topology','readonly')|Where-Object{$Case -eq 'All' -or $_ -eq $Case}){
  $script="$work/$name.txt";[IO.File]::WriteAllText($script,"exec /home/apps/m34-process/program $name $((Get-Item $image).Length)`n")
  $text=if($Dynamic){Probe @('script-musl',$image,$script,$fixture.Interpreter,($fixture.Interpreter+'.moco')) $name}else{Probe @('script-busybox',$image,$script,$busybox) $name}
  if(!$text.Contains('M34 INVENTORY PASS')-or !$text.Contains('SCRIPT status=0; exit=0;')){Get-Content "$work/$name.log" -Tail 45|Out-Host;throw "Missing M34 completion: $name; $work"}
  $cases+=[pscustomobject]@{Case=$name;Passed=$true;Log="$work/$name.log"}
 }
 if(!$Dynamic -and $Case -eq 'All'){
  function Unix([string]$path){'/'+$path.Substring(0,1).ToLower()+$path.Substring(2).Replace([char]92,[char]47)}
  foreach($fs in @('vfat','ntfs3')){
   $volume="$work/$fs.img";$stream=[IO.File]::Open($volume,[IO.FileMode]::CreateNew);try{$stream.SetLength(67108864)}finally{$stream.Dispose()}
   $format=if($fs -eq 'vfat'){"'$(Unix "$moco/.native-kernel/build-dosfstools/src/mkfs.fat.exe")' -F 32 '$(Unix $volume)'"}else{"'$(Unix "$moco/.native-kernel/build-ntfsprogs/ntfsprogs/mkntfs.exe")' -F -Q '$(Unix $volume)'"}
   & C:/msys64/usr/bin/bash.exe -lc $format *> "$work/$fs-format.log";if($LASTEXITCODE){throw 'Formatting fixture failed'}
   foreach($mode in @('ro','rw')){
    $name="$fs-$mode";$script="$work/$name.txt";$ro=if($mode -eq 'ro'){1}else{0};[IO.File]::WriteAllText($script,"exec /home/apps/m34-process/program data 67108864 $ro $fs`n")
    $text=Probe @('script-volume',$image,$script,$volume,'auto',$mode) $name
    if(!$text.Contains('M34 INVENTORY PASS')){throw "Missing M34 $name"};$cases+=[pscustomobject]@{Case=$name;Passed=$true;Log="$work/$name.log"}
   }
  }
  $usb=[IO.Path]::GetFullPath("$work/removable");New-Item -ItemType Directory "$usb/DriveA" -Force|Out-Null;[IO.File]::WriteAllText("$usb/DriveA/check.txt",'fixture')
  foreach($mode in @('ro','rw')){
   $name="usb-$mode";$script="$work/$name.txt";$write=if($mode -eq 'rw'){1}else{0};[IO.File]::WriteAllText($script,"exec /home/apps/m34-process/program usb $write`n")
   $command=if($write){'script-usb-write'}else{'script-usb'};$text=Probe @($command,$image,$script,$usb) $name
   if(!$text.Contains('M34 INVENTORY PASS')){throw "Missing M34 $name"};$cases+=[pscustomobject]@{Case=$name;Passed=$true;Log="$work/$name.log"}
  }
 }
 & "$PSScriptRoot/Test-LinuxHomeImage.ps1" -ImagePath $image|Out-Host
 [pscustomobject]@{Milestone='M34';Passed=$true;Work=$work;Cases=$cases;Dynamic=[bool]$Dynamic;StaticMuslSha256=(Get-FileHash "$moco/.native-kernel/musl-native/lib/libc.a").Hash;SharedMuslSha256=(Get-FileHash "$moco/.native-kernel/musl-shared/lib/libc.so").Hash;ElfPath=$fixture.ElfPath;ElfSha256=(Get-FileHash $fixture.ElfPath).Hash;ProbeSha256=(Get-FileHash $probe).Hash;FixtureSourceSha256=(Get-FileHash "$moco/src/colinux/os/uwp/user/programs/m34_inventory_test.c").Hash;HardwareExecuted=$false;AppContainerExecuted=$false;PackageInstalled=$false;CertificateImported=$false}|ConvertTo-Json -Depth 5|Set-Content (Join-Path $v $(if($Dynamic){"m34-dynamic-$Case-validation.json"}elseif($Case -eq 'All'){'m34-process-validation.json'}else{"m34-process-$Case-validation.json"}))
 Write-Output "PASS: M34 cases $Case; $work"
}finally{$env:MOCO_FORCE_SOFTWARE_TLS=$oldTls;$env:MOCO_DIAGNOSTIC_LOG=$oldLog}


