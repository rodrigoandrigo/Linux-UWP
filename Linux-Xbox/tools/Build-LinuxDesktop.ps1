#requires -Version 7.0
param([switch]$NoBuildDependencies)
$ErrorActionPreference='Stop'
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
if(!(Test-Path (Join-Path $project 'Assets/LinuxUserspace/busybox.elf.moco'))) {
 & (Join-Path $PSScriptRoot 'Build-LinuxBusyBox.ps1') | Out-Host
}
& (Join-Path $PSScriptRoot 'Build-LinuxCompositor.ps1') -NoBuildDependencies:$NoBuildDependencies | Out-Host
Write-Output 'Desktop runtime: supervisor, sessiond, Files, Editor, Terminal and BusyBox.'
