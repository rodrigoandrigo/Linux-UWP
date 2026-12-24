#requires -Version 7.0
param([switch]$CliOnly,[switch]$NoBuild,[switch]$NoBuildDependencies,[switch]$NoPresenter)
$ErrorActionPreference='Stop'
if(!$CliOnly) { throw 'Use -CliOnly; no package installation or registration.' }
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$moco=[IO.Path]::GetFullPath((Join-Path $project '../MoCoLinux'))
$evidence=Join-Path $project 'validation'; New-Item -ItemType Directory -Force $evidence | Out-Null
if(!$NoBuild) {
 & (Join-Path $PSScriptRoot 'Build-LinuxDesktop.ps1') -NoBuildDependencies:$NoBuildDependencies | Out-Host
 & (Join-Path $moco 'src/colinux/os/uwp/kernel/build-host.cmd') | Out-Host
 if($LASTEXITCODE) { throw 'Desktop host build failed' }
}
$image=Join-Path $moco ('.native-kernel/desktop-'+[guid]::NewGuid().ToString('N')+'.img')
Copy-Item (Join-Path $project 'Assets/LinuxHomeSeed.img') $image
$capture=Join-Path $evidence 'm5-scene.bgra'; $checks=[Collections.Generic.List[string]]::new()
$libc=Join-Path $moco '.native-kernel/musl-shared/lib/libc.so'
foreach($mode in @('desktop','desktop-verify')) {
 $out=Join-Path $evidence $(if($mode -eq 'desktop'){'m5-runtime.log'}else{'m5-persistence.log'})
 $arguments=@($mode,$image,$libc,($libc+'.moco'),(Join-Path $project 'Assets/LinuxGraphics'),$capture,(Join-Path $project 'Assets/LinuxUserspace/busybox.elf')) | ForEach-Object { '"'+$_+'"' }
 $process=Start-Process (Join-Path $moco '.native-kernel/host/kernel_boot_probe.exe') -ArgumentList $arguments -WindowStyle Hidden -PassThru -RedirectStandardOutput $out -RedirectStandardError ($out+'.stderr')
 try {if(!$process.WaitForExit(70000)) {$process.Kill($true);$process.WaitForExit();throw "Desktop timeout: $mode"};$status=$process.ExitCode}finally{$process.Dispose()}
 $report=Get-Content $out -Raw
 $markers=@('client-files: frame callback OK','client-editor: frame callback OK','client-terminal: frame callback OK',
  'terminal: BusyBox PTY started','session: logout requested','session: all applications and services reaped','sessiond: clean shutdown',
  'files: clean exit','editor: clean exit','terminal: shell reaped','terminal: clean exit','wayland: status=0',
  'DESKTOP status=0; exit=0; stage=10; capture=1;','mount=0; unmount=0; sync=0; flush=0',
  "linux`$ cat /home/Documents/note.txt`ndesktop persist ok", "linux`$ cat /home/Documents/terminal.txt`nterminal-ok", 'unsaved draft')
 if($mode -eq 'desktop') { $markers+=@('files: created /home/Documents/note.txt','editor: saved /home/Documents/note.txt bytes=19',
  'sessiond: settings saved light','session: services ready generation=2','session: restarting service','editor: unsaved recovery persisted',
  'session: reaped editor status=0','sessiond-probe: credentials, singleton, malformed records and immutable settings OK','sessiond-probe: journal size bound OK')
  if(([regex]::Matches($report,'session: launched editor pid=')).Count -ne 2) {throw 'Editor relaunch/slot reuse not exercised'}
 } else { $markers+=@('sessiond: ready theme=light','editor: opened /home/Documents/note.txt bytes=19') }
 $normalized=$report.Replace("`r`n","`n")
 foreach($marker in $markers) {if($status -or !$normalized.Contains($marker)) {$report | Out-Host;throw "Desktop $mode failed ($status): $marker"};$checks.Add($mode+': '+$marker)}
}
$bytes=[IO.File]::ReadAllBytes($capture);if($bytes.Length -ne 1280*720*4) {throw 'Invalid desktop frame size'}
$bmp=Join-Path $evidence 'm5-scene.bmp';$writer=[IO.BinaryWriter]::new([IO.File]::Create($bmp))
try {
 $writer.Write([byte[]]@(0x42,0x4d));$writer.Write([int](54+$bytes.Length));$writer.Write([int]0);$writer.Write([int]54)
 $writer.Write([int]40);$writer.Write([int]1280);$writer.Write([int]-720);$writer.Write([uint16]1);$writer.Write([uint16]32)
 $writer.Write([int]0);$writer.Write([int]$bytes.Length);foreach($i in 1..4){$writer.Write([int]0)};$writer.Write($bytes)
}finally{$writer.Dispose()}
if(!$NoPresenter) {
 $previous=$env:MOCO_COMPOSITOR_FRAME;$env:MOCO_COMPOSITOR_FRAME=$capture
 try {
  & (Join-Path $PSScriptRoot 'Test-NativeHost.cmd') *> (Join-Path $evidence 'm5-native-tests.log')
  if($LASTEXITCODE) {throw 'Desktop presenter tests failed'}
  if(!(Get-Content (Join-Path $evidence 'm5-native-tests.log') -Raw).Contains('actual libweston composed frame, all RGB pixels through Direct2D/WARP readback')) {throw 'Missing desktop WARP readback'}
 }finally{$env:MOCO_COMPOSITOR_FRAME=$previous}
}
& (Join-Path $PSScriptRoot 'Test-LinuxHomeImage.ps1') -ImagePath $image | Out-Host
[pscustomobject]@{Milestone='M5';Checks=$checks;Image=$image;Frame=$bmp;FrameSha256=(Get-FileHash $capture -Algorithm SHA256).Hash;PresenterChecked=(!$NoPresenter);PackageInstalled=$false} | ConvertTo-Json -Depth 3 | Set-Content (Join-Path $evidence 'm5-summary.json')
Write-Output 'PASS: desktop applications, BusyBox PTY, session services/restart, preferences, document persistence and clean logout; no package installation.'
