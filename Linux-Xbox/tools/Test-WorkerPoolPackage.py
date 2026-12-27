import hashlib, importlib.util, json, sys, zipfile
from pathlib import Path
root=Path(__file__).resolve().parents[2]
spec=importlib.util.spec_from_file_location('shared',Path(__file__).with_name('Test-SharedVmPackage.py'))
base=importlib.util.module_from_spec(spec);spec.loader.exec_module(base)

def check(files):
    base.check(files)
    m=json.loads(files['Assets/LinuxKernel/worker-pool.json'])
    assert m['Schema']=='moco-worker-pool-v1' and m['Milestone']=='M36.4'
    assert m['Workers']==2 and m['InlineSyscalls']==[14,39,60,158,186,218]
    for k in ('Enabled','SameVm','PersistentHostThreads','ControllerOwnsRunQueue','MutationsOnController','SerializedServices','PrivateTlsAndExceptions'): assert m[k] is True
    assert len(m['Sources'])==5 and len(m['Limits'])==5
    for s in m['Sources']: assert hashlib.sha256((root/'MoCoLinux/src/colinux/os/uwp'/s['Path']).read_bytes()).hexdigest().upper()==s['Sha256']
    assert not any('m363_parallel_acceptance' in n or '/m363/' in n for n in files)

if __name__=='__main__':
    p=Path(sys.argv[1])
    with zipfile.ZipFile(p) as z: files={n:z.read(n) for n in z.namelist() if not n.endswith('/')}
    check(files);bad=[]
    x=dict(files);del x['Assets/LinuxKernel/worker-pool.json'];bad.append(x)
    for key,value in [('Schema','bad'),('Workers',1),('Enabled',False),('SameVm',False),('PersistentHostThreads',False),('MutationsOnController',False),('PrivateTlsAndExceptions',False),('InlineSyscalls',[])]:
        x=dict(files);m=json.loads(x['Assets/LinuxKernel/worker-pool.json']);m[key]=value;x['Assets/LinuxKernel/worker-pool.json']=json.dumps(m).encode();bad.append(x)
    x=dict(files);m=json.loads(x['Assets/LinuxKernel/worker-pool.json']);m['Sources'][0]['Sha256']='0'*64;x['Assets/LinuxKernel/worker-pool.json']=json.dumps(m).encode();bad.append(x)
    for x in bad:
        try: check(x)
        except (AssertionError,KeyError): pass
        else: raise AssertionError('Invalid worker pool contract accepted')
    r=dict(Milestone='M36.4',Passed=True,Workers=2,ControlledGuestParallel=True,NegativeCases=len(bad),Sha256=hashlib.sha256(p.read_bytes()).hexdigest().upper(),PackageInstalled=False,CertificateImported=False,HardwareExecuted=False)
    (p.parent/'worker-pool-package-validation.json').write_text(json.dumps(r,indent=2))
    print('PASS: two-worker controlled guest pool, source provenance and ten rejection cases')
