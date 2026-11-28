param(
    [string]$MsysRoot = 'C:\msys64',
    [ValidateRange(1, 64)][int]$Jobs = 8
)
$ErrorActionPreference = 'Stop'
$taskRoot = [System.IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..\..\..\..'))
$cache = Join-Path $taskRoot '.native-kernel'
$source = Join-Path $cache 'lkl-source'
$archive = Join-Path $cache 'linux-lkl.tar.gz'
$pin = Get-Content (Join-Path $PSScriptRoot 'source.lock.json') -Raw | ConvertFrom-Json
$python = Join-Path $MsysRoot 'ucrt64\bin\python.exe'
$bash = Join-Path $MsysRoot 'usr\bin\bash.exe'
if (-not (Test-Path -LiteralPath $python) -or -not (Test-Path -LiteralPath $bash)) {
    throw 'MSYS2 with native UCRT Python and MSYS GCC/make/flex/bison/bc is required.'
}
New-Item -ItemType Directory -Force -Path $cache, $source | Out-Null
if (-not (Test-Path -LiteralPath $archive)) {
    & curl.exe -L --fail --connect-timeout 15 --max-time 300 "https://codeload.github.com/lkl/linux/tar.gz/$($pin.revision)" -o $archive
    if ($LASTEXITCODE -ne 0) { throw 'Pinned LKL source download failed.' }
}
if ((Get-FileHash -LiteralPath $archive -Algorithm SHA256).Hash.ToLowerInvariant() -ne $pin.archive_sha256) {
    throw 'LKL source archive SHA256 mismatch.'
}
$marker = Join-Path $source '.lkl-source-revision'
if (-not (Test-Path -LiteralPath $marker)) {
    & fsutil.exe file setCaseSensitiveInfo $source enable
    if ($LASTEXITCODE -ne 0) { throw 'The Linux source directory needs case-sensitive file names.' }
    & $python (Join-Path $PSScriptRoot 'extract_lkl.py') $archive $source
    if ($LASTEXITCODE -ne 0) { throw 'LKL build source extraction failed.' }
} elseif ((Get-Content -LiteralPath $marker -Raw).Trim() -ne $pin.revision) {
    throw 'Existing LKL source revision differs from source.lock.json.'
}
if (-not (Test-Path -LiteralPath (Join-Path $source 'drivers\net\loopback.c'))) {
    # Upgrade older cached subsets without overwriting existing native patches.
    & $python (Join-Path $PSScriptRoot 'extract_lkl.py') $archive $source --missing-only
    if ($LASTEXITCODE -ne 0) { throw 'LKL network source subset upgrade failed.' }
}
& $python (Join-Path $PSScriptRoot 'apply_native_patches.py') $source
if ($LASTEXITCODE -ne 0) { throw 'Native kernel patch application failed.' }
& $python (Join-Path $PSScriptRoot 'generate_abi.py') $source (Join-Path $cache 'generated\lkl_host_ops.h')
if ($LASTEXITCODE -ne 0) { throw 'LKL LP64 host ABI generation failed.' }
$env:MOCO_LKL_ROOT = $taskRoot
$env:MOCO_LKL_JOBS = "$Jobs"
& $bash (Join-Path $PSScriptRoot 'build_kernel.sh')
if ($LASTEXITCODE -ne 0) { throw 'LKL native kernel build failed.' }
& "$MsysRoot\ucrt64\bin\python.exe" (Join-Path $PSScriptRoot 'normalize_coff.py') (Join-Path $cache 'build-lkl-native\lkl-prefixed.obj') (Join-Path $cache 'build-lkl-native\lkl-msvc.obj')
if ($LASTEXITCODE -ne 0) { throw 'LKL COFF normalization failed.' }
