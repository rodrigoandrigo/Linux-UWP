$ErrorActionPreference = 'Stop'
$moco = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..\MoCoLinux'))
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
# M1 owns joinable thread stacks until pthread_join. Reject detach explicitly:
# unmapping a live guest stack cannot precede Windows exception dispatch.
$createPath=Join-Path $source 'src\thread\pthread_create.c'
$original=[IO.File]::ReadAllText($createPath)
$anchor='if (attrp && !c11) attr = *attrp;'
if (!$original.Contains('MOCO_M1_JOINABLE')) {
    if (!$original.Contains($anchor)) { throw 'Unexpected musl pthread_create layout.' }
    [IO.File]::WriteAllText($createPath,$original.Replace($anchor,$anchor+"`n`t/* MOCO_M1_JOINABLE: live-stack auto-unmap is not supported. */`n`tif (attr._a_detach) return ENOTSUP;"),[Text.UTF8Encoding]::new($false))
}
$detachPath=Join-Path $source 'src\thread\pthread_detach.c'
$original=[IO.File]::ReadAllText($detachPath)
if (!$original.Contains('MOCO_M1_JOINABLE')) {
    $start=$original.IndexOf('static int __pthread_detach(')
    $end=$original.IndexOf('weak_alias(__pthread_detach,')
    if ($start -lt 0 -or $end -le $start) { throw 'Unexpected musl pthread_detach layout.' }
    $text=$original.Substring(0,$start)+"/* MOCO_M1_JOINABLE: preserve join ownership of the stack. */`nstatic int __pthread_detach(pthread_t t) { (void)t; return ENOTSUP; }`n`n"+$original.Substring($end)
    [IO.File]::WriteAllText($detachPath,$text,[Text.UTF8Encoding]::new($false))
}
# Change explicit source instructions, never scan an executable for syscall bytes.
$header = Join-Path $source 'arch\x86_64\syscall_arch.h'
$original = [IO.File]::ReadAllText($header)
$text = $original.Replace('"syscall"','"call moco_libc_syscall_gate"')
if ([regex]::Matches($text,'call moco_libc_syscall_gate').Count -ne 7) { throw 'Unexpected x86-64 musl syscall helper layout.' }
if ($text -ne $original) { [IO.File]::WriteAllText($header,$text,[Text.UTF8Encoding]::new($false)) }
foreach ($directory in @('src\thread\x86_64','src\signal\x86_64','src\process\x86_64')) {
    Get-ChildItem -LiteralPath (Join-Path $source $directory) -Filter '*.s' -ErrorAction SilentlyContinue | ForEach-Object {
        $original = [IO.File]::ReadAllText($_.FullName)
        if ($_.Name -eq 'clone.s') {
            # clone changes RSP in the child: a call/ret syscall gate would
            # consume the child's start argument as a return address.
            $text = $original
            if (!$text.Contains('moco_clone_site:')) {
                $script:cloneSiteIndex = 0
                $text = [regex]::Replace($original,'(?m)^\s*(?:syscall|call moco_libc_syscall_gate)\s*$',{
                    $label = if ($script:cloneSiteIndex++ -eq 0) { 'moco_clone_site' } else { 'moco_clone_exit_site' }
                    ".global $label`n${label}:`n`tsyscall`n"
                })
                if ($script:cloneSiteIndex -ne 2) { throw 'Unexpected musl clone assembly layout.' }
            }
        } else {
            $text = [regex]::Replace($original,'(?m)^(\s*)syscall\b','$1call moco_libc_syscall_gate')
        }
        if ($text -ne $original) { [IO.File]::WriteAllText($_.FullName,$text,[Text.UTF8Encoding]::new($false)) }
    }
}
& C:/msys64/ucrt64/bin/python.exe -X utf8 (Join-Path $moco 'src/colinux/os/uwp/user/programs/prepare_musl_fork.py') $source
if($LASTEXITCODE){throw 'Musl fork helper preparation failed'}
# M30 keeps musl's netlink cookie ABI while collecting joinable helpers.
Copy-Item (Join-Path $moco 'src/colinux/os/uwp/user/programs/moco_mq_notify.c') (Join-Path $source 'src/mq/mq_notify.c') -Force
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
