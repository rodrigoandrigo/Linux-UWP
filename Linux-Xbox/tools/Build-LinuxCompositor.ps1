#requires -Version 7.0
param([switch]$NoBuildDependencies)
$ErrorActionPreference='Stop'
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$moco=[IO.Path]::GetFullPath((Join-Path $project '../MoCoLinux'))
$programs=Join-Path $moco 'src/colinux/os/uwp/user/programs'
$env:PATH='C:\msys64\ucrt64\bin;'+$env:PATH
if(!$NoBuildDependencies) { & (Join-Path $PSScriptRoot 'Build-LinuxGraphics.ps1') | Out-Host }
& python (Join-Path $programs 'build_graphics_frontend.py') $moco
if($LASTEXITCODE) { throw 'Compositor compilation failed' }
$prefix=Join-Path $moco '.native-kernel/graphics-prefix'
$output=Join-Path $project 'Assets/LinuxGraphics'
New-Item -ItemType Directory -Force $output | Out-Null
$files=@{}
foreach($name in @('moco-wayland','moco-wayland-client','moco-desktop-app','moco-sessiond')) { $files[$name]=Join-Path $moco ".native-kernel/build-graphics/frontend/$name" }
foreach($name in @('libweston-10.so.0','libweston-desktop-10.so.0','libwayland-server.so.0','libwayland-client.so.0','libpixman-1.so.0','libxkbcommon.so.0','libdrm.so.2','libffi.so.8')) { $files[$name]=Join-Path $prefix "lib/$name" }
$files['headless-backend.so']=Join-Path $prefix 'lib/libweston-10/headless-backend.so'
foreach($name in $files.Keys) {
 $target=Join-Path $output $name
 Copy-Item -LiteralPath $files[$name] -Destination $target -Force
 & (Join-Path $programs 'New-ExecProfile.ps1') -ElfPath $target | Out-Host
 if($LASTEXITCODE) { throw "Profiling failed: $name" }
}
$licenses=Join-Path $output 'licenses'; New-Item -ItemType Directory -Force $licenses | Out-Null
Copy-Item (Join-Path $moco '.native-kernel/lkl-source/lib/fonts/font_8x8.c') (Join-Path $licenses 'Linux-font_8x8.c') -Force
Copy-Item (Join-Path $moco 'COPYING') (Join-Path $licenses 'Linux-font-GPL-2.0') -Force
$lock=Get-Content (Join-Path $programs 'graphics-sources.lock.json') -Raw | ConvertFrom-Json
foreach($source in $lock) {
 $dir=Join-Path $moco ('.native-kernel/graphics-sources/'+$source.name)
 foreach($name in @('COPYING','LICENSE','COPYING.MIT','COPYING.LIB')) {
  if(Test-Path (Join-Path $dir $name)) { Copy-Item (Join-Path $dir $name) (Join-Path $licenses ($source.name+'-'+$name)) -Force }
 }
}
$drm=Join-Path $moco '.native-kernel/graphics-sources/libdrm-2.4.114'
$notices=[Collections.Generic.List[string]]::new()
Get-ChildItem $drm -Recurse -File -Include *.c,*.h | ForEach-Object {
 $text=[IO.File]::ReadAllText($_.FullName)
 foreach($comment in [regex]::Matches($text,'(?s)/\*.*?\*/')) {
  if($comment.Value -match '(?i)copyright|permission is hereby|redistribut|SPDX-License') { $notices.Add($_.FullName.Substring($drm.Length+1)+"`n"+$comment.Value+"`n") }
 }
}
[IO.File]::WriteAllText((Join-Path $licenses 'libdrm-2.4.114-COPYRIGHT-NOTICES'),($notices -join "`n"))
Copy-Item (Join-Path $programs 'graphics-sources.lock.json') (Join-Path $output 'sources.lock.json') -Force
$manifest=@(Get-ChildItem $output -File | Where-Object Name -ne 'build.json' | ForEach-Object {
 [pscustomobject]@{Name=$_.Name;Bytes=$_.Length;Sha256=(Get-FileHash $_.FullName -Algorithm SHA256).Hash}
})
[pscustomobject]@{Renderer='libweston-10.0.1/UWP-D3D11-Direct2D';FallbackRenderer='Pixman-0.42.2';GpuSceneVersion=1;Target='x86_64-linux-musl';Files=$manifest} | ConvertTo-Json -Depth 4 | Set-Content (Join-Path $output 'build.json')
Write-Output "Graphics bundle: $output"
