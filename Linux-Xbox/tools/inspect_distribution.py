"""Read-only architecture/ABI inspection of ISO payloads and prepared rootfs.
Uses the existing Minix reader and installed 7-Zip; never mounts an ISO or boots
its kernel. Extracted payloads use flat temporary names, not archive paths.
"""
import argparse,gzip,hashlib,json,os,struct,subprocess,tarfile,tempfile
from pathlib import Path
from minix_rootfs import MinixImage

def elf_info(data):
    if len(data)<64 or data[:4]!=b'\x7fELF':return None
    cls,endian=data[4:6];machine=struct.unpack_from('<H',data,18)[0]
    if endian!=1:return dict(Class=cls,Machine=machine,Architecture='unsupported-endian',Interpreter='')
    phoff=struct.unpack_from('<I' if cls==1 else '<Q',data,28 if cls==1 else 32)[0]
    ents,num=struct.unpack_from('<HH',data,42 if cls==1 else 54);interpreter=''
    if cls not in (1,2) or num>512 or ents<(32 if cls==1 else 56) or phoff+num*ents>len(data):raise ValueError('Invalid ELF headers')
    for i in range(num):
        off=phoff+i*ents
        if struct.unpack_from('<I',data,off)[0]==3:
            at=struct.unpack_from('<I' if cls==1 else '<Q',data,off+4 if cls==1 else off+8)[0]
            interpreter=data[at:at+4096].split(b'\0')[0].decode('utf-8','strict')
    return dict(Class=cls,Machine=machine,Architecture='i386' if (cls,machine)==(1,3) else 'x86_64' if (cls,machine)==(2,62) else 'unsupported',Interpreter=interpreter)

def listing(seven,path):
    text=subprocess.run([seven,'l','-slt','-sccUTF-8',str(path)],capture_output=True,check=True,timeout=60).stdout.decode('utf-8-sig').replace('\r\n','\n')
    parts=text.split('----------',1)
    if len(parts)!=2:raise ValueError('Archive listing unavailable')
    result=[]
    for block in parts[1].strip().split('\n\n'):
        fields={}
        for line in block.splitlines():
            if ' = ' in line:
                key,value=line.split(' = ',1);fields[key]=value
        if 'Path' in fields:result.append(fields)
    if len(result)>200000:raise ValueError('Archive entry limit')
    return result

def extract(seven,path,name,limit):
    p=subprocess.run([seven,'e','-so','-sccUTF-8',str(path),name],capture_output=True,check=True,timeout=120)
    if len(p.stdout)>limit:raise ValueError('Sample exceeds inspection limit')
    return p.stdout

def fingerprint(read,names):
    candidates=[n for n in names if n.replace('\\','/').rsplit('/',1)[-1] in ('busybox','dash','bash','sh','ld-linux.so.2','ld-linux-x86-64.so.2','ld-musl-x86_64.so.1')]
    candidates.sort(key=lambda n:(n.rsplit('/',1)[-1] not in ('busybox','dash','bash'),len(n)))
    samples=[]
    for name in candidates[:16]:
        data=read(name);info=elf_info(data)
        if info:samples.append(dict(Path=name,**info))
    if not samples:raise ValueError('No executable architecture evidence in rootfs')
    archs={e['Architecture'] for e in samples};interpreters={e['Interpreter'] for e in samples if e['Interpreter']}
    musl=any('ld-musl' in p for p in interpreters);glibc=any('ld-linux' in p for p in interpreters)
    libc='mixed' if musl and glibc else 'musl' if musl else 'glibc' if glibc else 'unknown'
    return samples,sorted(archs),libc

def inspect(path,seven):
    path=Path(path).resolve();digest=hashlib.file_digest(path.open('rb'),'sha256').hexdigest().upper()
    report=dict(SourceName=path.name,SourceSha256=digest,SourceBytes=path.stat().st_size,MachineEmulation=False)
    with tempfile.TemporaryDirectory(prefix='moco-distro-') as temp:
        magic=path.open('rb').read(4)
        if path.suffix.lower()=='.img':
            fs=MinixImage(path.read_bytes());names=list(fs.tree());read=fs.read
            samples,archs,libc=fingerprint(read,names);report['Format']='minix-rootfs'
            marker=fs.read('etc/moco-rootfs-release').decode();report['Marker']=marker
            if not marker.startswith('moco-rootfs-v1\n'):raise ValueError('Invalid prepared rootfs marker')
            # Prepared images must retain the current loader-aware runtime.
            runtime=Path(__file__).resolve().parents[2]/'MoCoLinux/.native-kernel/musl-shared/lib/libc.so'
            prepared=fs.read('lib/ld-musl-x86_64.so.1')==runtime.read_bytes()
            for sample in samples:
                b=read(sample['Path']);profile=read(sample['Path']+'.moco');assert profile[:8]==b'MOCOELF1' and profile[24:56]==hashlib.sha256(b).digest()
            prepared=prepared and all(e['Interpreter'] in ('','/lib/ld-musl-x86_64.so.1') for e in samples)
            if prepared:libc='musl'
            report['PreparedRuntime']=prepared
        elif path.suffix.lower()=='.iso':
            names=[e['Path'].replace('\\','/') for e in listing(seven,path)]
            payloads=[n for n in names if n.lower().endswith(('.squashfs','/linuxfs','/core.gz','/corepure64.gz','/filesystem.squashfs'))]
            if not payloads:raise ValueError('No supported live rootfs payload found in ISO')
            payload=sorted(payloads,key=lambda n:('squashfs' not in n and not n.endswith('/linuxfs'),n))[0]
            target=Path(temp)/'payload';target.write_bytes(extract(seven,path,payload,2*1024**3))
            if target.open('rb').read(2)==b'\x1f\x8b':
                with gzip.open(target,'rb') as f:cpio=f.read(256*1024**2+1)
                if len(cpio)>256*1024**2:raise ValueError('Initramfs inspection limit')
                target=Path(temp)/'root.cpio';target.write_bytes(cpio)
            roots=[e['Path'].replace('\\','/') for e in listing(seven,target)]
            samples,archs,libc=fingerprint(lambda n:extract(seven,target,n,16*1024**2),roots)
            report.update(Format='live-iso',Payload=payload,PreparedRuntime=False,OriginalGraphics='X11' if any('xorg' in n.lower() or 'xvesa' in n.lower() or 'flwm' in n.lower() or 'fluxbox' in n.lower() for n in names+roots) else 'unknown')
        else:
            with tarfile.open(path) as tar:
                members={m.name.removeprefix('./'):m for m in tar.getmembers() if m.isfile()};samples,archs,libc=fingerprint(lambda n:tar.extractfile(members[n]).read(16*1024**2+1),list(members))
            report.update(Format='rootfs-archive',PreparedRuntime=False)
    reasons=[]
    if archs!=['x86_64']:reasons.append('ABI '+','.join(archs)+': executor nativo i386 nao implementado')
    if libc!='musl':reasons.append('loader '+libc+': integracao glibc nao implementada')
    if not report.get('PreparedRuntime'):reasons.append('converter para imagem rootfs perfilada antes de iniciar')
    if report.get('OriginalGraphics')=='X11':reasons.append('desktop original requer servidor/ponte X11, ainda nao implementado')
    report.update(Executables=samples,Architectures=archs,Libc=libc,CanStart=not reasons,Blockers=reasons,ConsoleSupported=not reasons,AppWaylandSupported=not reasons,OriginalDesktopSupported=False)
    return report

if __name__=='__main__':
    p=argparse.ArgumentParser();p.add_argument('source');p.add_argument('--output',required=True,type=Path);p.add_argument('--sevenzip',default=r'C:\Program Files\7-Zip\7z.exe');a=p.parse_args()
    result=inspect(a.source,a.sevenzip);a.output.parent.mkdir(parents=True,exist_ok=True);a.output.write_text(json.dumps(result,indent=2)+'\n');print(json.dumps({k:result[k] for k in ('SourceName','Architectures','Libc','CanStart','Blockers')}))
