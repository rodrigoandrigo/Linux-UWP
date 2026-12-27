"""Cross-build upstream Foot against the existing musl/Wayland prefix."""
from pathlib import Path
import os,sys,json,hashlib,subprocess,urllib.request,shutil
root=Path(sys.argv[1]).resolve();programs=Path(__file__).parent
cache=root/'.native-kernel';sources=cache/'graphics-sources';build=cache/'build-graphics';prefix=cache/'graphics-prefix'
os.environ['MOCO_GRAPHICS_PREFIX']=str(prefix)
os.environ['PYTHONUTF8']='1'
def run(args,**kw):subprocess.run([str(x) for x in args],check=True,**kw)
for item in json.loads((programs/'foot-sources.lock.json').read_text()):
    archive=sources/(item['Name']+'.archive');directory=sources/item['Name']
    if not archive.exists():urllib.request.urlretrieve(item['Url'],archive)
    assert hashlib.sha256(archive.read_bytes()).hexdigest().upper()==item['Sha256']
    if not directory.exists():
        directory.mkdir();run(['tar.exe','-xf',archive]+([] if item.get('Deb') else ['--strip-components=1'])+['-C',directory])
        if item.get('Deb'):
            data=next(directory.glob('data.tar.*'));run(['tar.exe','-xf',data,'-C',directory])
native=build/'native'
os.environ['PATH']=str(native/'bin')+';'+os.environ['PATH']
def unix(path):
    path=path.as_posix();return '/'+path[0].lower()+path[2:]
if not (native/'bin/gperf.exe').exists():
    work=build/'gperf-foot';work.mkdir(exist_ok=True)
    command="export PATH=/ucrt64/bin:/usr/bin:$PATH\ncd '"+unix(work)+"'\n'"+unix(sources/'gperf-3.1/configure')+"' CFLAGS='-O2 -std=gnu11' CXXFLAGS='-O2 -std=gnu++11' --prefix='"+unix(native)+"'\nmake -j8\nmake install\n"
    script=work/'build.sh';script.write_text('set -eu\n'+command)
    run(['C:/msys64/usr/bin/bash.exe',str(script)])
meson='C:/msys64/ucrt64/bin/meson.exe'
def library(name,options):
    dest=build/name
    if not (dest/'build.ninja').exists():run([meson,'setup',dest,sources/name,'--prefix=/','--libdir=lib','--cross-file='+str(build/'cross.ini'),'--native-file='+str(build/'native.ini'),'--wrap-mode=nodownload','--buildtype=release','-Dwerror=false']+options)
    run([meson,'compile','-C',dest,'-j','8'])
    run([meson,'install','-C',dest,'--no-rebuild','--destdir='+str(prefix)])
library('tllist-1.0.4',[])
library('freetype-2.12.1',['-Dbrotli=disabled','-Dbzip2=disabled','-Dharfbuzz=disabled','-Dpng=disabled','-Dzlib=disabled','-Dtests=disabled'])
expat=build/'expat-foot';expat.mkdir(exist_ok=True)
toolchain=expat/'toolchain.cmake'
toolchain.write_text('set(CMAKE_SYSTEM_NAME Linux)\nset(CMAKE_SYSTEM_PROCESSOR x86_64)\nset(CMAKE_C_COMPILER "'+sys.executable.replace('\\','/')+'")\nset(CMAKE_C_COMPILER_ARG1 "'+(programs/'graphics_cc.py').as_posix()+'")\nset(CMAKE_AR "C:/Program Files/LLVM/bin/llvm-ar.exe")\nset(CMAKE_RANLIB "C:/Program Files/LLVM/bin/llvm-ranlib.exe")\nset(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)\n')
if not (expat/'build.ninja').exists():run(['cmake','-S',sources/'expat-2.5.0/expat','-B',expat,'-G','Ninja','-DCMAKE_TOOLCHAIN_FILE='+str(toolchain),'-DCMAKE_POLICY_VERSION_MINIMUM=3.5','-DCMAKE_SKIP_RPATH=ON','-DCMAKE_INSTALL_PREFIX='+str(prefix),'-DCMAKE_BUILD_TYPE=Release','-DEXPAT_BUILD_DOCS=OFF','-DEXPAT_BUILD_EXAMPLES=OFF','-DEXPAT_BUILD_TESTS=OFF','-DEXPAT_BUILD_TOOLS=OFF','-DEXPAT_SHARED_LIBS=ON','-DCMAKE_INSTALL_LIBDIR=lib'])
run(['cmake','--build',expat,'-j','8'])
run(['cmake','--install',expat])
p=sources/'fontconfig-2.14.1/meson.build';text=p.read_text();text=text.replace('gperf_snippet_format.format(gperf.full_path())','gperf_snippet_format.format('+repr((native/'bin/gperf.exe').as_posix())+')');p.write_text(text)
library('fontconfig-2.14.1',['-Ddoc=disabled','-Dnls=disabled','-Dtests=disabled','-Dtools=disabled','-Dcache-build=disabled','-Ddefault-fonts-dirs=/usr/share/fonts','-Dadditional-fonts-dirs=[]','-Dcache-dir=/home/.cache/fontconfig'])
library('fcft-3.1.5',['-Ddocs=disabled','-Dgrapheme-shaping=disabled','-Drun-shaping=disabled','-Dsvg-backend=none'])
# Build-time protocol XML paths must refer to the host staging prefix.
p=sources/'foot-1.13.1/meson.build';text=p.read_text();text=text.replace("wayland_protocols.get_variable('pkgdatadir')",repr((prefix/'share/wayland-protocols').as_posix()));p.write_text(text)
p=sources/'foot-1.13.1/fdm.c';text=p.read_text()
if 'MOCO_FOOT_LIFECYCLE' not in text:
    text='#include "'+(programs/'session_lifecycle.h').as_posix()+'"\n'+text
    anchor='fdm_poll(struct fdm *fdm)\n{'
    assert text.count(anchor)==1
    text=text.replace(anchor,anchor+"\n    /* MOCO_FOOT_LIFECYCLE: join the existing session checkpoint. */\n    static int registered; if(!registered){lifecycle_register(32);registered=1;}\n    long generation=lifecycle_checkpoint(32);if(generation>0)lifecycle_ack(32,generation,0);lifecycle_resumed(32);",1)
    text=text.replace('tll_length(fdm->fds), -1, &fdm->sigmask','tll_length(fdm->fds), 50, &fdm->sigmask')
    p.write_text(text)
# The existing NOMMU frontend guarantees SHRINK and SEAL, but not GROW.
# Retry only those guarantees when the stronger upstream request is rejected.
p=sources/'foot-1.13.1/shm.c';text=p.read_text()
anchor='F_SEAL_GROW | F_SEAL_SHRINK | /*F_SEAL_FUTURE_WRITE |*/ F_SEAL_SEAL) < 0)'
if anchor in text:
    text=text.replace(anchor,'F_SEAL_GROW | F_SEAL_SHRINK | /*F_SEAL_FUTURE_WRITE |*/ F_SEAL_SEAL) < 0 &&\n        (errno != EOPNOTSUPP || fcntl(pool_fd, F_ADD_SEALS, F_SEAL_SHRINK | F_SEAL_SEAL) < 0))')
    p.write_text(text)
# Reuse the same contiguous ftruncate allocator used by libweston: the
# NOMMU memfd backend does not implement posix_fallocate reservation.
p=sources/'wayland-1.22.0/cursor/os-compatibility.c';text=p.read_text();text=text.replace('#ifdef HAVE_POSIX_FALLOCATE','#if 0 /* UWP NOMMU contiguous ftruncate allocator */');p.write_text(text)
library('wayland-1.22.0',['-Ddocumentation=false','-Dtests=false'])
library('foot-1.13.1',['-Ddocs=disabled','-Dthemes=false','-Dime=false','-Dgrapheme-clustering=disabled','-Dtests=false','-Dterminfo=disabled','-Ddefault-terminfo=xterm-256color','-Dc_link_args=-Wl,--dynamic-linker=/lib/ld-musl-x86_64.so.1'])
print('PASS: upstream Foot and font dependencies cross-built for musl')
output=root.parent/'Linux-Xbox/Assets/LinuxFoot';output.mkdir(exist_ok=True)
for name in ['foot','libfcft.so.4','libfontconfig.so.1','libfreetype.so.6','libexpat.so.1','libwayland-cursor.so.0']:
    shutil.copyfile(prefix/('bin' if name=='foot' else 'lib')/name,output/name)
shutil.copyfile(sources/'dejavu-core-2.37-6/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf',output/'DejaVuSansMono.ttf')
terminfo=build/'foot-terminfo';terminfo.mkdir(exist_ok=True)
info=terminfo/'foot.info';info.write_text((sources/'foot-1.13.1/foot.info').read_text().replace('@default_terminfo@','foot'))
run(['C:/msys64/usr/bin/tic.exe','-x','-o',unix(terminfo),unix(info)])
shutil.copyfile(next(terminfo.rglob('foot')),output/'foot.terminfo')
(output/'fonts.conf').write_text('<?xml version="1.0"?><!DOCTYPE fontconfig SYSTEM "urn:fontconfig:fonts.dtd"><fontconfig><dir>/usr/share/fonts</dir><cachedir>/home/.cache/fontconfig</cachedir><alias><family>monospace</family><prefer><family>DejaVu Sans Mono</family></prefer></alias></fontconfig>\n')
(output/'foot.ini').write_text('[main]\nfont=DejaVu Sans Mono:pixelsize=16\nworkers=0\nterm=foot\n[colors]\nbackground=142132\nforeground=dce9f5\n[tweak]\nmax-shm-pool-size-mb=0\n')
(output/'Compose').write_text('# SPDX-License-Identifier: GPL-2.0-or-later\n# Small, explicit compose table for the bundled UTF-8 terminal.\n<Multi_key> <c> <comma> : "ç" U00E7\n<Multi_key> <C> <comma> : "Ç" U00C7\n<Multi_key> <asciitilde> <a> : "ã" U00E3\n<Multi_key> <asciitilde> <o> : "õ" U00F5\n<dead_tilde> <a> : "ã" U00E3\n<dead_tilde> <o> : "õ" U00F5\n',encoding='utf-8')
licenses=output/'licenses';licenses.mkdir(exist_ok=True)
for name,license in [('foot-1.13.1','LICENSE'),('fcft-3.1.5','LICENSE'),('freetype-2.12.1','docs/FTL.TXT'),('freetype-2.12.1','docs/GPLv2.TXT'),('fontconfig-2.14.1','COPYING'),('expat-2.5.0','expat/COPYING'),('tllist-1.0.4','LICENSE'),('dejavu-core-2.37-6','usr/share/doc/fonts-dejavu-core/copyright')]:
    shutil.copyfile(sources/name/license,licenses/(name+'-'+Path(license).name))
shutil.copyfile(programs/'foot-sources.lock.json',output/'sources.lock.json')
