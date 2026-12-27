import hashlib,importlib.util,json,sys,zipfile
from pathlib import Path
root=Path(__file__).resolve().parents[2]
spec=importlib.util.spec_from_file_location('worker',Path(__file__).with_name('Test-WorkerStatePackage.py'));base=importlib.util.module_from_spec(spec);spec.loader.exec_module(base)
def check(files):
 base.check(files);m=json.loads(files['Assets/LinuxKernel/shared-vm-services.json'])
 assert m['Schema']=='moco-shared-vm-services-v1' and m['MaxReaders']==2 and m['GuestParallelEnabled']==json.loads(files.get('Assets/LinuxKernel/worker-pool.json',b'{}')).get('Enabled',False)
 assert all(m[k] for k in ('SharedOwnership','WorkerParking','GlobalServiceSerialization','NestedServices')) and len(m['Sources'])==5
 for s in m['Sources']:assert hashlib.sha256((root/'MoCoLinux/src/colinux/os/uwp'/s['Path']).read_bytes()).hexdigest().upper()==s['Sha256']
if __name__=='__main__':
 p=Path(sys.argv[1])
 with zipfile.ZipFile(p) as z:files={n:z.read(n) for n in z.namelist() if not n.endswith('/')}
 check(files);bad=[]
 x=dict(files);del x['Assets/LinuxKernel/shared-vm-services.json'];bad.append(x)
 for k,v in [('Schema','bad'),('MaxReaders',0),('SharedOwnership',False),('WorkerParking',False),('GlobalServiceSerialization',False),('NestedServices',False),('GuestParallelEnabled',not json.loads(files['Assets/LinuxKernel/shared-vm-services.json'])['GuestParallelEnabled'])]:
  x=dict(files);m=json.loads(x['Assets/LinuxKernel/shared-vm-services.json']);m[k]=v;x['Assets/LinuxKernel/shared-vm-services.json']=json.dumps(m).encode();bad.append(x)
 x=dict(files);m=json.loads(x['Assets/LinuxKernel/shared-vm-services.json']);m['Sources'][0]['Sha256']='0'*64;x['Assets/LinuxKernel/shared-vm-services.json']=json.dumps(m).encode();bad.append(x)
 for x in bad:
  try:check(x)
  except (AssertionError,KeyError):pass
  else:raise AssertionError('Invalid shared VM contract accepted')
 r=dict(SharedVmServicesValidated=True,GuestParallelEnabled=json.loads(files.get('Assets/LinuxKernel/worker-pool.json',b'{}')).get('Enabled',False),Scope='shared ownership, cooperative parking and serialized services; executor count follows worker-pool contract',Package=str(p.resolve()),Sha256=hashlib.sha256(p.read_bytes()).hexdigest().upper(),NegativeCases=len(bad),PackageInstalled=False,CertificateImported=False)
 (p.parent/'shared-vm-package-validation.json').write_text(json.dumps(r,indent=2))
 print('PASS: shared VM ownership, parking/service contract, current sources and nine rejection cases')
