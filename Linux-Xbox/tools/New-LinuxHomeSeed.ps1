param([string]$MsysRoot = 'C:\msys64', [string]$OutputPath = (Join-Path $PSScriptRoot '..\Assets\LinuxHomeSeed.img'))
$ErrorActionPreference = 'Stop'
$OutputPath = [IO.Path]::GetFullPath($OutputPath)
function Test-Seed([string]$Path) {
    $stream = [IO.File]::OpenRead($Path)
    try {
        if ($stream.Length -ne 16MB) { throw 'Unexpected seed image size.' }
        $null = $stream.Seek(1048, [IO.SeekOrigin]::Begin)
        if ($stream.ReadByte() -ne 0x5a -or $stream.ReadByte() -ne 0x4d) { throw 'Not a Minix v3 filesystem seed.' }
    } finally { $stream.Dispose() }
}
if (Test-Path -LiteralPath $OutputPath) { Test-Seed $OutputPath; Write-Output "Using existing seed: $OutputPath"; return }
$bash = Join-Path $MsysRoot 'usr\bin\bash.exe'
if (-not (Test-Path -LiteralPath $bash)) { throw 'MSYS2 with util-linux mkfs.minix is required.' }
$temporary = $OutputPath + '.' + [Guid]::NewGuid().ToString('N') + '.tmp'
$stream = [IO.File]::Open($temporary, [IO.FileMode]::CreateNew, [IO.FileAccess]::ReadWrite, [IO.FileShare]::None)
try { $stream.SetLength(16MB) } finally { $stream.Dispose() }
$previous = $env:MOCO_HOME_SEED
try {
    $env:MOCO_HOME_SEED = $temporary
    & $bash -lc 'mkfs.minix -3 -i 1024 "$(cygpath -u "$MOCO_HOME_SEED")"'
    if ($LASTEXITCODE -ne 0) { throw 'mkfs.minix failed.' }
    Test-Seed $temporary
    [IO.File]::Move($temporary, $OutputPath)
    Write-Output "Created 16 MiB Linux home seed: $OutputPath"
} finally { $env:MOCO_HOME_SEED = $previous }

