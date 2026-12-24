param(
    [Parameter(Mandatory=$true)][string[]]$Source,
    [Parameter(Mandatory=$true)][ValidatePattern('^[A-Za-z0-9_-]{1,32}$')][string]$Name,
    [string]$OutputDirectory,
    [uint64]$ImageBase = 0x34000000,
    [string[]]$Define = @(),
    [string[]]$IncludeDirectory = @(),
    [switch]$Libc,
    [string]$LlvmBin = 'C:\Program Files\LLVM\bin'
)
$ErrorActionPreference = 'Stop'
if ($ImageBase -lt 65536 -or $ImageBase % 65536 -or $ImageBase -ge 0x800000000000) { throw 'ImageBase must be a valid aligned x86-64 user address.' }
$programs = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..\MoCoLinux\src\colinux\os\uwp\user\programs'))
if (-not $OutputDirectory) { $OutputDirectory = Join-Path $PSScriptRoot "..\x64\UserPrograms\$Name" }
$OutputDirectory = [IO.Path]::GetFullPath($OutputDirectory)
New-Item -ItemType Directory -Force $OutputDirectory | Out-Null
$elf = Join-Path $OutputDirectory "$Name.elf"
$arguments = @('--target=x86_64-linux-gnu','-nostdlib','-static','-fuse-ld=lld',
    ('-Wl,--image-base=0x{0:x}' -f $ImageBase),'-Wl,-z,max-page-size=4096','-Wl,--build-id=none',
    '-O2','-Wall','-Wextra','-Werror','-ffreestanding','-fno-builtin','-fno-stack-protector','-mno-red-zone')
foreach ($symbol in $Define) {
    if ($symbol -notmatch '^[A-Za-z_][A-Za-z0-9_]*(=[A-Za-z0-9_]+)?$') { throw 'Invalid preprocessor definition.' }
    $arguments += '-D' + $symbol
}
if ($Libc) {
    # Resolve from the known MoCoLinux source root rather than the app checkout.
    $libcRoot = Join-Path ([IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..\MoCoLinux'))) '.native-kernel\musl-native'
    if (-not (Test-Path -LiteralPath (Join-Path $libcRoot 'lib\libc.a'))) { throw 'Run Build-LinuxLibc.ps1 first.' }
    $arguments += @('-isystem',(Join-Path $libcRoot 'include'),'-fstack-protector-strong',
        (Join-Path $libcRoot 'lib\crt1.o'),(Join-Path $libcRoot 'lib\crti.o'),
        (Join-Path $programs 'musl_syscall_gate.S'))
} else { $arguments += Join-Path $programs 'terminal_entry.S' }
$resolvedSources = @($Source | ForEach-Object { (Resolve-Path -LiteralPath $_).Path })
foreach($directory in $IncludeDirectory) {$arguments += @('-isystem',(Resolve-Path -LiteralPath $directory).Path)}
$arguments += $resolvedSources
if ($Libc) { $arguments += @((Join-Path $libcRoot 'lib\libc.a'),(Join-Path $libcRoot 'lib\crtn.o')) }
$arguments += @('-o',$elf)
& (Join-Path $LlvmBin 'clang.exe') @arguments | Out-Host
if ($LASTEXITCODE -ne 0) { throw 'Native static Linux program compilation failed.' }
& (Join-Path $programs 'New-ExecProfile.ps1') -ElfPath $elf -LlvmBin $LlvmBin | Out-Host
$artifact = [pscustomobject]@{
    Name=$Name; ElfPath=$elf; ProfilePath=$elf+'.moco'; ImageBase=('0x{0:x}' -f $ImageBase)
    Sha256=(Get-FileHash -LiteralPath $elf -Algorithm SHA256).Hash; Source=$resolvedSources
}
if ($Libc) {
    Copy-Item -LiteralPath (Join-Path $libcRoot 'COPYRIGHT') -Destination (Join-Path $OutputDirectory 'MUSL-COPYRIGHT')
    $artifact | Add-Member -NotePropertyName Libc -NotePropertyValue (Get-Content -LiteralPath (Join-Path $libcRoot 'build.json') -Raw | ConvertFrom-Json)
}
$artifact | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath (Join-Path $OutputDirectory 'build.json')
$artifact
