#requires -Version 7.0
param([switch]$NoBuildFixtures)
$ErrorActionPreference='Stop'
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$moco=[IO.Path]::GetFullPath((Join-Path $project '../MoCoLinux'))
if(!$NoBuildFixtures) {& "$PSScriptRoot/Build-M7Assets.ps1" | Out-Host}
$files=@(Get-ChildItem (Join-Path $project 'Assets/LinuxGraphics'),(Join-Path $project 'Assets/LinuxUserspace'),(Join-Path $project 'Assets/LinuxM7') -File)
$files+=Get-Item (Join-Path $moco '.native-kernel/musl-shared/lib/libc.so')
$count=0
foreach($file in $files) {
 $bytes=[IO.File]::ReadAllBytes($file.FullName)
 if($bytes.Length -lt 4 -or [BitConverter]::ToUInt32($bytes,0) -ne 0x464c457f) {continue}
 & (Join-Path $moco 'src/colinux/os/uwp/user/programs/New-ExecProfile.ps1') -ElfPath $file.FullName | Out-Host
 ++$count
}
# Keep the existing graphics manifest consistent with regenerated sidecars.
$graphics=Join-Path $project 'Assets/LinuxGraphics';$manifestPath=Join-Path $graphics 'build.json'
$manifest=Get-Content $manifestPath -Raw | ConvertFrom-Json
$manifest.Files=@(Get-ChildItem $graphics -File | Where-Object Name -ne 'build.json' | ForEach-Object {
 [pscustomobject]@{Name=$_.Name;Bytes=$_.Length;Sha256=(Get-FileHash $_.FullName -Algorithm SHA256).Hash}
})
$manifest | ConvertTo-Json -Depth 4 | Set-Content $manifestPath
Write-Output "M8: $count profiled ELF objects; graphics manifest refreshed."
