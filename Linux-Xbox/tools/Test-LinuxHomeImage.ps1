param([Parameter(Mandatory)][string]$ImagePath, [string]$MsysRoot = 'C:\msys64')
$ErrorActionPreference = 'Stop'
$ImagePath = (Resolve-Path -LiteralPath $ImagePath).Path
$temporary = [IO.Path]::GetTempFileName()
$previous = $env:MOCO_HOME_CHECK
try {
    Copy-Item -LiteralPath $ImagePath -Destination $temporary
    $before = (Get-FileHash -LiteralPath $temporary -Algorithm SHA256).Hash
    $env:MOCO_HOME_CHECK = $temporary
    # MSYS fsck.minix needs writable mode even for a clean v3 superblock.
    # Run only on a disposable copy; reject any repair by comparing its hash.
    $output = & (Join-Path $MsysRoot 'usr\bin\bash.exe') -lc 'fsck.minix -a -f -v "$(cygpath -u "$MOCO_HOME_CHECK")"' 2>&1
    $status = $LASTEXITCODE
    $output | Write-Output
    $after = (Get-FileHash -LiteralPath $temporary -Algorithm SHA256).Hash
    if ($status -ne 0 -or $before -ne $after) { throw 'Linux home consistency check failed or required repair.' }
    $evidence = Join-Path $PSScriptRoot '..\validation\linux-home-fsck.log'
    $output | Set-Content -LiteralPath $evidence
    'fsck exit=0; disposable copy SHA256 unchanged=True' | Add-Content -LiteralPath $evidence
    Write-Output 'PASS: Linux filesystem consistency, no repair and unchanged image bytes.'
} finally {
    $env:MOCO_HOME_CHECK = $previous
    Remove-Item -LiteralPath $temporary -Force -ErrorAction SilentlyContinue
}
