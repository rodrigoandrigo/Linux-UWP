#requires -Version 7.0
param()
$ErrorActionPreference='Stop'
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'));$cache=[IO.Path]::GetFullPath((Join-Path $project '../MoCoLinux/.native-kernel'))
$sources=@(
 @{Archive='dosfstools-4.2.tar.gz';Directory='dosfstools-source';Url='https://github.com/dosfstools/dosfstools/releases/download/v4.2/dosfstools-4.2.tar.gz';Sha256='64926EEBF90092DCA21B14259A5301B7B98E7B1943E8A201C7D726084809B527'},
 @{Archive='ntfs-3g_ntfsprogs-2022.10.3.tgz';Directory='ntfsprogs-source';Url='https://tuxera.com/opensource/ntfs-3g_ntfsprogs-2022.10.3.tgz';Sha256='F20E36EE68074B845E3629E6BCED4706AD053804CBAF062FBAE60738F854170C'})
foreach($source in $sources){
 $archive=Join-Path $cache $source.Archive;$directory=Join-Path $cache $source.Directory
 if(!(Test-Path $archive)){Invoke-WebRequest $source.Url -OutFile $archive}
 if((Get-FileHash $archive).Hash -ne $source.Sha256){throw 'Filesystem test-tool archive SHA256 mismatch'}
 if(!(Test-Path "$directory/configure")){New-Item -ItemType Directory -Force $directory|Out-Null;& tar.exe -xf $archive --strip-components=1 -C $directory;if($LASTEXITCODE){throw 'Test tools extraction failed'}}
}
$script=@'
#!/usr/bin/env bash
set -euo pipefail
export PATH=/usr/bin:$PATH
export MSYS=winsymlinks:sys
cd "__CACHE__"
mkdir -p build-dosfstools build-ntfsprogs
cd build-dosfstools
if [ ! -f Makefile ]; then ../dosfstools-source/configure CC=/usr/bin/gcc --without-udev --disable-dependency-tracking; fi
make -j8
cd ../build-ntfsprogs
if [ ! -f posix-tools-v1 ]; then if [ -f Makefile ]; then make clean; fi; ac_cv_header_windows_h=no ../ntfsprogs-source/configure CC=/usr/bin/gcc --disable-ntfs-3g --disable-mount-helper --disable-shared --enable-static --disable-crypto --without-uuid --without-hd --disable-dependency-tracking; touch posix-tools-v1; fi
make -C include
make -C libntfs-3g -j8
make -C ntfsprogs -j8 mkntfs.exe ntfsfix.exe ntfsls.exe ntfscat.exe
'@
$unix='/'+$cache.Substring(0,1).ToLower()+$cache.Substring(2).Replace([char]92,[char]47)
$file=Join-Path $cache 'build-filesystem-test-tools.sh';[IO.File]::WriteAllText($file,$script.Replace('__CACHE__',$unix).Replace("`r`n","`n"),[Text.UTF8Encoding]::new($false))
& C:/msys64/usr/bin/bash.exe ($unix+'/build-filesystem-test-tools.sh')
if($LASTEXITCODE){throw 'Filesystem test tool build failed'}
[pscustomobject]@{Sources=$sources;Installed=$false;Purpose='Disposable filesystem image creation and independent verification only'}|ConvertTo-Json -Depth 5|Set-Content (Join-Path $cache 'filesystem-test-tools.json')
Write-Output 'PASS: FAT and NTFS image tools compiled locally; no installation.'

