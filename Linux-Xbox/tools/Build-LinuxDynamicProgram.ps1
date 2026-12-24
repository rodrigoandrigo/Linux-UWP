# Source-port eager linker ABI; no dependency on a host Linux installation.
param([string]$OutputDirectory)
$ErrorActionPreference='Stop'
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$programs=[IO.Path]::GetFullPath((Join-Path $project '..\MoCoLinux\src\colinux\os\uwp\user\programs'))
if(!$OutputDirectory) { $OutputDirectory=Join-Path $project 'x64\UserPrograms\dynamic' }
$OutputDirectory=[IO.Path]::GetFullPath($OutputDirectory)
New-Item -ItemType Directory -Force $OutputDirectory | Out-Null
$clang='C:\Program Files\LLVM\bin\clang.exe'
$common=@('--target=x86_64-linux-gnu','-nostdlib','-fuse-ld=lld','-O2','-fPIC','-mno-red-zone','-fno-stack-protector','-ffreestanding','-fno-builtin','-Wall','-Wextra','-Werror','-Wl,--hash-style=sysv','-Wl,-z,max-page-size=4096','-Wl,-z,now','-Wl,--build-id=none')
$source=Join-Path $programs 'dynamic_test.c'
$leaf=Join-Path $OutputDirectory 'libleaf.so'
$middle=Join-Path $OutputDirectory 'libmiddle.so'
$main=Join-Path $OutputDirectory 'dynamic.elf'
$fixed=Join-Path $OutputDirectory 'dynamic-fixed.elf'
& $clang @common -shared -DLEAF $source '-Wl,-soname,libleaf.so' '-Wl,-rpath,$ORIGIN' -o $leaf
if($LASTEXITCODE) { throw 'Leaf build failed' }
& $clang @common -shared -DMIDDLE $source (Join-Path $programs 'dynamic_module_gate.S') $leaf '-Wl,-soname,libmiddle.so' '-Wl,-rpath,$ORIGIN' -o $middle
if($LASTEXITCODE) { throw 'Middle build failed' }
& $clang @common -pie $source (Join-Path $programs 'dynamic_entry.S') $middle '-Wl,-rpath,$ORIGIN' '-Wl,--export-dynamic' '-Wl,--dynamic-linker=/lib/ld-moco-x86_64.so.1' '-Wl,--allow-shlib-undefined' -o $main
if($LASTEXITCODE) { throw 'PIE build failed' }
& $clang @common -no-pie $source (Join-Path $programs 'dynamic_entry.S') $middle '-Wl,-rpath,/home/apps/dynamic' '-Wl,--image-base=0x52000000' '-Wl,--export-dynamic' '-Wl,--dynamic-linker=/lib/ld-moco-x86_64.so.1' '-Wl,--allow-shlib-undefined' -o $fixed
if($LASTEXITCODE) { throw 'Dynamic ET_EXEC build failed' }
foreach($file in @($main,$fixed,$leaf,$middle)) { & (Join-Path $programs 'New-ExecProfile.ps1') -ElfPath $file | Out-Host }
[pscustomobject]@{ElfPath=$main; Fixed=$fixed; Leaf=$leaf; Middle=$middle; OutputDirectory=$OutputDirectory}

