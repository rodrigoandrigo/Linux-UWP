param([switch]$NoBuildMusl)
$ErrorActionPreference='Stop'
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$moco=[IO.Path]::GetFullPath((Join-Path $project '..\MoCoLinux'))
$programs=Join-Path $moco 'src\colinux\os\uwp\user\programs'
$cache=Join-Path $moco '.native-kernel'
$sources=Join-Path $cache 'graphics-sources'; $build=Join-Path $cache 'build-graphics'; $prefix=Join-Path $cache 'graphics-prefix'
if(!$NoBuildMusl) { & (Join-Path $PSScriptRoot 'Build-LinuxMuslShared.ps1') | Out-Host }
New-Item -ItemType Directory -Force $sources,$build,$prefix,(Join-Path $prefix 'lib'),(Join-Path $prefix 'bin') | Out-Null
foreach($item in (Get-Content (Join-Path $programs 'graphics-sources.lock.json') -Raw | ConvertFrom-Json)) {
 $archive=Join-Path $sources ($item.Name+'.archive')
 if(!(Test-Path $archive)) { Invoke-WebRequest $item.Url -OutFile $archive }
 if((Get-FileHash $archive).Hash -ne $item.Sha256) { throw "Source checksum mismatch: $($item.Name)" }
 $dir=Join-Path $sources $item.Name
 if(!(Test-Path $dir)) { New-Item -ItemType Directory $dir | Out-Null; & tar.exe -xf $archive --strip-components=1 -C $dir; if($LASTEXITCODE) { throw 'Graphics extraction failed' } }
}
Copy-Item (Join-Path $cache 'musl-native\include') $prefix -Recurse -Force
foreach($name in @('libc.so','Scrt1.o','crti.o','crtn.o')) { Copy-Item (Join-Path $cache "musl-shared\lib\$name") (Join-Path $prefix 'lib') -Force }
Get-ChildItem (Join-Path $cache 'musl-native\lib') -Filter '*.a' | Where-Object Name -ne 'libc.a' | Copy-Item -Destination (Join-Path $prefix 'lib') -Force
$env:MOCO_GRAPHICS_PREFIX=$prefix
$env:MOCO_GRAPHICS_ROOT=$moco
$env:Path='C:\msys64\ucrt64\bin;C:\msys64\usr\bin;'+$env:Path
$python=(Get-Command python.exe).Source.Replace('\','/')
$cc=(Join-Path $programs 'graphics_cc.py').Replace('\','/')
$cross=Join-Path $build 'cross.ini'
@"
[binaries]
c = ['$python', '$cc']
ar = 'C:/Program Files/LLVM/bin/llvm-ar.exe'
strip = 'C:/Program Files/LLVM/bin/llvm-strip.exe'
pkg-config = 'C:/msys64/ucrt64/bin/pkgconf.exe'
[host_machine]
system = 'linux'
cpu_family = 'x86_64'
cpu = 'x86_64'
endian = 'little'
[properties]
needs_exe_wrapper = true
sys_root = '$(($prefix).Replace('\','/'))'
pkg_config_libdir = ['$(($prefix+'/lib/pkgconfig').Replace('\','/'))','$(($prefix+'/share/pkgconfig').Replace('\','/'))']
[built-in options]
c_args = ['-O2','-fPIC']
default_library = 'shared'
"@ | Set-Content $cross
$native=Join-Path $build 'native.ini'
@'
[binaries]
c = 'C:/msys64/ucrt64/bin/gcc.exe'
ar = 'C:/msys64/ucrt64/bin/ar.exe'
pkg-config = 'C:/msys64/ucrt64/bin/pkgconf.exe'
'@ | Set-Content $native
Add-Content $native ("[built-in options]`npkg_config_path = ['"+((Join-Path $build 'native/lib/pkgconfig').Replace('\','/'))+"']")
$meson='C:\msys64\ucrt64\bin\meson.exe'
function Meson-Library([string]$name,[string[]]$options) {
 $dir=Join-Path $build $name; $src=Join-Path $sources $name
 if(!(Test-Path (Join-Path $dir 'build.ninja'))) {
  & $meson setup $dir $src --prefix=/ --libdir=lib --cross-file=$cross --native-file=$native --wrap-mode=nodownload @options
  if($LASTEXITCODE) { throw "Meson setup failed: $name" }
 }
 & $meson compile -C $dir -j 8
 if($LASTEXITCODE) { throw "Compilation failed: $name" }
 & $meson install -C $dir --no-rebuild --destdir=$prefix
 if($LASTEXITCODE) { throw "Staging failed: $name" }
}
& C:\msys64\usr\bin\bash.exe (Join-Path $programs 'build_graphics_tools.sh')
if($LASTEXITCODE) { throw 'Graphics host tool/libffi preparation failed' }
& python (Join-Path $programs 'prepare_graphics.py') $moco
if($LASTEXITCODE) { throw 'Graphics source adapter preparation failed' }
Meson-Library 'wayland-1.22.0' @('-Dscanner=false','-Dtests=false','-Ddocumentation=false','-Ddtd_validation=false')
Meson-Library 'pixman-0.42.2' @('-Dtests=disabled','-Dgtk=disabled','-Dlibpng=disabled','-Dmmx=disabled','-Dsse2=enabled','-Dssse3=disabled')
Meson-Library 'libxkbcommon-1.5.0' @('-Denable-x11=false','-Denable-wayland=false','-Denable-docs=false','-Denable-tools=false','-Denable-xkbregistry=false','-Dxkb-config-root=/usr/share/X11/xkb','-Dx-locale-root=/usr/share/X11/locale')
Meson-Library 'libdrm-2.4.114' @('-Dauto_features=disabled','-Dtests=false')
Meson-Library 'wayland-protocols-1.31' @('-Dtests=false')
Meson-Library 'weston-10.0.1' @('-Dbackend-drm=false','-Dbackend-drm-screencast-vaapi=false','-Dbackend-headless=true','-Dbackend-default=headless','-Dbackend-rdp=false','-Dbackend-wayland=false','-Dbackend-x11=false','-Drenderer-gl=false','-Dxwayland=false','-Dsystemd=false','-Dlauncher-logind=false','-Dlauncher-libseat=false','-Dcolor-management-lcms=false','-Dcolor-management-colord=false','-Dshell-desktop=false','-Dshell-fullscreen=false','-Dshell-kiosk=false','-Dshell-ivi=false','-Dremoting=false','-Dpipewire=false','-Dimage-jpeg=false','-Dimage-webp=false','-Dtest-gl-renderer=false','-Dtest-junit-xml=false','-Dtools=[]','-Dsimple-clients=[]','-Ddemo-clients=false','-Ddoc=false')
Write-Output "Graphics dependency prefix: $prefix"
