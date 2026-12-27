import hashlib,importlib.util,json,sys,zipfile
from pathlib import Path
root=Path(__file__).resolve().parents[2]
p=Path(sys.argv[1]);spec=importlib.util.spec_from_file_location('m35',Path(__file__).with_name('Test-M35Package.py'));base=importlib.util.module_from_spec(spec);spec.loader.exec_module(base)
with zipfile.ZipFile(p) as z: files={n:z.read(n) for n in z.namelist() if not n.endswith('/')}
base.check(files)
m=json.loads(files['Assets/LinuxKernel/worker-foundation.json'])
assert m['Milestone']=='M36.1' and m['ComponentReaders']==2 and m['GuestExecutors']==(2 if json.loads(files.get('Assets/LinuxKernel/worker-pool.json',b'{}')).get('Enabled',False) else 1) and m['GuestParallelEnabled']==json.loads(files.get('Assets/LinuxKernel/worker-pool.json',b'{}')).get('Enabled',False)
for item in m['Sources']:assert hashlib.sha256((root/'MoCoLinux/src/colinux/os/uwp/user'/item['Path']).read_bytes()).hexdigest().upper()==item['Sha256']
r=dict(Milestone='M36.1',WorkerFoundationValidated=True,GuestParallelCompleted=json.loads(files.get('Assets/LinuxKernel/worker-pool.json',b'{}')).get('Enabled',False),Scope='worker foundation; executor count follows worker-pool contract',Package=str(p.resolve()),Sha256=hashlib.sha256(p.read_bytes()).hexdigest().upper(),PackageInstalled=False,CertificateImported=False)
(p.parent/'m361-package-validation.json').write_text(json.dumps(r,indent=2))
print('PASS: M36.1 foundation contract and declared guest executor count')
