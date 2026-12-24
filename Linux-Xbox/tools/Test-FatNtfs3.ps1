#requires -Version 7.0
param([switch]$NoBuild,[ValidateSet('All','fat12','fat16','fat32','ntfs3')][string]$Case='All')
$ErrorActionPreference='Stop'
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'));$moco=[IO.Path]::GetFullPath((Join-Path $project '../MoCoLinux'));$cache=Join-Path $moco '.native-kernel';$validation=Join-Path $project 'validation'
if(!$NoBuild){& "$PSScriptRoot/Build-FilesystemTestTools.ps1" *> "$validation/m14-test-tools-build.log";& "$moco/src/colinux/os/uwp/kernel/Prepare-LklKernel.ps1" *> "$validation/m14-kernel-build.log";& "$moco/src/colinux/os/uwp/kernel/build-host.cmd" *> "$validation/m14-host-build.log";if($LASTEXITCODE){throw 'Filesystem host build failed'}}
$work=Join-Path $validation ('m14-filesystems-'+[guid]::NewGuid().ToString('N'));New-Item -ItemType Directory $work|Out-Null
$probe=Join-Path $cache 'host/kernel_boot_probe.exe';$homeImage=Join-Path $work 'home.img';Copy-Item "$project/Assets/LinuxHomeSeed.img" $homeImage
function Unix($path){'/'+$path.Substring(0,1).ToLower()+$path.Substring(2).Replace([char]92,[char]47)}
function Bash($command,$name){$output=& C:/msys64/usr/bin/bash.exe -lc $command 2>&1;$code=$LASTEXITCODE;$output|Set-Content (Join-Path $work ($name+'.log'));if($code){$output|Out-Host;throw "Filesystem helper failed: $name exit=$code"}}
function Probe($arguments,$name,[switch]$Reject){
 $stdout=Join-Path $work ($name+'.log');$stderr=Join-Path $work ($name+'.stderr');$quoted=@($arguments|ForEach-Object {'"'+$_+'"'})
 $p=Start-Process $probe -ArgumentList $quoted -WindowStyle Hidden -PassThru -RedirectStandardOutput $stdout -RedirectStandardError $stderr
 try{if(!$p.WaitForExit(45000)){$p.Kill($true);$p.WaitForExit();throw "Filesystem case timed out: $name"};$status=$p.ExitCode}finally{$p.Dispose()}
 $text=Get-Content $stdout -Raw
 if(($Reject -and $status -eq 0) -or (!$Reject -and $status)){Get-Content $stdout -Tail 40|Out-Host;throw "Filesystem case failed: $name exit=$status"}
 [pscustomobject]@{Text=$text;Log=$stdout}
}
$oldTls=$env:MOCO_FORCE_SOFTWARE_TLS;$oldLog=$env:MOCO_DIAGNOSTIC_LOG;$cases=@();$negatives=@()
try {
 $env:MOCO_FORCE_SOFTWARE_TLS='1';$env:MOCO_DIAGNOSTIC_LOG=Join-Path $work 'runtime.jsonl'
 $artifact=& "$PSScriptRoot/Build-LinuxProgram.ps1" -Source "$moco/src/colinux/os/uwp/user/programs/volume_test.c" -Name volume -OutputDirectory "$work/program" -Libc
 $null=Probe @('install',$homeImage,$artifact.ElfPath,$artifact.ProfilePath,'volume') 'stage-program'
 $types=if($Case -eq 'All'){@('fat12','fat16','fat32','ntfs3')}else{@($Case)}
 foreach($type in $types){
  $image=Join-Path $work ($type+'.img');$size=switch($type){fat12{1474560};fat16{33554432};default{67108864}}
  $file=[IO.File]::Open($image,[IO.FileMode]::CreateNew);try{$file.SetLength($size)}finally{$file.Dispose()}
  $volume=Unix $image;$prefix=Unix $cache
  if($type -like 'fat*'){Bash "'$prefix/build-dosfstools/src/mkfs.fat.exe' -F $($type.Substring(3)) -n MOCO_TEST '$volume'" ($type+'-mkfs')}
  else {Bash "'$prefix/build-ntfsprogs/ntfsprogs/mkntfs.exe' -F -Q -L MOCO_TEST '$volume'" ($type+'-mkfs')}
  $driver=if($type -eq 'ntfs3'){'ntfs3'}else{'vfat'}
  foreach($phase in @('initial','verify','remount','readonly')) {
   $script=Join-Path $work ($type+'-'+$phase+'.txt');[IO.File]::WriteAllText($script,"exec /home/apps/volume/program $phase $driver`n")
   $env:MOCO_DIAGNOSTIC_LOG=Join-Path $work ($type+'-'+$phase+'.jsonl');$before=if($phase -eq 'readonly'){(Get-FileHash $image).Hash}else{''}
   $mode=if($phase -eq 'readonly'){'ro'}else{'rw'}
   $result=Probe @('script-volume',$homeImage,$script,$image,'auto',$mode) ($type+'-'+$phase)
   if(!$result.Text.Contains('SCRIPT status=0; exit=0;') -or !$result.Text.Contains("DATA_VOLUME filesystem=$driver; readonly=$(if($mode -eq 'ro'){1}else{0}); mount=0; unmount=0") -or !$result.Text.Contains('unmount=0; sync=0; flush=0; signal=0;') -or !$result.Text.Contains(' OK') -or $result.Text.Contains('FAIL')){Get-Content $result.Log -Tail 35|Out-Host;throw "Missing filesystem acceptance evidence: $type $phase"}
   if($phase -eq 'readonly' -and (Get-FileHash $image).Hash -ne $before){throw 'Read-only image was modified'}
   $cases+=[pscustomobject]@{Filesystem=$type;Driver=$driver;Phase=$phase;Passed=$true;ReadOnlyUnchanged=($phase -eq 'readonly');Log=$result.Log};Write-Output "PASS: M14 $type $phase"
  }
  if($type -eq 'fat16') {
   $script=Join-Path $work 'msdos-short.txt';[IO.File]::WriteAllText($script,"exec /home/apps/volume/program shortnames msdos`n")
   $result=Probe @('script-volume',$homeImage,$script,$image,'msdos','rw') 'msdos-shortnames'
   if(!$result.Text.Contains('filesystem=msdos; readonly=0; mount=0; unmount=0') -or !$result.Text.Contains('SCRIPT status=0; exit=0;') -or !$result.Text.Contains('MSDOS 8.3 read/write/casefold OK')){throw 'Explicit MSDOS acceptance failed'}
   $cases+=[pscustomobject]@{Filesystem='msdos';Phase='shortnames';Passed=$true;Log=$result.Log}
  }
  $before=(Get-FileHash $image).Hash
  if($driver -eq 'vfat'){Bash "'$prefix/build-dosfstools/src/fsck.fat.exe' -n '$volume'" ($type+'-check')}
  else {Bash "'$prefix/build-ntfsprogs/ntfsprogs/ntfsfix.exe' -n '$volume'" ($type+'-check')}
  if($driver -eq 'ntfs3') {
   $blob=Join-Path $work 'ntfs3-independent-content.bin';$out=Unix $blob
   Bash "LC_ALL=C.UTF-8 '$prefix/build-ntfsprogs/ntfsprogs/ntfscat.exe' '$volume' '/Long directory with spaces/ação õ café.txt' > '$out'" 'ntfs3-content'
   $bytes=[IO.File]::ReadAllBytes($blob);if($bytes.Length -ne 262181){throw 'Independent NTFS content length mismatch'}
   $expected=[byte[]]::new(262181);for($i=0;$i -lt $expected.Length;$i++){$expected[$i]=[byte](($i*73+19) -band 255)}
   [Text.Encoding]::ASCII.GetBytes('MMAP').CopyTo($expected,128)
   if(![Linq.Enumerable]::SequenceEqual[byte]($bytes,$expected)){throw 'Independent NTFS data bytes mismatch'}
   $cases+=[pscustomobject]@{Filesystem='ntfs3';Phase='independent-content';Passed=$true;Log=(Join-Path $work 'ntfs3-content.log')}
  }
  if((Get-FileHash $image).Hash -ne $before){throw 'Independent check modified image'}
  $cases+=[pscustomobject]@{Filesystem=$type;Phase='independent-check';Passed=$true;Log=(Join-Path $work ($type+'-check.log'))}
  $wrong=if($driver -eq 'ntfs3'){'vfat'}else{'ntfs3'};$script=Join-Path $work ($type+'-verify.txt')
  $null=Probe @('script-volume',$homeImage,$script,$image,$wrong,'rw') ($type+'-wrong-type') -Reject
  if((Get-FileHash $image).Hash -ne $before){throw 'Rejected type modified image'}
  $negatives+=[pscustomobject]@{Case=($type+'-wrong-type');Passed=$true;ImageUnchanged=$true}
 }
 $invalid=Join-Path $work 'invalid.img';[IO.File]::WriteAllBytes($invalid,[byte[]]::new(4096));$before=(Get-FileHash $invalid).Hash;$script=Join-Path $work 'invalid.txt';[IO.File]::WriteAllText($script,'exit')
 $null=Probe @('script-volume',$homeImage,$script,$invalid,'auto','rw') 'invalid-superblock' -Reject
 if((Get-FileHash $invalid).Hash -ne $before){throw 'Invalid image was modified'}
 $negatives+=[pscustomobject]@{Case='invalid-superblock';Passed=$true;ImageUnchanged=$true}
 & "$PSScriptRoot/Test-LinuxHomeImage.ps1" -ImagePath $homeImage|Out-Host
 [pscustomobject]@{Milestone='M14';Passed=$true;Work=$work;Cases=$cases;Negatives=$negatives;HomeFilesystem='existing Minix v3';Driver='built-in Linux FAT/VFAT and NTFS3';HostTransport='existing bounded BlockImage, two disks';HardwareExecuted=$false;AppContainerExecuted=$false;PackageInstalled=$false;CertificateImported=$false;HostVolumesMounted=$false}|ConvertTo-Json -Depth 7|Set-Content "$validation/m14-$($Case.ToLower())-validation.json"
}finally{$env:MOCO_FORCE_SOFTWARE_TLS=$oldTls;$env:MOCO_DIAGNOSTIC_LOG=$oldLog}
