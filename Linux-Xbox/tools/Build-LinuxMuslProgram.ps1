param([switch]$NoBuildLibc,[switch]$M7,[string]$MainSource,[string]$OutputDirectory)
$ErrorActionPreference='Stop'
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$moco=[IO.Path]::GetFullPath((Join-Path $project '..\MoCoLinux'))
if(!$NoBuildLibc) { & (Join-Path $PSScriptRoot 'Build-LinuxMuslShared.ps1') | Out-Host }
$prefix=Join-Path $moco '.native-kernel\musl-shared'
$headers=Join-Path $moco '.native-kernel\musl-native\include'
$programs=Join-Path $moco 'src\colinux\os\uwp\user\programs'
$output=Join-Path $project 'x64\UserPrograms\musl-loader'
if($M7) { $output=Join-Path $project 'x64\UserPrograms\m7-dynamic' }
if($OutputDirectory){$output=[IO.Path]::GetFullPath($OutputDirectory)}
New-Item -ItemType Directory -Force $output | Out-Null
$compiler='C:\Program Files\LLVM\bin\clang.exe'
$common=@('--target=x86_64-linux-gnu','-nostdlib','-fuse-ld=lld','-O2','-fPIC','-mno-red-zone','-fstack-protector-strong','-isystem',$headers,'-Wall','-Wextra','-Werror','-Wl,--hash-style=both','-Wl,-z,max-page-size=4096','-Wl,-z,now','-Wl,--build-id=none')
if($M7) { $common+='-DM7_PROBE' }
$source=Join-Path $programs 'musl_loader_test.c'
$needed=Join-Path $output 'libneeded.so'; $plugin=Join-Path $output 'liblate.so'; $broken=Join-Path $output 'libbroken.so'; $elf=Join-Path $output 'program.elf'
foreach($target in @(@{Path=$needed;Define='NEEDED';Soname='libneeded.so'},@{Path=$plugin;Define='PLUGIN';Soname='liblate.so'},@{Path=$broken;Define='BROKEN';Soname='libbroken.so'})) {
 [string[]]$extra=@(); if($target.Define -eq 'PLUGIN') { $extra=@((Join-Path $programs 'musl_plugin_gate.S')) }
 & $compiler @common -shared ('-D'+$target.Define) $source @extra ('-L'+(Join-Path $prefix 'lib')) -lc ('-Wl,-soname,'+$target.Soname) -o $target.Path
 if($LASTEXITCODE) { throw "DSO build failed: $($target.Soname)" }
 & (Join-Path $programs 'New-ExecProfile.ps1') -ElfPath $target.Path | Out-Host
}
if($MainSource){$source=[IO.Path]::GetFullPath($MainSource)}
& $compiler @common -pie (Join-Path $prefix 'lib\Scrt1.o') (Join-Path $prefix 'lib\crti.o') $source $needed ('-L'+(Join-Path $prefix 'lib')) -lc (Join-Path $prefix 'lib\crtn.o') '-Wl,--export-dynamic' '-Wl,--dynamic-linker=/lib/ld-musl-x86_64.so.1' '-Wl,-rpath,$ORIGIN' -o $elf
if($LASTEXITCODE) { throw 'Musl PIE build failed' }
& (Join-Path $programs 'New-ExecProfile.ps1') -ElfPath $elf | Out-Host
[pscustomobject]@{ElfPath=$elf; Needed=$needed; Plugin=$plugin; Broken=$broken; Interpreter=(Join-Path $prefix 'lib\libc.so'); Root=$output}
