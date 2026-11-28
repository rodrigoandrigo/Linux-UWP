$ErrorActionPreference = 'Stop'
$moco = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..\..\MoCoLinux'))
$cache = Join-Path $moco '.native-kernel'
$archive = Join-Path $cache 'musl-1.2.6.tar.gz'
$hash = 'D585FD3B613C66151FC3249E8ED44F77020CB5E6C1E635A616D3F9F82460512A'
if (-not (Test-Path -LiteralPath $archive)) {
    Invoke-WebRequest 'https://musl.libc.org/releases/musl-1.2.6.tar.gz' -OutFile $archive
}
if ((Get-FileHash -LiteralPath $archive -Algorithm SHA256).Hash -ne $hash) { throw 'musl archive SHA256 mismatch.' }
$source = Join-Path $cache 'musl-source'
if (-not (Test-Path -LiteralPath (Join-Path $source 'configure'))) {
    New-Item -ItemType Directory -Force $source | Out-Null
    & tar.exe -xf $archive --strip-components=1 -C $source
    if ($LASTEXITCODE -ne 0) { throw 'musl extraction failed.' }
}
if ((Get-Content -LiteralPath (Join-Path $source 'VERSION') -Raw).Trim() -ne '1.2.6') { throw 'Existing musl source version does not match the pinned archive.' }
# Change explicit source instructions, never scan an executable for syscall bytes.
$header = Join-Path $source 'arch\x86_64\syscall_arch.h'
$original = [IO.File]::ReadAllText($header)
$text = $original.Replace('"syscall"','"call moco_libc_syscall_gate"')
if ([regex]::Matches($text,'call moco_libc_syscall_gate').Count -ne 7) { throw 'Unexpected x86-64 musl syscall helper layout.' }
if ($text -ne $original) { [IO.File]::WriteAllText($header,$text,[Text.UTF8Encoding]::new($false)) }
foreach ($directory in @('src\thread\x86_64','src\signal\x86_64','src\process\x86_64')) {
    Get-ChildItem -LiteralPath (Join-Path $source $directory) -Filter '*.s' -ErrorAction SilentlyContinue | ForEach-Object {
        $original = [IO.File]::ReadAllText($_.FullName)
        $text = [regex]::Replace($original,'(?m)^(\s*)syscall\b','$1call moco_libc_syscall_gate')
        if ($text -ne $original) { [IO.File]::WriteAllText($_.FullName,$text,[Text.UTF8Encoding]::new($false)) }
    }
}
$env:MOCO_MUSL_ROOT = $moco
$script = Join-Path $moco 'src\colinux\os\uwp\user\programs\build_musl.sh'
& C:\msys64\usr\bin\bash.exe $script
if ($LASTEXITCODE -ne 0) { throw 'Static Linux musl build failed.' }
$prefix = Join-Path $cache 'musl-native'
Copy-Item -LiteralPath (Join-Path $source 'COPYRIGHT') -Destination (Join-Path $prefix 'COPYRIGHT')
[pscustomobject]@{ Version='1.2.6'; ArchiveUrl='https://musl.libc.org/releases/musl-1.2.6.tar.gz'; ArchiveSha256=$hash;
    SyscallBridge='moco_libc_syscall_gate'; RedZone=$false; Shared=$false;
    LibcSha256=(Get-FileHash -LiteralPath (Join-Path $prefix 'lib\libc.a') -Algorithm SHA256).Hash
} | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $prefix 'build.json')
Write-Output (Join-Path $cache 'musl-native')
