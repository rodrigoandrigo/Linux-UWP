#requires -Version 7.0
param([switch]$NoBuild)
$ErrorActionPreference='Stop'
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'));$moco=[IO.Path]::GetFullPath((Join-Path $project '../MoCoLinux'));$validation=Join-Path $project 'validation'
if(!$NoBuild){& "$moco/src/colinux/os/uwp/kernel/build-host.cmd" *> "$validation/m17-host-build.log";if($LASTEXITCODE){throw 'Host build failed'}}
$work=Join-Path $validation ('m17-usb-'+[guid]::NewGuid().ToString('N'));New-Item -ItemType Directory $work|Out-Null
$image=Join-Path $work 'home.img';Copy-Item "$project/Assets/LinuxHomeSeed.img" $image
$fixture=Join-Path $work 'removable';$drive=Join-Path $fixture 'test-drive';New-Item -ItemType Directory "$drive/subdir","$fixture/second-drive" -Force|Out-Null
foreach($name in @('readonly.txt','locked.txt','hidden.exe','noextension')){[IO.File]::WriteAllText("$drive/$name",'preserve')}
[IO.File]::WriteAllText("$drive/subdir/hidden.exe",'preserve hidden child')
(Get-Item "$drive/readonly.txt").IsReadOnly=$true
$control=@{};Get-ChildItem $fixture -File -Recurse|ForEach-Object{$control[$_.FullName]=(Get-FileHash -LiteralPath $_.FullName).Hash}
$probe=Join-Path $moco '.native-kernel/host/kernel_boot_probe.exe'
function Invoke-Probe($arguments,$name){
 $stdout=Join-Path $work "$name.log";$stderr=Join-Path $work "$name.stderr"
 $p=Start-Process $probe -ArgumentList @($arguments|ForEach-Object{'"'+$_+'"'}) -WindowStyle Hidden -PassThru -RedirectStandardOutput $stdout -RedirectStandardError $stderr
 try{if(!$p.WaitForExit(90000)){$p.Kill($true);$p.WaitForExit();throw "Timeout: $name"};$status=$p.ExitCode}finally{$p.Dispose()}
 $text=Get-Content $stdout -Raw;if($status){Get-Content $stdout -Tail 35|Out-Host;throw "Failed $name ($status)"};$text
}
$oldTls=$env:MOCO_FORCE_SOFTWARE_TLS;$oldLog=$env:MOCO_DIAGNOSTIC_LOG
try{
 $env:MOCO_FORCE_SOFTWARE_TLS='1';$env:MOCO_DIAGNOSTIC_LOG="$work/runtime.jsonl"
 $locked=[IO.File]::Open("$drive/locked.txt",[IO.FileMode]::Open,[IO.FileAccess]::ReadWrite,[IO.FileShare]::None)
 try{$provider=Invoke-Probe @('usb-write-provider',$fixture) 'provider'}finally{$locked.Dispose()}
 if(!$provider.Contains('recreate=PASS; fixture=1')){throw 'Provider write/permission/lifecycle checks failed'}
 $artifact=& "$PSScriptRoot/Build-LinuxProgram.ps1" -Source "$moco/src/colinux/os/uwp/user/programs/usb_write_test.c" -Name usb-write -OutputDirectory "$work/program" -Libc
 $null=Invoke-Probe @('install',$image,$artifact.ElfPath,$artifact.ProfilePath,'usb-write') 'install'
 foreach($phase in @('write','pause','flush-error','verify')){
  $env:MOCO_DIAGNOSTIC_LOG="$work/$phase-runtime.jsonl"
  $commands=Join-Path $work "$phase.txt";[IO.File]::WriteAllText($commands,"exec /home/apps/usb-write/program $phase`n")
  $mode=if($phase -eq 'pause'){'script-usb-checkpoint'}elseif($phase -eq 'flush-error'){'script-usb-flush-error'}else{'script-usb-write'}
  $text=Invoke-Probe @($mode,$image,$commands,$fixture) $phase
  $usbStatus=if($phase -eq 'flush-error'){'USB_NAMESPACE mount=0; unmount=-5; fixture=1;'}else{'USB_NAMESPACE mount=0; unmount=0; fixture=1;'}
  if(!$text.Contains($usbStatus) -or !$text.Contains('SCRIPT status=0; exit=0;') -or !$text.Contains('unmount=0; sync=0; flush=0; signal=0;') -or !$text.Contains('usb-write:') -or $text.Contains('FAIL')){throw "Incomplete evidence: $phase"}
  if($phase -eq 'flush-error' -and !$text.Contains('injected flush EIO propagated by syncfs/fsync/close; descriptor safely retired OK')){throw 'Flush error propagation not exercised'}
  if($phase -eq 'write' -and $text -notmatch 'USB_WRITE written=[1-9][0-9]*; flushes=[1-9][0-9]*; mutations=[1-9][0-9]*'){throw 'Missing real write/flush counters'}
  if($phase -eq 'pause' -and (!$text.Contains('USB_CHECKPOINT passed=1; pauses=1; resumes=1') -or !$text.Contains('active descriptor, checkpoint flush and resume preserved data OK'))){throw 'Active USB checkpoint not preserved'}
 }
 $expected=[byte[]]::new(262181);for($i=0;$i -lt $expected.Length;$i++){$expected[$i]=($i*13+7)-band 255}
 $actual=[IO.File]::ReadAllBytes("$drive/write-area/final.bin");if(![Linq.Enumerable]::SequenceEqual([byte[]]$expected,[byte[]]$actual)){throw 'Host independently read wrong persisted bytes'}
 $utf8=[IO.File]::ReadAllText("$drive/write-area/a$([char]0xe7)$([char]0xe3)o.txt");if($utf8 -cne "a$([char]0xe7)$([char]0xe3)o $([char]0xf5) $([char]0xe3)`n"){throw 'Host UTF-8 content mismatch'}
 if([IO.File]::ReadAllText("$drive/write-area/atomic.txt") -cne 'desktop save' -or (Test-Path "$drive/write-area/atomic.txt.moco-tmp")){throw 'Existing desktop atomic-save helper failed'}
 foreach($path in $control.Keys){if((Get-FileHash -LiteralPath $path).Hash -ne $control[$path]){throw "Unrelated fixture data changed: $path"}}
 if((Test-Path "$fixture/root.txt") -or (Test-Path "$fixture/second-drive/moved.bin") -or (Test-Path "$drive/write-area/hidden.exe") -or (Test-Path "$drive/write-area/delete.txt")){throw 'Guarded operation changed host filesystem'}
 $append=[IO.File]::ReadAllBytes("$drive/write-area/append.txt");if($append.Length -ne 1024){throw 'Append length changed'}
 $a=0;$b=0;for($offset=0;$offset -lt 1024;$offset+=32){$c=$append[$offset];if($c -eq 65){$a++}elseif($c -eq 66){$b++}else{throw 'Append record corrupt'};for($j=0;$j -lt 31;$j++){if($append[$offset+$j] -ne $c){throw 'Append records overlap'}};if($append[$offset+31] -ne 10){throw 'Append separator corrupt'}}
 if($a -ne 16 -or $b -ne 16){throw 'Append records missing'}
 $diagnostics=Get-Content "$work/pause-runtime.jsonl" -Raw;if(!$diagnostics.Contains('external stream checkpoint; status=0')){throw 'Missing actual kernel-to-broker checkpoint flush'}
 & "$PSScriptRoot/Test-LinuxHomeImage.ps1" -ImagePath $image|Out-Host
 [pscustomobject]@{Milestone='M17';Passed=$true;Work=$work;WindowsStorageExecuted=$true;LinuxFuseExecuted=$true;IndependentHostBytesVerified=$true;NewProcessPersistenceVerified=$true;UnrelatedDataPreserved=$true;ConcurrentAppendRecords=32;ReadOnlyAndSharingErrorsVerified=$true;SuspendFlushResumeVerified=$true;InjectedFlushErrorAndCloseRetirementVerified=$true;DesktopAtomicSaveHelperVerified=$true;HardwareExecuted=$false;AppContainerExecuted=$false;PackageInstalled=$false;CertificateImported=$false}|ConvertTo-Json|Set-Content "$validation/m17-usb-write-validation.json"
 Write-Output 'PASS M17: Windows.Storage writes through real Linux FUSE, host byte comparison and new-process persistence'
}finally{$env:MOCO_FORCE_SOFTWARE_TLS=$oldTls;$env:MOCO_DIAGNOSTIC_LOG=$oldLog}
