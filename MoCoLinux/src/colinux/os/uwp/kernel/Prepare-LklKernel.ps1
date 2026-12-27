param(
    [string]$MsysRoot = 'C:\msys64',
    [ValidateRange(1, 64)][int]$Jobs = 8,
    [switch]$UseGit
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
$marker = Join-Path $source '.lkl-source-revision'
if ($UseGit) {
    if (-not (Test-Path -LiteralPath (Join-Path $source '.git'))) {
        if (@(Get-ChildItem -LiteralPath $source -Force).Count) { throw 'Git preparation requires an empty source directory or an existing Git checkout.' }
        & fsutil.exe file setCaseSensitiveInfo $source enable
        if ($LASTEXITCODE -ne 0) { throw 'The Linux source directory needs case-sensitive file names.' }
        & git init --quiet $source
        if ($LASTEXITCODE -ne 0) { throw 'LKL source repository initialization failed.' }
        & git -C $source config core.ignorecase false
        if ($LASTEXITCODE -ne 0) { throw 'LKL case-sensitive checkout configuration failed.' }
    }
    # Linux tracks names such as aux.h; use this case-sensitive cache only.
    & git -C $source config core.protectNTFS false
    if ($LASTEXITCODE -ne 0) { throw 'LKL Linux filename configuration failed.' }
    & git -C $source config core.longpaths true
    if ($LASTEXITCODE -ne 0) { throw 'LKL long path configuration failed.' }
    & git -C $source config core.autocrlf false
    if ($LASTEXITCODE -ne 0) { throw 'LKL LF line-ending configuration failed.' }
    if (-not (Test-Path -LiteralPath $marker)) {
        & git -C $source -c http.lowSpeedLimit=1024 -c http.lowSpeedTime=60 fetch --depth=1 --filter=blob:none $pin.repository $pin.revision
        if ($LASTEXITCODE -ne 0) { throw 'Pinned LKL Git fetch failed.' }
    }
    $patterns = & $python (Join-Path $PSScriptRoot 'extract_lkl.py') --sparse-patterns
    if ($LASTEXITCODE -ne 0) { throw 'LKL sparse source selection failed.' }
    $patterns | & git -C $source sparse-checkout set --no-cone --stdin
    if ($LASTEXITCODE -ne 0) { throw 'LKL sparse checkout configuration failed.' }
    if (-not (Test-Path -LiteralPath $marker)) {
        & git -C $source -c http.lowSpeedLimit=1024 -c http.lowSpeedTime=60 checkout --detach $pin.revision
        if ($LASTEXITCODE -ne 0) { throw 'Pinned LKL source checkout failed.' }
        $pin.revision | Set-Content -LiteralPath $marker -Encoding ascii
    }
    $revision = & git -C $source rev-parse HEAD
    if ($LASTEXITCODE -ne 0 -or $revision -ne $pin.revision -or (Get-Content -LiteralPath $marker -Raw).Trim() -ne $pin.revision) {
        throw 'Existing LKL source revision differs from source.lock.json.'
    }
} else {
    $requiredDrivers = @('drivers\net\loopback.c', 'drivers\net\net_failover.c',
        'drivers\input\serio\serio.c', 'drivers\hid\hid-generic.c', 'drivers\hwmon\hwmon.c',
        'arch\x86\include\uapi\asm\unistd.h', 'arch\x86\tools\relocs.c',
        'fs\signalfd.c', 'fs\notify\inotify\inotify_user.c',
        'fs\fat\inode.c', 'fs\ntfs3\super.c', 'fs\nls\nls_utf8.c', 'fs\fuse\dev.c')
    if ((Test-Path -LiteralPath $marker) -and (Get-Content -LiteralPath $marker -Raw).Trim() -ne $pin.revision) {throw 'Existing LKL source revision differs from source.lock.json.'}
    $needArchive=!(Test-Path -LiteralPath $marker) -or @($requiredDrivers | Where-Object {!(Test-Path -LiteralPath (Join-Path $source $_))}).Count -gt 0
    if ($needArchive -and -not (Test-Path -LiteralPath $archive)) {
        $download = "$archive.download"
        try {
            & curl.exe -L --fail --retry 2 --retry-delay 10 --retry-max-time 90 --connect-timeout 15 --max-time 300 "https://codeload.github.com/lkl/linux/tar.gz/$($pin.revision)" -o $download
            if ($LASTEXITCODE -ne 0) { throw 'Pinned LKL source download failed; no archive was cached. Retry Prepare-LklKernel.ps1 when the server is available.' }
            if ((Get-FileHash -LiteralPath $download -Algorithm SHA256).Hash.ToLowerInvariant() -ne $pin.archive_sha256) {
                throw 'LKL source archive SHA256 mismatch.'
            }
            Move-Item -LiteralPath $download -Destination $archive
        } finally {
            Remove-Item -LiteralPath $download -Force -ErrorAction SilentlyContinue
        }
    }
    if ($needArchive -and (Get-FileHash -LiteralPath $archive -Algorithm SHA256).Hash.ToLowerInvariant() -ne $pin.archive_sha256) {
        throw 'LKL source archive SHA256 mismatch.'
    }
    if (-not (Test-Path -LiteralPath $marker)) {
        & fsutil.exe file setCaseSensitiveInfo $source enable
        if ($LASTEXITCODE -ne 0) { throw 'The Linux source directory needs case-sensitive file names.' }
        & $python (Join-Path $PSScriptRoot 'extract_lkl.py') $archive $source
        if ($LASTEXITCODE -ne 0) { throw 'LKL build source extraction failed.' }
    } elseif ((Get-Content -LiteralPath $marker -Raw).Trim() -ne $pin.revision) {
        throw 'Existing LKL source revision differs from source.lock.json.'
    }
    $missingDrivers = @($requiredDrivers | Where-Object { -not (Test-Path -LiteralPath (Join-Path $source $_)) })
    if ($missingDrivers.Count) {
        # Upgrade older cached subsets without overwriting existing native patches.
        & $python (Join-Path $PSScriptRoot 'extract_lkl.py') $archive $source --missing-only
        if ($LASTEXITCODE -ne 0) { throw 'LKL driver source subset upgrade failed.' }
    }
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
