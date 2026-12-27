import hashlib,json,struct,subprocess,sys,uuid
from pathlib import Path
from minix_rootfs import MinixImage
project=Path(__file__).resolve().parents[1];repo=project.parent
probe=repo/'MoCoLinux/.native-kernel/host/kernel_boot_probe.exe'
def bundle(entries):
    p=bytearray()
    for kind,path,link,data in entries:
        path=path.encode();link=link.encode();p+=struct.pack('<IIIIQ',kind,0o755,len(path),len(link),len(data))+path+link+data
    return struct.pack('<8sIIQ32s8x',b'MRFS0001',len(entries),0,len(p),hashlib.sha256(p).digest())+p
valid=[(1,'etc','',b''),(1,'bin','',b''),(0,'bin/busybox','',b'fixture'),(0,'etc/moco-rootfs-release','',b'moco-rootfs-v1\ntest\n1\n')]
good=bundle(valid);cases={'magic':b'BADMAGIC'+good[8:],'digest':good[:24]+bytes(32)+good[56:],'duplicate':bundle(valid+[valid[-1]]),'kind':bundle([(4,'bad','',b'')]+valid),'missing-marker':bundle(valid[:-1]),'parent-link':bundle([(2,'escape','/',b''),(0,'escape/rootfs-escape','',b'x')]+valid)}
for name in ('../escape','/absolute','etc/../../escape','a\\b'):cases['path-'+str(len(cases))]=bundle([(0,name,'',b'x')]+valid)
work=project/'validation'/('rootfs-negatives-'+uuid.uuid4().hex);work.mkdir()
for name,data in cases.items():
    image=work/(name+'.img');image.write_bytes((project/'Assets/LinuxHomeSeed.img').read_bytes());blob=work/(name+'.bundle');blob.write_bytes(data)
    p=subprocess.run([str(probe),'rootfs-import',str(image),str(blob)],capture_output=True,timeout=45)
    (work/(name+'.log')).write_bytes(p.stdout+p.stderr)
    assert p.returncode!=0,'Invalid import accepted: '+name
    fs=MinixImage(image.read_bytes());assert 'etc/moco-rootfs-release' not in fs.tree(),'Failed import committed marker'
print('PASS: rootfs corruption, traversal, duplicates, node types and symlink-parent rejection; cases='+str(len(cases)))
report=dict(Passed=True,NegativeCases=len(cases),Work=str(work),ProbeSha256=hashlib.sha256(probe.read_bytes()).hexdigest().upper(),PackageInstalled=False,CertificateImported=False)
(project/'validation/rootfs-negatives.json').write_text(json.dumps(report,indent=2))
