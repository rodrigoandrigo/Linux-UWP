#requires -Version 7.0
param()
$ErrorActionPreference='Stop'
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'));$kernel=[IO.Path]::GetFullPath((Join-Path $project '../MoCoLinux/src/colinux/os/uwp/kernel'));$build=[IO.Path]::GetFullPath((Join-Path $project '../MoCoLinux/.native-kernel/build-lkl-native'))
$config=Get-Content "$build/.config" -Raw
$required=@('64BIT','BLOCK','MINIX_FS','FAT_FS','MSDOS_FS','VFAT_FS','FAT_DEFAULT_UTF8','NTFS3_FS','NTFS3_LZX_XPRESS','NLS','NLS_CODEPAGE_437','NLS_ISO8859_1','NLS_UTF8')
foreach($feature in $required){if($config -notmatch "(?m)^CONFIG_$feature=y$"){throw "Missing built-in kernel feature: $feature"}}
$output=Join-Path $project 'Assets/LinuxKernel';New-Item -ItemType Directory -Force $output|Out-Null
Copy-Item "$build/.config" "$output/config" -Force;Copy-Item "$kernel/source.lock.json" "$output/source.lock.json" -Force
Copy-Item (Join-Path $project '../MoCoLinux/COPYING') "$output/COPYING" -Force
[pscustomobject]@{Schema='moco-kernel-features-v1';Milestone='M14';RequiredBuiltins=$required;KernelObjectSha256=(Get-FileHash "$build/lkl-msvc.obj").Hash;ConfigSha256=(Get-FileHash "$output/config").Hash;SourceLockSha256=(Get-FileHash "$output/source.lock.json").Hash;Storage='existing bounded BlockImage transport, home plus data image';ExternalKernelModules=0;FormattersBundled=$false}|ConvertTo-Json -Depth 5|Set-Content "$output/features.json"
Write-Output 'PASS: built-in FAT/VFAT/NTFS3 configuration and kernel object provenance captured.'
