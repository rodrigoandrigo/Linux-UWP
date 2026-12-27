param()
$ErrorActionPreference='Stop'
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$moco=[IO.Path]::GetFullPath((Join-Path $project '../MoCoLinux'))
$programs=Join-Path $moco 'src/colinux/os/uwp/user/programs'
$env:MOCO_GRAPHICS_PREFIX=Join-Path $moco '.native-kernel/graphics-prefix'
$env:PATH='C:/msys64/ucrt64/bin;C:/msys64/usr/bin;'+$env:PATH
& C:/msys64/ucrt64/bin/python.exe -X utf8 "$programs/build_foot.py" $moco
if($LASTEXITCODE){throw 'Foot build failed'}
$output=Join-Path $project 'Assets/LinuxFoot'
foreach($name in @('foot','libfcft.so.4','libfontconfig.so.1','libfreetype.so.6','libexpat.so.1','libwayland-cursor.so.0')){
 & "$programs/New-ExecProfile.ps1" -ElfPath "$output/$name"|Out-Host
 if($LASTEXITCODE){throw "Foot profile failed: $name"}
}
$files=@(Get-ChildItem $output -File -Recurse|Where-Object Name -ne 'build.json'|ForEach-Object{[pscustomobject]@{Name=[IO.Path]::GetRelativePath($output,$_.FullName).Replace('\','/');Sha256=(Get-FileHash $_.FullName).Hash;Bytes=$_.Length}})
[pscustomobject]@{Milestone='M24';Upstream='Foot 1.13.1';Target='x86_64-linux-musl';Renderer='Pixman SHM through existing Weston';RenderWorkers=0;Files=$files}|ConvertTo-Json -Depth 5|Set-Content "$output/build.json"
