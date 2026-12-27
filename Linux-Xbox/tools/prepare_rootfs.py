"""Convert a trusted distribution tarball into the bounded LKL import format.
Archive files are never extracted into Windows paths; ELF profiling uses flat
temporary files and LLVM instruction boundaries through the existing tool.
"""
import argparse,hashlib,json,posixpath,re,struct,subprocess,tarfile,tempfile
from pathlib import Path
from inspect_distribution import elf_info

def sha(b):return hashlib.sha256(b).hexdigest().upper()
def safe(name):
    while name.startswith('./'):name=name[2:]
    name=name.rstrip('/')
    if not name or name=='.':return ''
    if name.startswith('/') or '\\' in name or any(p in ('','.','..') for p in name.split('/')) or '\0' in name:raise ValueError('Unsafe archive path: '+name)
    if len(name.encode())>1024:raise ValueError('Archive path too long')
    return name

def main():
    a=argparse.ArgumentParser();a.add_argument('archive',type=Path);a.add_argument('output',type=Path);a.add_argument('--manifest',type=Path,required=True);a.add_argument('--sha256',required=True);a.add_argument('--id',default='alpine');a.add_argument('--version',default='3.25.1');a.add_argument('--archive-url');a=a.parse_args()
    if not re.fullmatch('[a-z0-9_-]{1,48}',a.id) or any(c in a.version for c in '\r\n\0'):raise ValueError('Invalid distribution identity')
    raw=a.archive.read_bytes();assert sha(raw)==a.sha256.upper(),'Archive SHA256 mismatch'
    project=Path(__file__).resolve().parents[1];repo=project.parent;items={};upstream={};packages=[]
    with tarfile.open(a.archive) as archive:
        members=archive.getmembers();assert len(members)<=16000
        for m in members:
            name=safe(m.name)
            if not name:continue
            assert name not in items,'Duplicate archive entry'
            if m.isdir():items[name]=(1,m.mode,b'',b'')
            elif m.issym():
                target=m.linkname;assert target and '\0' not in target and '\\' not in target
                items[name]=(2,m.mode,target.encode(),b'')
            elif m.isfile() or m.islnk():
                assert m.size<=16*1024*1024
                data=archive.extractfile(m).read();items[name]=(0,m.mode,b'',data);upstream[name]=sha(data)
            else:raise ValueError('Unsupported archive node '+name)
    assert 'etc/os-release' in items and 'bin/sh' in items,'Rootfs requires /etc/os-release and /bin/sh'
    for paragraph in items.get('lib/apk/db/installed',(0,0,b'',b''))[3].decode().split('\n\n'):
        fields=dict(line.split(':',1) for line in paragraph.splitlines() if ':' in line)
        if 'P' in fields:packages.append(dict(Name=fields['P'],Version=fields.get('V'),License=fields.get('L'),Origin=fields.get('o')))
    # Preserve the vendor loader as provenance; use the existing loader-aware
    # musl bridge at the normal interpreter path, with the same libc ABI.
    loader='lib/ld-musl-x86_64.so.1'
    if loader not in items or items[loader][0]!=0:raise ValueError('Rootfs needs a regular musl x86_64 loader at /lib/ld-musl-x86_64.so.1; glibc and other architectures are unsupported')
    original=items[loader]
    items['usr/lib/moco']=(1,0o755,b'',b'');items['usr/lib/moco/upstream-ld-musl-x86_64.so.1']=original
    runtime=repo/'MoCoLinux/.native-kernel/musl-shared/lib/libc.so'
    items[loader]=(0,0o755,b'',runtime.read_bytes())
    items[loader+'.moco']=(0,0o644,b'',Path(str(runtime)+'.moco').read_bytes())
    generator=repo/'MoCoLinux/src/colinux/os/uwp/user/programs/New-ExecProfile.ps1'
    profiles=[]
    with tempfile.TemporaryDirectory(prefix='moco-rootfs-') as scratch:
        for i,(name,item) in enumerate(list(items.items())):
            kind,mode,link,data=item
            if kind or data[:4]!=b'\x7fELF' or name==loader:continue
            assert data[4:6]==b'\2\1' and struct.unpack_from('<H',data,18)[0]==62,'Only native x86-64 ELF is supported'
            if elf_info(data)['Interpreter'] not in ('','/lib/ld-musl-x86_64.so.1'):raise ValueError('Unsupported ELF interpreter: '+name)
            elf=Path(scratch)/('elf'+str(i));elf.write_bytes(data)
            subprocess.run(['pwsh','-NoProfile','-File',str(generator),'-ElfPath',str(elf),'-AllSyscalls'],check=True,stdout=subprocess.DEVNULL)
            profile=Path(str(elf)+'.moco').read_bytes();items[name+'.moco']=(0,0o644,b'',profile)
            profiles.append(dict(Path=name,Sha256=sha(data),Sites=struct.unpack_from('<Q',profile,16)[0],ProfileSha256=sha(profile)))
    def resolve(name,depth=0):
        if depth>40:raise ValueError('Symlink loop')
        item=items.get(name)
        if item is None:return None
        if item[0]!=2:return name
        target=item[2].decode();return resolve(posixpath.normpath(target.lstrip('/') if target.startswith('/') else posixpath.join(posixpath.dirname(name),target)),depth+1)
    for name,(kind,mode,link,data) in list(items.items()):
        if kind==2:
            resolved=resolve(name)
            if resolved and items[resolved][3][:4]==b'\x7fELF':items[name+'.moco']=(2,mode,link+b'.moco',b'')
    marker=('moco-rootfs-v1\n'+a.id+'\n'+a.version+'\n').encode();items['etc/moco-rootfs-release']=(0,0o644,b'',marker)
    payload=bytearray()
    for name,(kind,mode,link,data) in sorted(items.items(),key=lambda pair:(pair[1][0]!=1,pair[0].count('/'),pair[0])):
        path=name.encode();payload+=struct.pack('<IIIIQ',kind,mode&0o777,len(path),len(link),len(data))+path+link+data
    assert len(payload)<64*1024*1024-64 and len(items)<=32768
    a.output.parent.mkdir(parents=True,exist_ok=True);a.output.write_bytes(struct.pack('<8sIIQ32s8x',b'MRFS0001',len(items),0,len(payload),hashlib.sha256(payload).digest())+payload)
    metadata=dict(Schema='moco-rootfs-v1',Milestone='M38',Distribution=a.id,Version=a.version,Architecture='x86_64',MachineEmulation=False,ArchiveSha256=sha(raw),ArchiveUrl=a.archive_url or (f'https://dl-cdn.alpinelinux.org/alpine/v3.25/releases/x86_64/alpine-minirootfs-{a.version}-x86_64.tar.gz' if a.id=='alpine' and a.version=='3.25.1' else None),BundleSha256=sha(a.output.read_bytes()),Entries=len(items),Profiles=profiles,RuntimeLoaderSha256=sha(runtime.read_bytes()),OriginalLoaderSha256=sha(original[3]),UpstreamFiles=upstream,Packages=packages,CompatibilityOverlay=['ported musl loader and exact instruction profiles','existing UWP desktop components installed at session start'],PreservedHome=True,SeedBytes=64*1024*1024,ImportedModes='0777; no setuid/setgid bits',Limitations=['musl x86_64 profile; glibc and arbitrary distributions are not validated','applications still require supported native ABI/syscalls','root and home use the two existing internal block slots; USB file bridge remains available','Xbox hardware acceptance pending'])
    a.manifest.parent.mkdir(parents=True,exist_ok=True);a.manifest.write_text(json.dumps(metadata,indent=2)+'\n')
    print(f'Prepared {a.id} {a.version}: {len(items)} entries, {len(profiles)} vendor ELF profiles')
if __name__=='__main__':main()
