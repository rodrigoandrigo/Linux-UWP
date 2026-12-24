# SPDX-License-Identifier: GPL-2.0-or-later
"""Port only VM mapping and executable-origin plumbing; musl owns linking/TLS."""
from pathlib import Path
import sys
root = Path(sys.argv[1])
source = root / '.native-kernel/musl-source'
path = source / 'ldso/dynlink.c'
text = path.read_text()
if 'MOCO_PROFILED_MODULE_V1' not in text:
    start = text.index('static void *map_library(int fd, struct dso *dso)')
    end = text.index('static int path_open(', start)
    replacement = '''/* MOCO_PROFILED_MODULE_V1: native mappings, original musl linking/TLS. */
static void *map_library(int fd, struct dso *dso, const char *path)
{
    struct {
        size_t base, map, length, dynamic, phdr, phnum;
        size_t tls, tls_size, tls_length, tls_align, relro_start, relro_end;
    } info = {0};
    long status = __syscall(0x4d4f4301, path, &info, fd);
    if (status < 0) { errno = -status; return 0; }
    dso->base = (void *)info.base;
    dso->map = (void *)info.map;
    dso->map_len = info.length;
    dso->dynv = (void *)info.dynamic;
    dso->phdr = (void *)info.phdr;
    dso->phnum = info.phnum;
    dso->phentsize = sizeof(Phdr);
    dso->tls.image = (void *)info.tls;
    dso->tls.size = info.tls_size;
    dso->tls.len = info.tls_length;
    dso->tls.align = info.tls_align;
    dso->relro_start = info.relro_start;
    dso->relro_end = info.relro_end;
    return dso->map;
}

'''
    text = text[:start] + replacement + text[end:]
    for before, after in (
        ('map_library(fd, &temp_dso)', 'map_library(fd, &temp_dso, pathname)'),
        ('map_library(fd, &app)', 'map_library(fd, &app, argv[0])'),
    ):
        if text.count(before) != 1:
            raise SystemExit('Unexpected musl map_library call layout')
        text = text.replace(before, after, 1)
    start = text.index('\tif (p->kernel_mapped) {', text.index('static int fixup_rpath('))
    end = text.index('\n\tt = strrchr(origin,', start)
    text = text[:start] + '''\t/* AT_EXECFN supplies app.name in this VFS without procfs. */
    if (p->kernel_mapped && libc.secure) return 0;
    origin = p->name;
''' + text[end:]
    path.write_text(text, newline='\n')
else:
    for expected in ('map_library(fd, &temp_dso, pathname)', 'map_library(fd, &app, argv[0])', 'AT_EXECFN supplies app.name'):
        if expected not in text:
            raise SystemExit('Inconsistent existing musl loader patch')
gate = Path(__file__).with_name('musl_syscall_gate.S').read_text()
(source / 'src/thread/x86_64/moco_gate.s').write_text(gate, newline='\n')
print('Prepared profiled musl loader mapping ABI V1')
