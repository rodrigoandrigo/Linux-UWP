#requires -Version 7.0
param([switch]$NoBuild)
$ErrorActionPreference='Stop'
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$moco=[IO.Path]::GetFullPath((Join-Path $project '../MoCoLinux'))
$validation=Join-Path $project 'validation'
if(!$NoBuild){& "$moco/src/colinux/os/uwp/kernel/build-host.cmd" *> "$validation/m16-host-build.log";if($LASTEXITCODE){throw 'Host build failed'}}
$work=Join-Path $validation ('m16-usb-'+[guid]::NewGuid().ToString('N'));New-Item -ItemType Directory $work|Out-Null
$image=Join-Path $work 'home.img';Copy-Item "$project/Assets/LinuxHomeSeed.img" $image
$fixture=Join-Path $work 'removable';$drive=Join-Path $fixture 'test-drive';New-Item -ItemType Directory "$drive/subdir" -Force|Out-Null
$bytes=[byte[]]::new(262181);for($i=0;$i -lt $bytes.Length;$i++){$bytes[$i]=($i*17+3)-band 255};[IO.File]::WriteAllBytes("$drive/pattern.bin",$bytes)
[IO.File]::WriteAllText("$drive/subdir/a$([char]0xe7)$([char]0xe3)o.txt","a$([char]0xe7)$([char]0xe3)o $([char]0xf5) $([char]0xe3)`n",[Text.UTF8Encoding]::new($false))
[IO.File]::WriteAllText("$drive/hidden.exe",'excluded');[IO.File]::WriteAllText("$drive/noextension",'excluded')
$before=(Get-FileHash "$drive/pattern.bin").Hash
$probe=Join-Path $moco '.native-kernel/host/kernel_boot_probe.exe'
function Invoke-Probe($arguments,$name){
 $stdout=Join-Path $work "$name.log";$stderr=Join-Path $work "$name.stderr"
 $process=Start-Process $probe -ArgumentList @($arguments|ForEach-Object{'"'+$_+'"'}) -WindowStyle Hidden -PassThru -RedirectStandardOutput $stdout -RedirectStandardError $stderr
 try{if(!$process.WaitForExit(90000)){$process.Kill($true);$process.WaitForExit();throw "Timeout: $name"};$status=$process.ExitCode}finally{$process.Dispose()}
 $text=Get-Content $stdout -Raw;if($status){Get-Content $stdout -Tail 30|Out-Host;throw "Failed $name ($status)"};$text
}
$previousTls=$env:MOCO_FORCE_SOFTWARE_TLS;$previousLog=$env:MOCO_DIAGNOSTIC_LOG
try{
 $env:MOCO_FORCE_SOFTWARE_TLS='1';$env:MOCO_DIAGNOSTIC_LOG="$work/runtime.jsonl"
 $provider=Invoke-Probe @('usb-provider',$fixture) 'provider'
 if(!$provider.Contains('close=PASS; fixture=1')){throw 'Provider negative/lifecycle checks failed'}
 $artifact=& "$PSScriptRoot/Build-LinuxProgram.ps1" -Source "$moco/src/colinux/os/uwp/user/programs/usb_storage_test.c" -Name usb -OutputDirectory "$work/program" -Libc
 $null=Invoke-Probe @('install',$image,$artifact.ElfPath,$artifact.ProfilePath,'usb') 'install'
 $commands=Join-Path $work 'commands.txt';[IO.File]::WriteAllText($commands,"exec /home/apps/usb/program`n")
 $text=Invoke-Probe @('script-usb',$image,$commands,$fixture) 'usb'
 if($text -notmatch 'USB_NAMESPACE mount=0; unmount=0; fixture=1; roots=1; bytes=([1-9][0-9]*);' -or !$text.Contains('SCRIPT status=0; exit=0;') -or !$text.Contains('usb: brokered FUSE') -or $text.Contains('FAIL')){Get-Content "$work/usb.log" -Tail 35|Out-Host;throw 'Incomplete USB evidence'}
 if((Get-FileHash "$drive/pattern.bin").Hash -ne $before -or (Test-Path "$drive/new.txt")){throw 'Host fixture was modified'}
 & "$PSScriptRoot/Test-LinuxHomeImage.ps1" -ImagePath $image|Out-Host
 [pscustomobject]@{Milestone='M16';Passed=$true;Work=$work;BrokeredFiles=$true;ReadOnly=$true;HardwareExecuted=$false;AppContainerExecuted=$false;PackageInstalled=$false;CertificateImported=$false}|ConvertTo-Json|Set-Content "$validation/m16-usb-validation.json"
 Write-Output 'PASS M16: real Windows.Storage fixture through Linux FUSE'
}finally{$env:MOCO_FORCE_SOFTWARE_TLS=$previousTls;$env:MOCO_DIAGNOSTIC_LOG=$previousLog}
