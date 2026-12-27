#requires -Version 7.0
param([switch]$NoBuild)
$ErrorActionPreference='Stop'
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'));$moco=[IO.Path]::GetFullPath((Join-Path $project '../MoCoLinux'));$validation=Join-Path $project 'validation'
if(!$NoBuild) {
 & "$PSScriptRoot/Build-LinuxGraphics.ps1" -NoBuildMusl *> "$validation/m15-graphics-build.log"
 & "$PSScriptRoot/Build-LinuxCompositor.ps1" -NoBuildDependencies *> "$validation/m15-frontend-build.log"
 & "$moco/src/colinux/os/uwp/kernel/build-host.cmd" *> "$validation/m15-host-build.log";if($LASTEXITCODE){throw 'GPU host build failed'}
 & "$PSScriptRoot/build-gpu-tests.cmd" *> "$validation/m15-gpu-tests-build.log";if($LASTEXITCODE){throw 'GPU test build failed'}
}
$work=Join-Path $validation ('m15-gpu-'+[guid]::NewGuid().ToString('N'));New-Item -ItemType Directory $work|Out-Null
foreach($backend in @('warp','hardware')) {
 & "$project/x64/GpuTests/gpu_compositor_tests.exe" $backend *> "$work/$backend.log"
 if($LASTEXITCODE){throw "GPU component test failed: $backend"}
}
$probe=Join-Path $moco '.native-kernel/host/kernel_boot_probe.exe';$image=Join-Path $work 'home.img';Copy-Item "$project/Assets/LinuxHomeSeed.img" $image
function Invoke-Probe($arguments,$name) {
 $stdout=Join-Path $work ($name+'.log');$stderr=$stdout+'.stderr';$quoted=@($arguments|ForEach-Object {'"'+$_+'"'})
 $p=Start-Process $probe -ArgumentList $quoted -WindowStyle Hidden -PassThru -RedirectStandardOutput $stdout -RedirectStandardError $stderr
 try{if(!$p.WaitForExit(60000)){$p.Kill($true);$p.WaitForExit();throw "GPU case timed out: $name"};$status=$p.ExitCode}finally{$p.Dispose()}
 $report=Get-Content $stdout -Raw
 if($status){Get-Content $stdout -Tail 35|Out-Host;throw "GPU case failed: $name exit=$status"}
 return $report
}
$oldTls=$env:MOCO_FORCE_SOFTWARE_TLS;$oldLog=$env:MOCO_DIAGNOSTIC_LOG;$oldBackend=$env:MOCO_GRAPHICS_BACKEND
try {
 $env:MOCO_FORCE_SOFTWARE_TLS='1';$env:MOCO_GRAPHICS_BACKEND=$null;$env:MOCO_DIAGNOSTIC_LOG="$work/bridge.jsonl"
 $fixture=& "$PSScriptRoot/Build-LinuxProgram.ps1" -Source "$moco/src/colinux/os/uwp/user/programs/gpu_bridge_test.c" -Name gpu-bridge -OutputDirectory "$work/fixture" -Libc
 $null=Invoke-Probe @('install',$image,$fixture.ElfPath,$fixture.ProfilePath,'gpu-bridge') 'stage-bridge'
 [IO.File]::WriteAllText("$work/bridge.txt","exec /home/apps/gpu-bridge/program`n")
 $report=Invoke-Probe @('script',$image,"$work/bridge.txt") 'bridge'
 if(!$report.Contains('GPU bridge immutable copy/cache/atomic validation/readback OK hardware=1 frames=3 uploads=2') -or !$report.Contains('SCRIPT status=0; exit=0;')){throw 'Missing GPU guest ABI evidence'}
 $libc=Join-Path $moco '.native-kernel/musl-shared/lib/libc.so'
 foreach($backend in @('cpu','gpu')) {
  $env:MOCO_GRAPHICS_BACKEND=$(if($backend -eq 'cpu'){'cpu'}else{$null});$env:MOCO_DIAGNOSTIC_LOG="$work/$backend.jsonl"
  $report=Invoke-Probe @('graphics',$image,$libc,($libc+'.moco'),"$project/Assets/LinuxGraphics","$work/$backend.bgra") $backend
  if(!$report.Contains('GRAPHICS status=0; exit=0; stage=7; capture=1;')){throw "Missing compositor completion: $backend"}
  if($backend -eq 'gpu' -and !$report.Contains('wayland: libweston UWP GPU scene active')){throw 'Real GPU scene was not exercised'}
 }
 & C:/msys64/ucrt64/bin/python.exe -X utf8 "$PSScriptRoot/test_m15_pixels.py" "$work/cpu.bgra" "$work/gpu.bgra" "$work/pixels.json"
 if($LASTEXITCODE){throw 'CPU/GPU scene mismatch'}
 & "$PSScriptRoot/Test-LinuxHomeImage.ps1" -ImagePath $image|Out-Host
 [pscustomobject]@{Milestone='M15';Passed=$true;Work=$work;HardwareExecuted=$true;WarpExecuted=$true;GuestAbiValidated=$true;CpuGpuPixels=(Get-Content "$work/pixels.json" -Raw|ConvertFrom-Json);XboxExecuted=$false;AppContainerExecuted=$false;PackageInstalled=$false;CertificateImported=$false}|ConvertTo-Json -Depth 6|Set-Content "$validation/m15-gpu-validation.json"
} finally {$env:MOCO_FORCE_SOFTWARE_TLS=$oldTls;$env:MOCO_DIAGNOSTIC_LOG=$oldLog;$env:MOCO_GRAPHICS_BACKEND=$oldBackend}
Write-Output 'PASS: UWP GPU composition, hardware/WARP, Linux ABI and real Weston CPU/GPU differential; no package installation.'
