#requires -Version 7.0
param()
$ErrorActionPreference='Stop'
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$source=Join-Path $project '..\MoCoLinux\src\colinux\os\uwp\user\programs\m7_static_test.c'
$static=& "$PSScriptRoot/Build-LinuxProgram.ps1" -Source $source -Name m7-static -Libc
$dynamic=& "$PSScriptRoot/Build-LinuxMuslProgram.ps1" -NoBuildLibc -M7
$output=Join-Path $project 'Assets/LinuxM7'
New-Item -ItemType Directory -Force $output | Out-Null
foreach($path in @($static.ElfPath,$dynamic.ElfPath,$dynamic.Needed,$dynamic.Plugin,$dynamic.Broken)) {
 Copy-Item -LiteralPath $path,($path+'.moco') -Destination $output -Force
}
Copy-Item (Join-Path (Split-Path $static.ElfPath) 'MUSL-COPYRIGHT') $output -Force
Write-Output "M7 assets: $output"
