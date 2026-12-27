$ErrorActionPreference = 'Stop'
$moco = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..\MoCoLinux'))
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
# BusyBox spawn explicitly permits fork-equivalent vfork implementations.
# Use the executor's existing isolated fork; do not pretend SYS_vfork exists.
$spawn=Join-Path $source 'libbb/vfork_daemon_rexec.c';$spawnText=[IO.File]::ReadAllText($spawn)
if(!$spawnText.Contains('MOCO_M25_FORK_SPAWN')){
 if(([regex]::Matches($spawnText,'pid = vfork\(\);')).Count -ne 1){throw 'Pinned BusyBox spawn differs'}
 $spawnText=$spawnText.Replace('pid = vfork();','pid = fork(); /* MOCO_M25_FORK_SPAWN */');[IO.File]::WriteAllText($spawn,$spawnText)
}
$tar=Join-Path $source 'archival/tar.c';$tarText=[IO.File]::ReadAllText($tar)
if(!$tarText.Contains('MOCO_M25_TAR_FORK')){
 if(([regex]::Matches($tarText,'if \(xvfork\(\) == 0\)')).Count -ne 1){throw 'Pinned BusyBox tar spawn differs'}
 $tarText=$tarText.Replace('if (xvfork() == 0)','if (xfork() == 0) /* MOCO_M25_TAR_FORK */');[IO.File]::WriteAllText($tar,$tarText)
}
& C:\msys64\usr\bin\bash.exe (Join-Path $moco 'src\colinux\os\uwp\user\programs\build_busybox.sh')
if ($LASTEXITCODE -ne 0) { throw 'Static BusyBox build failed.' }
$output = Join-Path $PSScriptRoot '..\x64\UserPrograms\busybox'
New-Item -ItemType Directory -Force $output | Out-Null
$elf = Join-Path $output 'busybox.elf'
Copy-Item -LiteralPath (Join-Path $source 'busybox_unstripped') -Destination $elf
& (Join-Path $moco 'src\colinux\os\uwp\user\programs\New-ExecProfile.ps1') -ElfPath $elf | Out-Host
$tables=Get-Content (Join-Path $source 'include/applet_tables.h') -Raw
$names=@([regex]::Matches($tables,'(?m)^"([^"\\]+)" "\\0"')|ForEach-Object{$_.Groups[1].Value})
if(!$names.Count){throw 'BusyBox applet table is empty'}
$header="#pragma once`nnamespace moco { namespace uwp { namespace kernel { namespace busyboxfixtures {`nstatic const char* const Applets[]={"+(($names|ForEach-Object{'"'+$_+'"'}) -join ',')+"};`n} } } }`n"
[IO.File]::WriteAllText((Join-Path $moco 'src/colinux/os/uwp/user/programs/busybox_applets.h'),$header)
$names|ConvertTo-Json|Set-Content (Join-Path $output 'busybox.applets.json')
Copy-Item -LiteralPath (Join-Path $source 'LICENSE') -Destination (Join-Path $output 'BUSYBOX-LICENSE')
Copy-Item -LiteralPath (Join-Path $cache 'musl-native\COPYRIGHT') -Destination (Join-Path $output 'MUSL-COPYRIGHT')
$artifact = [pscustomobject]@{ Name='busybox'; Version='1.37.0'; Milestone='M26';AppletCount=$names.Count;ConfigurationSha256=(Get-FileHash (Join-Path $source '.config')).Hash;InputConfigurationSha256=(Get-FileHash (Join-Path $moco 'src/colinux/os/uwp/user/programs/busybox_m26.config')).Hash;SpawnBackend='existing isolated fork';SourceDateEpoch=1731456000;ElfPath=[IO.Path]::GetFullPath($elf); ProfilePath=[IO.Path]::GetFullPath($elf+'.moco'); ArchiveSha256=$hash;
    ElfSha256=(Get-FileHash -LiteralPath $elf -Algorithm SHA256).Hash }
Copy-Item -LiteralPath (Join-Path $source '.config') -Destination (Join-Path $output 'busybox.config')
$artifact | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $output 'build.json')
$assets = Join-Path $PSScriptRoot '..\Assets\LinuxUserspace'
New-Item -ItemType Directory -Force $assets | Out-Null
foreach ($file in @('busybox.elf','busybox.elf.moco','BUSYBOX-LICENSE','MUSL-COPYRIGHT','busybox.config','busybox.applets.json')) {
    Copy-Item -LiteralPath (Join-Path $output $file) -Destination (Join-Path $assets $file)
}
$artifact | Select-Object Name,Version,Milestone,AppletCount,ConfigurationSha256,InputConfigurationSha256,SpawnBackend,SourceDateEpoch,ArchiveSha256,ElfSha256 | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $assets 'build.json')
$artifact
