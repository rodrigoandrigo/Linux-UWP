#requires -Version 7.0
param([switch]$NoBuild)
$ErrorActionPreference='Stop'
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'));$moco=[IO.Path]::GetFullPath((Join-Path $project '../MoCoLinux'));$validation=Join-Path $project 'validation';$programs=Join-Path $moco 'src/colinux/os/uwp/user/programs'
if(!$NoBuild){& "$PSScriptRoot/Build-LinuxAlsa.ps1" *> "$validation/m13-alsa-build.log";& "$moco/src/colinux/os/uwp/kernel/build-host.cmd" *> "$validation/m13-host-build.log";if($LASTEXITCODE){throw 'ALSA host build failed'}}
$work=Join-Path $validation ('m13-alsa-'+[guid]::NewGuid().ToString('N'));New-Item -ItemType Directory $work|Out-Null
$probe=Join-Path $moco '.native-kernel/host/kernel_boot_probe.exe';$image=Join-Path $work 'home.img';Copy-Item "$project/Assets/LinuxHomeSeed.img" $image
function Invoke-Probe($arguments,$name) {
 $stdout=Join-Path $work ($name+'.log');$stderr=Join-Path $work ($name+'.stderr');$quoted=@($arguments|ForEach-Object {'"'+$_+'"'})
 $p=Start-Process $probe -ArgumentList $quoted -WindowStyle Hidden -PassThru -RedirectStandardOutput $stdout -RedirectStandardError $stderr
 try{if(!$p.WaitForExit(45000)){$p.Kill($true);$p.WaitForExit();throw "ALSA case timed out: $name"};$status=$p.ExitCode}finally{$p.Dispose()}
 $text=Get-Content $stdout -Raw
 if($status){Get-Content $stdout -Tail 45|Out-Host;throw "ALSA case failed: $name exit=$status"}
 [pscustomobject]@{Text=$text;Log=$stdout}
}
$previousTls=$env:MOCO_FORCE_SOFTWARE_TLS;$previousLog=$env:MOCO_DIAGNOSTIC_LOG;$previousPrefix=$env:MOCO_GRAPHICS_PREFIX;$results=@()
try {
 $env:MOCO_FORCE_SOFTWARE_TLS='1';$env:MOCO_DIAGNOSTIC_LOG=Join-Path $work 'alsa.jsonl';$env:MOCO_GRAPHICS_PREFIX=Join-Path $moco '.native-kernel/graphics-prefix'
 $elf=Join-Path $work 'alsa.elf'
 & C:/msys64/ucrt64/bin/python.exe -X utf8 "$programs/graphics_cc.py" -O2 -Wall -Wextra -Werror -I "$moco/.native-kernel/build-alsa/include" "$programs/alsa_test.c" "$project/Assets/LinuxAlsa/libasound.so.2" '-Wl,--dynamic-linker=/lib/ld-musl-x86_64.so.1' '-Wl,-z,now' -o $elf
 if($LASTEXITCODE){throw 'Real libasound ELF client build failed'}
 & "$programs/New-ExecProfile.ps1" -ElfPath $elf
 $bootstrap=& "$PSScriptRoot/Build-LinuxProgram.ps1" -Source "$programs/alsa_bootstrap.c" -Name alsa-bootstrap -OutputDirectory "$work/bootstrap" -Libc
 $null=Invoke-Probe @('install',$image,$elf,($elf+'.moco'),'alsa') 'install-client'
 $null=Invoke-Probe @('install',$image,"$project/Assets/LinuxAlsa/libasound.so.2","$project/Assets/LinuxAlsa/libasound.so.2.moco",'asound') 'stage-library'
 $null=Invoke-Probe @('install',$image,$bootstrap.ElfPath,$bootstrap.ProfilePath,'alsa-bootstrap') 'stage-bootstrap'
 $uapi=Join-Path $moco '.native-kernel/lkl-source'
 $raw=& "$PSScriptRoot/Build-LinuxProgram.ps1" -Source "$programs/alsa_abi_test.c" -Name alsa-abi -OutputDirectory "$work/abi" -Libc -IncludeDirectory @("$moco/.native-kernel/graphics-prefix/include")
 $null=Invoke-Probe @('install',$image,$raw.ElfPath,$raw.ProfilePath,'alsa-abi') 'stage-abi'
 $loader=Join-Path $moco '.native-kernel/musl-shared/lib/libc.so'
 foreach($kind in @('playback','control','ready','pause','xrun','formats','invalid','convenience','tiny')) {
  $file=Join-Path $work ($kind+'.txt');[IO.File]::WriteAllText($file,"exec /home/apps/alsa-bootstrap/program $kind`n");$env:MOCO_DIAGNOSTIC_LOG=Join-Path $work ($kind+'.jsonl')
  $result=Invoke-Probe @('script-musl',$image,$file,$loader,($loader+'.moco')) $kind
  if(!$result.Text.Contains('SCRIPT status=0; exit=0;') -or !$result.Text.Contains('unmount=0; sync=0; flush=0; signal=0;') -or !$result.Text.Contains(' OK') -or $result.Text.Contains('FAIL')){throw "Missing clean ALSA completion: $kind"}
  $results+=[pscustomobject]@{Case=$kind;Passed=$true;Log=$result.Log};Write-Output "PASS: M13 $kind"
 }
 foreach($kind in @('abi','pins','signals')) {
  $file=Join-Path $work ($kind+'.txt');[IO.File]::WriteAllText($file,"exec /home/apps/alsa-abi/program $kind`n");$env:MOCO_DIAGNOSTIC_LOG=Join-Path $work ($kind+'.jsonl')
  $result=Invoke-Probe @('script',$image,$file) $kind
  if(!$result.Text.Contains('SCRIPT status=0; exit=0;') -or !$result.Text.Contains('unmount=0; sync=0; flush=0; signal=0;') -or !$result.Text.Contains(' OK') -or $result.Text.Contains('FAIL')){throw "Missing ABI completion: $kind"}
  $results+=[pscustomobject]@{Case=$kind;Passed=$true;Log=$result.Log};Write-Output "PASS: M13 $kind"
 }
 & "$PSScriptRoot/Test-LinuxHomeImage.ps1" -ImagePath $image|Out-Host
 [pscustomobject]@{Milestone='M13';Passed=$true;Work=$work;Cases=$results;AlsaLibVersion='1.2.13';DynamicLibrary=$true;GuestApi='ALSA hw PCM RW_INTERLEAVED and control';HostApi='existing HostPcm XAudio2 UWP';TestSamples='S16_LE zero (silence)';HardwareExecuted=$false;AppContainerExecuted=$false;AudibleValidated=$false;PackageInstalled=$false;CertificateImported=$false}|ConvertTo-Json -Depth 8|Set-Content "$validation/m13-all-validation.json"
}finally {$env:MOCO_FORCE_SOFTWARE_TLS=$previousTls;$env:MOCO_DIAGNOSTIC_LOG=$previousLog;$env:MOCO_GRAPHICS_PREFIX=$previousPrefix}
