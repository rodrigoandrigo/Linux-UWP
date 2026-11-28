param(
    [Parameter(Mandatory=$true)][string[]]$Command,
    [string]$ImagePath,
    [switch]$NoBuild
)
$ErrorActionPreference = 'Stop'
$project = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$moco = [IO.Path]::GetFullPath((Join-Path $project '..\..\MoCoLinux'))
$package = Get-AppxPackage -Name 'cf54bea0-99ed-4294-8b71-0439d05fb5df'
if ($package -and (Get-Process Linux-Xbox -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq (Join-Path $package.InstallLocation 'Linux-Xbox.exe') })) { throw 'Exit Linux and close Linux-Xbox before opening its image in the scripted host.' }
if (-not $ImagePath) {
    if (-not $package) { throw 'Specify ImagePath or register Linux-Xbox.' }
    $ImagePath = Join-Path $env:LOCALAPPDATA "Packages\$($package.PackageFamilyName)\LocalState\linux-home.img"
}
$ImagePath = (Resolve-Path -LiteralPath $ImagePath).Path
$probe = Join-Path $moco '.native-kernel\host\kernel_boot_probe.exe'
if (-not $NoBuild -or -not (Test-Path -LiteralPath $probe)) {
    & (Join-Path $moco 'src\colinux\os\uwp\kernel\build-host.cmd') | Out-Host
    if ($LASTEXITCODE -ne 0) { throw 'Scripted Linux host build failed.' }
}
$inputFile = [IO.Path]::GetTempFileName()
try {
    [IO.File]::WriteAllText($inputFile, (($Command -join "`n") + "`n"), [Text.UTF8Encoding]::new($false))
    & $probe script $ImagePath $inputFile
    if ($LASTEXITCODE -ne 0) { throw "Linux script failed (exit $LASTEXITCODE)." }
} finally { Remove-Item -LiteralPath $inputFile -Force -ErrorAction SilentlyContinue }
