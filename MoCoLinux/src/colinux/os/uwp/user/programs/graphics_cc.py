# SPDX-License-Identifier: GPL-2.0-or-later
"""Native Windows clang driver for cross-building profiled musl userspace."""
import os, re, subprocess, sys, tempfile
from pathlib import Path
prefix = Path(os.environ['MOCO_GRAPHICS_PREFIX']).as_posix()
args = sys.argv[1:]
def convert(arg):
    return re.sub(r'(?<![A-Za-z0-9])/(?:c|C)/', 'C:/', arg)
args = [convert(a) for a in args]
metadata = any(a in ('--version', '-dumpmachine', '-print-search-dirs', '-print-sysroot') for a in args)
compile_only = metadata or any(a in ('-c', '-E', '-S', '-fsyntax-only') for a in args)
flags = ['--target=x86_64-linux-gnu', '--sysroot='+prefix, '-isystem', prefix+'/include', '-mno-red-zone', '-fno-stack-protector']
if not compile_only:
    flags += ['-nostdlib', '-fuse-ld=lld', '-L'+prefix+'/lib', '-Wl,-z,max-page-size=4096', '-Wl,--build-id=none']
    if '-shared' not in args and '-r' not in args:
        flags += ['-pie', prefix+'/lib/Scrt1.o', prefix+'/lib/crti.o']
    args += ['-lc']
    if '-shared' not in args and '-r' not in args:
        args += [prefix+'/lib/crtn.o']
with tempfile.NamedTemporaryFile(mode='w', suffix='.rsp', delete=False, encoding='utf-8') as f:
    for a in flags+args:
        f.write('"'+a.replace('\\','/').replace('"','\\"')+'"\n')
    response=f.name
try:
    result=subprocess.run(['C:/Program Files/LLVM/bin/clang.exe','@'+response])
finally:
    os.unlink(response)
sys.exit(result.returncode)
