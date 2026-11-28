param(
    [Parameter(Mandatory=$true)][string]$ElfPath,
    [Parameter(Mandatory=$true)][ValidatePattern('^[A-Za-z0-9_-]{1,32}$')][string]$Name,
    [string]$ProfilePath,
    [string]$ImagePath,
    [switch]$NoBuild
)
$ErrorActionPreference = 'Stop'
$project = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$moco = [IO.Path]::GetFullPath((Join-Path $project '..\..\MoCoLinux'))
$package = Get-AppxPackage -Name 'cf54bea0-99ed-4294-8b71-0439d05fb5df'
if ($package -and (Get-Process Linux-Xbox -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq (Join-Path $package.InstallLocation 'Linux-Xbox.exe') })) {
    throw 'Exit Linux and close Linux-Xbox before installing a program.'
}
if (-not $ImagePath) {
    if (-not $package) { throw 'Register Linux-Xbox or specify ImagePath.' }
    $ImagePath = Join-Path $env:LOCALAPPDATA "Packages\$($package.PackageFamilyName)\LocalState\linux-home.img"
}
$ImagePath = [IO.Path]::GetFullPath($ImagePath)
if (-not (Test-Path -LiteralPath $ImagePath)) {
    if (-not (Test-Path -LiteralPath (Split-Path $ImagePath))) { throw 'Image parent directory must already exist.' }
    Copy-Item -LiteralPath (Join-Path $project 'Assets\LinuxHomeSeed.img') -Destination $ImagePath
}
$ElfPath = (Resolve-Path -LiteralPath $ElfPath).Path
if (-not $ProfilePath) { $ProfilePath = $ElfPath + '.moco' }
$ProfilePath = (Resolve-Path -LiteralPath $ProfilePath).Path
$kernel = Join-Path $moco 'src\colinux\os\uwp\kernel'
$probe = Join-Path $moco '.native-kernel\host\kernel_boot_probe.exe'
if (-not $NoBuild -or -not (Test-Path -LiteralPath $probe)) {
    & (Join-Path $kernel 'build-host.cmd') | Out-Host
    if ($LASTEXITCODE -ne 0) { throw 'Native installer build failed.' }
}
$output = & $probe install $ImagePath $ElfPath $ProfilePath $Name
$status = $LASTEXITCODE
$output | Out-Host
if ($status -ne 0) { throw "Linux program installation failed (exit $status). Existing program names are preserved." }
$logDirectory = Split-Path $ElfPath
if ($ElfPath.StartsWith((Join-Path $project 'Assets\'),[StringComparison]::OrdinalIgnoreCase)) { $logDirectory = Join-Path $project 'validation' }
$output | Set-Content -LiteralPath (Join-Path $logDirectory 'install.log')
[pscustomobject]@{ Name=$Name; ImagePath=$ImagePath; LinuxPath="/home/apps/$Name/program"; ElfPath=$ElfPath }
