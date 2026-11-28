$ErrorActionPreference = 'Stop'
$moco = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..\..\MoCoLinux'))
$cache = Join-Path $moco '.native-kernel'
$archive = Join-Path $cache 'busybox-1.37.0.tar.bz2'
$hash = '3311DFF32E746499F4DF0D5DF04D7EB396382D7E108BB9250E7B519B837043A4'
if (-not (Test-Path -LiteralPath $archive)) { Invoke-WebRequest 'https://busybox.net/downloads/busybox-1.37.0.tar.bz2' -OutFile $archive }
if ((Get-FileHash -LiteralPath $archive -Algorithm SHA256).Hash -ne $hash) { throw 'BusyBox archive SHA256 mismatch.' }
$source = Join-Path $cache 'busybox-source'
if (-not (Test-Path -LiteralPath (Join-Path $source 'Makefile'))) {
    New-Item -ItemType Directory -Force $source | Out-Null
    & tar.exe -xf $archive --strip-components=1 -C $source
    if ($LASTEXITCODE -ne 0) { throw 'BusyBox extraction failed.' }
}
if (-not (Test-Path -LiteralPath (Join-Path $cache 'musl-native\lib\libc.a'))) { & (Join-Path $PSScriptRoot 'Build-LinuxLibc.ps1') | Out-Host }
$env:MOCO_BUSYBOX_ROOT = $moco
& C:\msys64\usr\bin\bash.exe (Join-Path $moco 'src\colinux\os\uwp\user\programs\build_busybox.sh')
if ($LASTEXITCODE -ne 0) { throw 'Static BusyBox build failed.' }
$output = Join-Path $PSScriptRoot '..\x64\UserPrograms\busybox'
New-Item -ItemType Directory -Force $output | Out-Null
$elf = Join-Path $output 'busybox.elf'
Copy-Item -LiteralPath (Join-Path $source 'busybox_unstripped') -Destination $elf
& (Join-Path $moco 'src\colinux\os\uwp\user\programs\New-ExecProfile.ps1') -ElfPath $elf | Out-Host
Copy-Item -LiteralPath (Join-Path $source 'LICENSE') -Destination (Join-Path $output 'BUSYBOX-LICENSE')
Copy-Item -LiteralPath (Join-Path $cache 'musl-native\COPYRIGHT') -Destination (Join-Path $output 'MUSL-COPYRIGHT')
$artifact = [pscustomobject]@{ Name='busybox'; Version='1.37.0'; ElfPath=[IO.Path]::GetFullPath($elf); ProfilePath=[IO.Path]::GetFullPath($elf+'.moco'); ArchiveSha256=$hash;
    ElfSha256=(Get-FileHash -LiteralPath $elf -Algorithm SHA256).Hash }
Copy-Item -LiteralPath (Join-Path $source '.config') -Destination (Join-Path $output 'busybox.config')
$artifact | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $output 'build.json')
$assets = Join-Path $PSScriptRoot '..\Assets\LinuxUserspace'
New-Item -ItemType Directory -Force $assets | Out-Null
foreach ($file in @('busybox.elf','busybox.elf.moco','BUSYBOX-LICENSE','MUSL-COPYRIGHT','busybox.config')) {
    Copy-Item -LiteralPath (Join-Path $output $file) -Destination (Join-Path $assets $file)
}
$artifact | Select-Object Name,Version,ArchiveSha256,ElfSha256 | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $assets 'build.json')
$artifact
