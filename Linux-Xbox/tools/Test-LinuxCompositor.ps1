#requires -Version 7.0
param([switch]$CliOnly,[switch]$NoBuild,[switch]$NoBuildDependencies,[switch]$NoPresenter)
$ErrorActionPreference='Stop'
if(!$CliOnly) { throw 'Use -CliOnly; no package deployment or registration.' }
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$moco=[IO.Path]::GetFullPath((Join-Path $project '../MoCoLinux'))
$evidence=Join-Path $project 'validation'; New-Item -ItemType Directory -Force $evidence | Out-Null
if(!$NoBuild) {
 & (Join-Path $PSScriptRoot 'Build-LinuxCompositor.ps1') -NoBuildDependencies:$NoBuildDependencies | Out-Host
 & (Join-Path $moco 'src/colinux/os/uwp/kernel/build-host.cmd') | Out-Host
 if($LASTEXITCODE) { throw 'Host build failed' }
}
$image=Join-Path $moco ('.native-kernel/compositor-'+[guid]::NewGuid().ToString('N')+'.img')
Copy-Item (Join-Path $project 'Assets/LinuxHomeSeed.img') $image
$capture=Join-Path $evidence 'm4-scene.bgra'
$libc=Join-Path $moco '.native-kernel/musl-shared/lib/libc.so'
$bundle=Join-Path $project 'Assets/LinuxGraphics'
$allChecks=[Collections.Generic.List[string]]::new()
foreach($mode in @('graphics','graphics-shell')) {
$out=Join-Path $evidence $(if($mode -eq 'graphics'){'m4-runtime.log'}else{'m4-shell.log'})
$err=$out+'.stderr'
$arguments=@($mode,$image,$libc,($libc+'.moco'),$bundle,$capture) | ForEach-Object { '"'+$_+'"' }
$process=Start-Process (Join-Path $moco '.native-kernel/host/kernel_boot_probe.exe') -ArgumentList $arguments -WindowStyle Hidden -PassThru -RedirectStandardOutput $out -RedirectStandardError $err
try {
 if(!$process.WaitForExit(60000)) { $process.Kill($true); $process.WaitForExit(); throw 'Wayland compositor timed out' }
 $status=$process.ExitCode
} finally { $process.Dispose() }
$report=Get-Content $out -Raw
$markers=@(
 'GRAPHICS scene: two independent wl_shm clients, alpha and stacking OK',
 'client-red: configure 440x320 ack','client-blue: configure 1280x720 ack',
 'client-red: key 30 0','client-blue: key 48 0','client-blue: key 42 0',
 'client-blue: modifiers 1','client-red: wheel',
 'client-negative: Linux flock contention and atomic frame EFAULT/EINVAL OK',
 'client-negative: SO_PEERCRED native PID, fork snapshot and closed-peer lifetime OK',
 'client-red: compositor peer PID OK','client-blue: compositor peer PID OK',
 'client-negative: unsealed, oversized and unsafe-resize wl_shm pools rejected OK',
 'client-red: frame callback OK','client-blue: frame callback OK',
 'client-red: disconnected','client-blue: disconnected','wayland: clients reaped',
 'clients=3; failure=0','GRAPHICS status=0; exit=0; stage=7; capture=1;',
 'mount=0; unmount=0; sync=0; flush=0'
)
if($mode -eq 'graphics-shell') {
 $markers=@($markers | Where-Object { !($_.StartsWith('client-negative:') -or $_ -eq 'wayland: clients reaped' -or $_.StartsWith('clients=3;') -or $_.StartsWith('GRAPHICS status=')) })
 $markers+=@('clients=2; failure=0','GRAPHICS status=0; exit=0; stage=8; capture=1;','wayland: status=0','linux$ exit')
}
foreach($marker in $markers) { if($status -or !$report.Contains($marker)) { $report | Out-Host; throw "Compositor $mode failed ($status): $marker" }; $allChecks.Add($mode+': '+$marker) }
}
$bytes=[IO.File]::ReadAllBytes($capture)
if($bytes.Length -ne 1280*720*4) { throw 'Invalid composed frame size' }
# A lossless, top-down BMP of the guest output; no desktop capture or input automation.
$bmp=Join-Path $evidence 'm4-scene.bmp'
$writer=[IO.BinaryWriter]::new([IO.File]::Create($bmp))
try {
 $writer.Write([byte[]]@(0x42,0x4d)); $writer.Write([int](54+$bytes.Length)); $writer.Write([int]0); $writer.Write([int]54)
 $writer.Write([int]40); $writer.Write([int]1280); $writer.Write([int]-720); $writer.Write([uint16]1); $writer.Write([uint16]32)
 $writer.Write([int]0); $writer.Write([int]$bytes.Length); foreach($i in 1..4) { $writer.Write([int]0) }; $writer.Write($bytes)
} finally { $writer.Dispose() }
if(!$NoPresenter) {
 $previous=$env:MOCO_COMPOSITOR_FRAME; $env:MOCO_COMPOSITOR_FRAME=$capture
 try {
  & (Join-Path $PSScriptRoot 'Test-NativeHost.cmd') *> (Join-Path $evidence 'm4-native-tests.log')
  if($LASTEXITCODE) { throw 'Native presenter tests failed' }
  if(!(Get-Content (Join-Path $evidence 'm4-native-tests.log') -Raw).Contains('actual libweston composed frame, all RGB pixels through Direct2D/WARP readback')) { throw 'Missing actual-frame readback' }
 } finally { $env:MOCO_COMPOSITOR_FRAME=$previous }
}
& (Join-Path $PSScriptRoot 'Test-LinuxHomeImage.ps1') -ImagePath $image | Out-Host
[pscustomobject]@{Component='M4';ExitCode=$status;Checks=$allChecks;Frame=$bmp;FrameSha256=(Get-FileHash $capture -Algorithm SHA256).Hash;PresenterChecked=(!$NoPresenter);PackageInstalled=$false} | ConvertTo-Json -Depth 3 | Set-Content (Join-Path $evidence 'm4-summary.json')
Write-Output 'PASS: real libweston/Pixman, XDG clients, wl_shm/SCM_RIGHTS, UWP frame/input transport and scripted presentation; no package installation.'
