#requires -Version 7.0
param()
$ErrorActionPreference='Stop'
$project=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'));$moco=[IO.Path]::GetFullPath((Join-Path $project '../MoCoLinux'));$cache=Join-Path $moco '.native-kernel'
$archive=Join-Path $cache 'alsa-lib-1.2.13.tar.bz2';$hash='8C4FF37553CBE89618E187E4C779F71A9BB2A8B27B91F87ED40987CC9233D8F6'
if(!(Test-Path $archive)){Invoke-WebRequest 'https://www.alsa-project.org/files/pub/lib/alsa-lib-1.2.13.tar.bz2' -OutFile $archive}
if((Get-FileHash $archive).Hash -ne $hash){throw 'ALSA archive SHA256 mismatch'}
$source=Join-Path $cache 'alsa-source';$build=Join-Path $cache 'build-alsa'
if(!(Test-Path "$source/configure")){New-Item -ItemType Directory -Force $source|Out-Null;& tar.exe -xf $archive --strip-components=1 -C $source;if($LASTEXITCODE){throw 'ALSA extraction failed'}}
New-Item -ItemType Directory -Force $build|Out-Null
function Unix($path){'/'+$path.Substring(0,1).ToLower()+$path.Substring(2).Replace('\','/')}
$script=@'
#!/usr/bin/env bash
set -euo pipefail
export PATH="/c/Program Files/LLVM/bin:/usr/bin:$PATH"
export MOCO_GRAPHICS_PREFIX="__PREFIX__"
cd "__BUILD__"
cat > cc <<'EOF'
#!/usr/bin/env bash
exec /ucrt64/bin/python.exe "__DRIVER__" "$@"
EOF
chmod +x cc
if [ ! -f shared-build-v2 ]; then
 if [ -f Makefile ]; then make clean; fi
 CC="$PWD/cc" LD=ld.lld NM=llvm-nm OBJDUMP=llvm-objdump AR=llvm-ar RANLIB=llvm-ranlib STRIP=llvm-strip CFLAGS='-O2 -fPIC -mno-red-zone' \
 "__SOURCE__/configure" --host=x86_64-linux-gnu --build=x86_64-pc-msys --prefix=/usr \
 --enable-shared --disable-static --disable-python --disable-aload --disable-rawmidi --disable-seq --disable-hwdep \
 --disable-ucm --disable-topology --disable-mixer --disable-old-symbols --without-versioned \
 --with-pcm-plugins=hw --with-ctl-plugins=hw --disable-dependency-tracking
 touch shared-build-v2
fi
make -C include stamp-vh
cp include/asoundlib.h include/version.h '__SOURCE__/include/'
mkdir -p include/alsa
cp '__SOURCE__/include/'*.h include/alsa/
cp include/config.h include/alsa/config.h
make -j8
'@
$script=$script.Replace('__PREFIX__',($cache.Replace([char]92,[char]47)+'/graphics-prefix')).Replace('__BUILD__',(Unix $build)).Replace('__SOURCE__',(Unix $source)).Replace('__DRIVER__',($moco.Replace([char]92,[char]47)+'/src/colinux/os/uwp/user/programs/graphics_cc.py'))
[IO.File]::WriteAllText("$build/build.sh",$script.Replace("`r`n","`n"),[Text.UTF8Encoding]::new($false))
& C:/msys64/usr/bin/bash.exe (Unix "$build/build.sh")
if($LASTEXITCODE){throw 'ALSA cross build failed'}
$output=Join-Path $project 'Assets/LinuxAlsa';New-Item -ItemType Directory -Force $output|Out-Null
Copy-Item "$build/src/.libs/libasound.so.2.0.0" "$output/libasound.so.2" -Force
Copy-Item "$source/COPYING" "$output/COPYING" -Force
& "$moco/src/colinux/os/uwp/user/programs/New-ExecProfile.ps1" -ElfPath "$output/libasound.so.2"
if($LASTEXITCODE){throw 'ALSA profiling failed'}
[pscustomobject]@{Version='1.2.13';ArchiveSha256=$hash;Source='https://www.alsa-project.org/files/pub/lib/alsa-lib-1.2.13.tar.bz2';Configure='hardware playback/control plugins; no external plugins';Files=@(Get-ChildItem $output -File|Where-Object Name -ne build.json|ForEach-Object {[pscustomobject]@{Name=$_.Name;Sha256=(Get-FileHash $_.FullName).Hash}})}|ConvertTo-Json -Depth 4|Set-Content "$output/build.json"






