#requires -Version 7.0
param([switch]$NoBuild)
$ErrorActionPreference='Stop'
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'));$moco=[IO.Path]::GetFullPath((Join-Path $project '../MoCoLinux'));$validation=Join-Path $project 'validation'
if(!$NoBuild){& "$moco/src/colinux/os/uwp/kernel/build-host.cmd" *> "$validation/m18-host-build.log";if($LASTEXITCODE){throw 'KMS host build failed'}}
$work=Join-Path $validation ('m18-kms-'+[guid]::NewGuid().ToString('N'));New-Item -ItemType Directory $work|Out-Null
$image=Join-Path $work 'home.img';Copy-Item "$project/Assets/LinuxHomeSeed.img" $image
$probe=Join-Path $moco '.native-kernel/host/kernel_boot_probe.exe'
function Probe($arguments,$name){
 $stdout=Join-Path $work "$name.log";$stderr=Join-Path $work "$name.stderr";$quoted=@($arguments|ForEach-Object{'"'+$_+'"'})
 $start=@{FilePath=$probe;WindowStyle='Hidden';PassThru=$true;RedirectStandardOutput=$stdout;RedirectStandardError=$stderr};if($quoted.Count){$start.ArgumentList=$quoted}
 $p=Start-Process @start
 try{if(!$p.WaitForExit(60000)){$p.Kill($true);$p.WaitForExit();throw "Timeout: $name"};$status=$p.ExitCode}finally{$p.Dispose()}
 $text=Get-Content $stdout -Raw;if($status){Get-Content $stdout -Tail 45|Out-Host;throw "KMS case failed: $name exit=$status"};$text
}
$oldTls=$env:MOCO_FORCE_SOFTWARE_TLS;$oldLog=$env:MOCO_DIAGNOSTIC_LOG;$oldCpu=$env:MOCO_LKL_CPU_PROBE
try{
 $env:MOCO_FORCE_SOFTWARE_TLS='1';$env:MOCO_DIAGNOSTIC_LOG="$work/runtime.jsonl"
 $hostTls=Probe @('host-tls') 'host-tls';if(!$hostTls.Contains('64 thread exits PASS')){throw 'Host TLS semantics failed'}
 $identities=Probe @('host-identities') 'host-identities';if(!$identities.Contains('256 unique thread tokens PASS')){throw 'Host thread identity/lifetime semantics failed'}
 $env:MOCO_LKL_CPU_PROBE='1';$cpu=Probe @() 'cpu-handoff';if($cpu -notmatch 'CPU_HANDOFF forced=100; releases=([0-9]+); passed=1' -or [int64]$Matches[1] -lt 100){throw 'Forced CPU no-handoff path failed'};$env:MOCO_LKL_CPU_PROBE=$null
 $artifact=& "$PSScriptRoot/Build-LinuxProgram.ps1" -Source "$moco/src/colinux/os/uwp/user/programs/drm_kms_test.c" -Name drm-kms -OutputDirectory "$work/program" -Libc -IncludeDirectory "$moco/.native-kernel/graphics-prefix/include/libdrm"
 $null=Probe @('install',$image,$artifact.ElfPath,$artifact.ProfilePath,'drm-kms') 'install'
 $commands=Join-Path $work 'commands.txt';[IO.File]::WriteAllText($commands,"exec /home/apps/drm-kms/program`n")
 $text=Probe @('script',$image,$commands) 'kms'
 if(!$text.Contains('KMS: Linux DRM UAPI, dumb mmap, modeset, GPU pixels, flip events/epoll, master, dup, lifetime and negatives OK') -or !$text.Contains('SCRIPT status=0; exit=0;') -or !$text.Contains('unmount=0; sync=0; flush=0; signal=0;') -or $text.Contains('FAIL')){Get-Content "$work/kms.log" -Tail 40|Out-Host;throw 'Incomplete DRM/KMS evidence'}
 $log=Get-Content "$work/runtime.jsonl" -Raw;if(!$log.Contains('M18 KMS scanout submitted; sequence=3')){throw 'No real KMS presentation'}
 $atomic=& "$PSScriptRoot/Build-LinuxProgram.ps1" -Source "$moco/src/colinux/os/uwp/user/programs/drm_atomic_test.c" -Name drm-atomic -OutputDirectory "$work/atomic" -Libc -IncludeDirectory "$moco/.native-kernel/graphics-prefix/include/libdrm"
 $null=Probe @('install',$image,$atomic.ElfPath,$atomic.ProfilePath,'drm-atomic') 'install-atomic'
 [IO.File]::WriteAllText($commands,"exec /home/apps/drm-atomic/program`n")
 $result=Probe @('script',$image,$commands) 'atomic'
 if(!$result.Contains('ATOMIC GEM sharing TEST_ONLY commit rollback events master GPU pixels OK')){throw 'Atomic/GEM validation failed'}
 $env:MOCO_GRAPHICS_PREFIX="$moco/.native-kernel/graphics-prefix"
 $dynamic=Join-Path $work 'libdrm-test.elf'
 & C:/msys64/ucrt64/bin/python.exe "$moco/src/colinux/os/uwp/user/programs/graphics_cc.py" -O2 -fPIC -Wall -Wextra -Werror "-I$moco/.native-kernel/graphics-prefix/include/libdrm" '-Wl,--dynamic-linker=/lib/ld-musl-x86_64.so.1' '-Wl,-z,now' '-Wl,--hash-style=both' "$moco/src/colinux/os/uwp/user/programs/drm_libdrm_test.c" -ldrm -o $dynamic
 if($LASTEXITCODE){throw 'Shared libdrm client build failed'}
 & "$moco/src/colinux/os/uwp/user/programs/New-ExecProfile.ps1" -ElfPath $dynamic|Out-Host
 $null=Probe @('install',$image,$dynamic,($dynamic+'.moco'),'libdrm-test') 'install-libdrm'
 [IO.File]::WriteAllText($commands,"exec /home/apps/libdrm-test/program`n")
 $loader=Join-Path $moco '.native-kernel/musl-shared/lib/libc.so';$text=Probe @('script-graphics',$image,$commands,$loader,($loader+'.moco'),"$project/Assets/LinuxGraphics") 'libdrm'
 if(!$text.Contains('libdrm: real shared library enumeration, dumb mmap, modeset, dirtyfb, pageflip callback and GPU pixels OK') -or !$text.Contains('SCRIPT status=0; exit=0;')){throw 'Real shared libdrm execution failed'}
 & "$PSScriptRoot/Test-LinuxHomeImage.ps1" -ImagePath $image|Out-Host
 [pscustomobject]@{Milestone='M18';Passed=$true;Work=$work;LinuxDrmModeHeaders=$true;AtomicValidated=$true;GemSharingValidated=$true;AtomicDiscoveryValidated=$true;RealSharedLibdrm=$true;VirtualKms=$true;DumbSharedMappings=$true;GpuPixelReadback=$true;PageFlipEventAndEpoll=$true;MasterAndLifetime=$true;ForcedNoHandoffReleases=100;HostTlsThreadExits=64;UniqueHostThreadTokens=256;HardwareExecuted=$false;AppContainerExecuted=$false;PackageInstalled=$false;CertificateImported=$false}|ConvertTo-Json|Set-Content "$validation/m18-kms-validation.json"
 Write-Output 'PASS: virtual DRM/KMS Linux UAPI, real GPU pixel readback and CPU handoff/TLS regressions; no installation'
}finally{$env:MOCO_FORCE_SOFTWARE_TLS=$oldTls;$env:MOCO_DIAGNOSTIC_LOG=$oldLog;$env:MOCO_LKL_CPU_PROBE=$oldCpu}
