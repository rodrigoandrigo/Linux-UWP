import hashlib,importlib.util,json,sys,zipfile
from pathlib import Path
root=Path(__file__).resolve().parents[2]
def module(name,file):
    spec=importlib.util.spec_from_file_location(name,Path(__file__).with_name(file));m=importlib.util.module_from_spec(spec);spec.loader.exec_module(m);return m
base=module('preemption','Test-PreemptionPackage.py');seed=module('seed','Test-RootfsSeed.py')
def check(files):
    m=json.loads(files['Assets/LinuxKernel/distribution-rootfs.json'])
    assert m['Schema']=='moco-distribution-rootfs-v1' and m['Milestone']=='M38'
    assert m['Distribution']=='Alpine 3.25.1' and m['ProfileSiteLimit']==8192
    assert m['MachineEmulation'] is False and m['VforkSharedMemory'] is False
    for k in ('NativeX64','SameLkl','PersistentRoot','ExistingHomePreserved','SafeImport','VforkParentWait'): assert m[k] is True
    assert len(m['Sources'])==18 and len({s['Path'] for s in m['Sources']})==18
    for s in m['Sources']: assert hashlib.sha256((root/s['Path']).read_bytes()).hexdigest().upper()==s['Sha256']
    meta=json.loads(files['Assets/LinuxRootfs/rootfs.json'])
    assert meta['Distribution']=='alpine' and meta['Version']=='3.25.1'
    assert meta['ArchiveSha256']=='B1382140C8E6C1B83D2AA7A1E2F1EA96D049110E9E75F79EA64AF63EC0FA5A53'
    for name in ('NOTICE.txt','MUSL-COPYRIGHT','BUSYBOX-LICENSE'):assert len(files['Assets/LinuxRootfs/'+name])>20
    stats=seed.check(files['Assets/LinuxRootfs/LinuxRootfsSeed.img'],meta,files['Assets/LinuxUserspace/ld-musl-x86_64.so.1'])
    assert not any('rootfs_vfork_test' in n or '.bundle' in n for n in files)
    base.check(files);return stats
if __name__=='__main__':
    p=Path(sys.argv[1])
    with zipfile.ZipFile(p) as z:files={n:z.read(n) for n in z.namelist() if not n.endswith('/')}
    stats=check(files);bad=[]
    for name in ('Assets/LinuxRootfs/LinuxRootfsSeed.img','Assets/LinuxRootfs/NOTICE.txt'):
        x=dict(files);del x[name];bad.append(x)
    for key,value in [('Schema','bad'),('ProfileSiteLimit',128),('MachineEmulation',True),('SameLkl',False),('PersistentRoot',False),('ExistingHomePreserved',False),('SafeImport',False),('VforkParentWait',False)]:
        x=dict(files);m=json.loads(x['Assets/LinuxKernel/distribution-rootfs.json']);m[key]=value;x['Assets/LinuxKernel/distribution-rootfs.json']=json.dumps(m).encode();bad.append(x)
    x=dict(files);m=json.loads(x['Assets/LinuxKernel/distribution-rootfs.json']);m['Sources'][0]['Sha256']='0'*64;x['Assets/LinuxKernel/distribution-rootfs.json']=json.dumps(m).encode();bad.append(x)
    x=dict(files);b=bytearray(x['Assets/LinuxRootfs/LinuxRootfsSeed.img']);b[1048]^=1;x['Assets/LinuxRootfs/LinuxRootfsSeed.img']=bytes(b);bad.append(x)
    for x in bad:
        try:check(x)
        except (AssertionError,KeyError):pass
        else:raise AssertionError('Invalid rootfs package accepted')
    r=dict(Milestone='M38',Passed=True,Distribution='Alpine 3.25.1',NativeRootfs=True,Seed=stats,NegativeCases=len(bad),Sha256=hashlib.sha256(p.read_bytes()).hexdigest().upper(),PackageInstalled=False,CertificateImported=False,HardwareExecuted=False)
    (p.parent/'rootfs-package-validation.json').write_text(json.dumps(r,indent=2))
    print('PASS: vendor rootfs, native profiles, loader overlay, current sources and twelve rejection cases')
