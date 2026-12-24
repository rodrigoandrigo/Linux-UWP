#requires -Version 7.0
param([switch]$NoBuild)
$ErrorActionPreference='Stop'
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'));$moco=[IO.Path]::GetFullPath((Join-Path $project '../MoCoLinux'));$validation=Join-Path $project 'validation'
if(!$NoBuild){& "$moco/src/colinux/os/uwp/kernel/build-host.cmd" *> "$validation/m12-host-build.log";if($LASTEXITCODE){throw 'Audio host build failed'}}
& "$moco/src/colinux/os/uwp/kernel/build-audio-test.cmd" *> "$validation/m12-audio-host-build.log";if($LASTEXITCODE){throw 'Audio lifecycle probe build failed'}
$work=Join-Path $validation ('m12-audio-'+[guid]::NewGuid().ToString('N'));New-Item -ItemType Directory $work|Out-Null
$probe=Join-Path $moco '.native-kernel/host/kernel_boot_probe.exe';$image=Join-Path $work 'home.img';Copy-Item "$project/Assets/LinuxHomeSeed.img" $image
function Invoke-Hidden($exe,$arguments,$name) {
 $stdout=Join-Path $work ($name+'.log');$stderr=Join-Path $work ($name+'.stderr');$quoted=@($arguments|ForEach-Object {'"'+$_+'"'})
 $p=Start-Process $exe -ArgumentList $quoted -WindowStyle Hidden -PassThru -RedirectStandardOutput $stdout -RedirectStandardError $stderr
 try{if(!$p.WaitForExit(45000)){$p.Kill($true);$p.WaitForExit();throw "Audio case timed out: $name"};$status=$p.ExitCode}finally{$p.Dispose()}
 $text=Get-Content $stdout -Raw
 if($status){Get-Content $stdout -Tail 35|Out-Host;throw "Audio case failed: $name exit=$status"}
 [pscustomobject]@{Text=$text;Log=$stdout}
}
$previousTls=$env:MOCO_FORCE_SOFTWARE_TLS;$previousLog=$env:MOCO_DIAGNOSTIC_LOG;$results=@()
try {
 $env:MOCO_FORCE_SOFTWARE_TLS='1';$env:MOCO_DIAGNOSTIC_LOG=Join-Path $work 'audio.jsonl'
 $hostResult=Invoke-Hidden "$moco/.native-kernel/host/host_audio_test.exe" @() 'host-lifecycle'
 if(!$hostResult.Text.Contains('consumed=32768 PCM-bytes OK') -or !$hostResult.Text.Contains('cleanup OK')){throw 'Missing actual renderer consumption/lifecycle evidence'}
 $results+=[pscustomobject]@{Case='host-lifecycle';Passed=$true;Log=$hostResult.Log}
 $uapi=Join-Path $moco '.native-kernel/build-graphics/uapi'
 $artifact=& "$PSScriptRoot/Build-LinuxProgram.ps1" -Source "$moco/src/colinux/os/uwp/user/programs/audio_test.c" -Name audio -OutputDirectory "$work/program" -Libc -IncludeDirectory @("$uapi/include","$uapi/arch/x86/include/generated/uapi","$moco/.native-kernel/lkl-source/include/uapi")
 $null=Invoke-Hidden $probe @('install',$image,$artifact.ElfPath,$artifact.ProfilePath,'audio') 'prepare'
 foreach($kind in @('playback','ready','invalid','inherit','threads','interrupt','pins','formats','exec','close')) {
  $file=Join-Path $work ($kind+'.txt');[IO.File]::WriteAllText($file,"exec /home/apps/audio/program $kind`n");$env:MOCO_DIAGNOSTIC_LOG=Join-Path $work ($kind+'.jsonl')
  $result=Invoke-Hidden $probe @('script',$image,$file) $kind
  if(!$result.Text.Contains('SCRIPT status=0; exit=0;') -or !$result.Text.Contains('unmount=0; sync=0; flush=0; signal=0;') -or !$result.Text.Contains(' OK') -or $result.Text.Contains('FAIL')){throw "Missing clean audio completion: $kind"}
  $results+=[pscustomobject]@{Case=$kind;Passed=$true;Log=$result.Log};Write-Output "PASS: M12 $kind"
 }
 & "$PSScriptRoot/Test-LinuxHomeImage.ps1" -ImagePath $image|Out-Host
 [pscustomobject]@{Milestone='M12';Passed=$true;Work=$work;Cases=$results;HostApi='XAudio2 UWP';GuestApi='OSS /dev/dsp playback';TestSamples='signed PCM zero (silence)';HardwareExecuted=$false;AppContainerExecuted=$false;AudibleValidated=$false;PackageInstalled=$false;CertificateImported=$false}|ConvertTo-Json -Depth 8|Set-Content "$validation/m12-all-validation.json"
}finally {$env:MOCO_FORCE_SOFTWARE_TLS=$previousTls;$env:MOCO_DIAGNOSTIC_LOG=$previousLog}

