#requires -Version 7.0
param([switch]$NoBuild,[string]$ArchivePath,
 [ValidatePattern('^[a-z0-9_-]{1,48}$')][string]$DistributionId='alpine',
 [string]$DistributionVersion='3.25.1',[string]$ExpectedSha256,[string]$OutputDirectory,[string]$ArchiveUrl)
$ErrorActionPreference='Stop'
$p=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'));$m=[IO.Path]::GetFullPath("$p/../MoCoLinux");$out="$p/Assets/LinuxRootfs";$work="$p/validation/rootfs-build"
$custom=$DistributionId -ne 'alpine' -or $DistributionVersion -ne '3.25.1' -or $OutputDirectory
if($custom){
 if(!$ArchivePath -or !$ExpectedSha256 -or !$OutputDirectory){throw 'Custom rootfs requires ArchivePath, ExpectedSha256 and OutputDirectory'}
 $out=[IO.Path]::GetFullPath($OutputDirectory)
 if(Test-Path $out){throw 'Custom output directory must be new; existing seeds and disks are preserved'}
 $work="$p/validation/rootfs-custom-$([guid]::NewGuid().ToString('N'))"
}
New-Item -ItemType Directory -Force $out,$work|Out-Null
$url='https://dl-cdn.alpinelinux.org/alpine/v3.25/releases/x86_64/alpine-minirootfs-3.25.1-x86_64.tar.gz'
$sha='B1382140C8E6C1B83D2AA7A1E2F1EA96D049110E9E75F79EA64AF63EC0FA5A53'
if($custom){$sha=$ExpectedSha256;$url=$ArchiveUrl}
if(!$ArchivePath){$ArchivePath="$work/alpine-minirootfs-3.25.1-x86_64.tar.gz";if(!(Test-Path $ArchivePath)){Invoke-WebRequest $url -OutFile $ArchivePath}}
if((Get-FileHash $ArchivePath).Hash -ne $sha){throw 'Distribution archive SHA256 mismatch'}
if(!$NoBuild){& "$m/src/colinux/os/uwp/kernel/build-host.cmd" *> "$work/host-build.log";if($LASTEXITCODE){throw 'Host build failed'}}
$provenance=@();if($ArchiveUrl){$provenance=@('--archive-url',$ArchiveUrl)}
& C:/msys64/ucrt64/bin/python.exe -X utf8 "$PSScriptRoot/prepare_rootfs.py" $ArchivePath "$work/rootfs.bundle" --manifest "$out/rootfs.json" --sha256 $sha --id $DistributionId --version $DistributionVersion @provenance
if($LASTEXITCODE){throw 'Rootfs conversion failed'}
$seed="$work/rootfs-$([guid]::NewGuid().ToString('N')).img";$stream=[IO.File]::Create($seed);try{$stream.SetLength(64MB)}finally{$stream.Dispose()}
$old=$env:MOCO_ROOTFS_SEED;try{$env:MOCO_ROOTFS_SEED=$seed;& C:/msys64/usr/bin/bash.exe -lc 'mkfs.minix -3 -i 8192 "$(cygpath -u "$MOCO_ROOTFS_SEED")"';if($LASTEXITCODE){throw 'Rootfs format failed'}}finally{$env:MOCO_ROOTFS_SEED=$old}
& "$m/.native-kernel/host/kernel_boot_probe.exe" rootfs-import $seed "$work/rootfs.bundle" *> "$work/import.log"
if($LASTEXITCODE){Get-Content "$work/import.log" -Tail 12|Out-Host;throw 'Rootfs import failed'}
& "$PSScriptRoot/Test-LinuxHomeImage.ps1" -ImagePath $seed|Out-Host
Copy-Item $seed "$out/LinuxRootfsSeed.img" -Force
$meta=Get-Content "$out/rootfs.json" -Raw|ConvertFrom-Json;$meta|Add-Member SeedSha256 (Get-FileHash "$out/LinuxRootfsSeed.img").Hash -Force;$meta|ConvertTo-Json -Depth 8|Set-Content "$out/rootfs.json"
Copy-Item "$p/Assets/LinuxUserspace/MUSL-COPYRIGHT","$p/Assets/LinuxUserspace/BUSYBOX-LICENSE" $out -Force
@"
$DistributionId $DistributionVersion rootfs, native x86_64, from $url
Archive SHA256: $sha
Original file hashes and any detected package licenses are recorded in rootfs.json.
Retain the source distribution notices when redistributing a custom image.
Upstream musl loader is preserved under /usr/lib/moco. The active interpreter is
the existing Linux-UWP musl 1.2.6 port; no machine emulator is included.
"@|Set-Content "$out/NOTICE.txt"
'PASS: prepared persistent native rootfs seed, profiles and runtime overlay; no package installation.'
