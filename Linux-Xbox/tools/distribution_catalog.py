"""Generic registration of inspected live media or prepared native images.

An ISO entry is diagnostic only. Registration never boots a kernel, translates
instructions, replaces an unsupported libc, or marks an unprepared image ready.
"""
import argparse, hashlib, json, re, shutil
from pathlib import Path
from inspect_distribution import inspect
from minix_rootfs import MinixImage

HEADER = 'moco-distributions-v1\n'
FIELDS = ('Id','Name','Format','Architecture','Libc','Image','Sha256','Shell',
          'HomePolicy','Console','AppWayland','OriginalGraphics','Reason')

def entry(report, identity, name, image='', home='private', shell='/bin/sh'):
    if not re.fullmatch('[a-z0-9_-]{1,48}', identity):
        raise ValueError('ID must contain 1-48 lowercase ASCII letters, digits, - or _')
    if not name or len(name)>160:raise ValueError('Name must contain 1-160 characters')
    if home not in ('private','shared'):raise ValueError('Invalid home policy')
    if not shell.startswith('/') or not all(re.fullmatch('[a-zA-Z0-9_.+-]+',s) and s not in ('.','..') for s in shell[1:].split('/')):
        raise ValueError('Invalid shell path')
    ready = report['CanStart']
    return dict(zip(FIELDS, (identity, name, 'minix' if ready else report['Format'],
        ','.join(report['Architectures']), report['Libc'], image if ready else '',
        report['SourceSha256'], shell, home, '1' if ready else '0',
        '1' if ready else '0', report.get('OriginalGraphics','app-wayland' if ready else 'unknown'),
        '; '.join(report['Blockers']))))

def write_catalog(path, entries):
    if len(entries)>64 or len({e['Id'] for e in entries})!=len(entries):
        raise ValueError('Duplicate IDs or catalog limit')
    lines=[]
    for e in entries:
        values=[e[k] for k in FIELDS]
        if any(any(c in v for c in '\r\n\t\0') for v in values):
            raise ValueError('Invalid catalog field')
        lines.append('\t'.join(values))
    path=Path(path);path.parent.mkdir(parents=True,exist_ok=True)
    path.write_text(HEADER+'\n'.join(lines)+'\n',encoding='utf-8',newline='\n')

def register(source, destination, identity, name, home, sevenzip, shell='/bin/sh'):
    source=Path(source).resolve();destination=Path(destination).resolve()
    report=inspect(source,sevenzip)
    catalog=destination/'catalog.tsv';entries=[]
    if catalog.exists():
        text=catalog.read_text(encoding='utf-8')
        if not text.startswith(HEADER):raise ValueError('Invalid existing catalog')
        entries=[dict(zip(FIELDS,line.split('\t'),strict=True)) for line in text[len(HEADER):].splitlines() if line]
    if any(e['Id']==identity for e in entries):raise ValueError('ID already registered; existing disks were not modified')
    relative=identity+'/rootfs.img' if report['CanStart'] else ''
    item=entry(report,identity,name,relative,home,shell)
    if report['CanStart']:
        fs=MinixImage(source.read_bytes());binary=fs.read(shell);profile=fs.read(shell+'.moco')
        if not (fs.inode(fs.lookup(shell))[0]&0o111) or binary[:4]!=b'\x7fELF' or profile[:8]!=b'MOCOELF1' or profile[24:56]!=hashlib.sha256(binary).digest():
            raise ValueError('Shell must be an executable with a matching native profile')
        target=destination/relative;target.parent.mkdir(parents=True,exist_ok=True)
        if target.exists():raise ValueError('Seed already exists; refusing to replace')
        shutil.copyfile(source,target)
    report_path=destination/(identity+'.inspection.json')
    report_path.parent.mkdir(parents=True,exist_ok=True)
    report_path.write_text(json.dumps(report,indent=2)+'\n',encoding='utf-8')
    write_catalog(catalog,entries+[item])
    return item

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('source');p.add_argument('--destination',required=True,type=Path)
    p.add_argument('--id',required=True);p.add_argument('--name',required=True)
    p.add_argument('--home',choices=('shared','private'),default='private')
    p.add_argument('--shell',default='/bin/sh')
    p.add_argument('--sevenzip',default=r'C:\Program Files\7-Zip\7z.exe')
    a=p.parse_args()
    print(json.dumps(register(a.source,a.destination,a.id,a.name,a.home,a.sevenzip,a.shell),indent=2))
