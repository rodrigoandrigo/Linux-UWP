import hashlib,importlib.util,json,sys,zipfile
from pathlib import Path
root=Path(__file__).resolve().parents[2]
spec=importlib.util.spec_from_file_location('m35',Path(__file__).with_name('Test-M35Package.py'));base=importlib.util.module_from_spec(spec);spec.loader.exec_module(base)
def check(files):
 base.check(files)
 m=json.loads(files['Assets/LinuxKernel/worker-state.json'])
 assert m['Schema']=='moco-worker-state-v1' and m['RouterSlots']==2 and m['GuestParallelEnabled']==json.loads(files.get('Assets/LinuxKernel/worker-pool.json',b'{}')).get('Enabled',False)
 assert all(m[k] for k in ('WorkerStateSeparated','Tls','Signals','ExceptionRouter','PrivateTrampolines')) and len(m['Sources'])==3
 for s in m['Sources']:assert hashlib.sha256((root/'MoCoLinux/src/colinux/os/uwp/user'/s['Path']).read_bytes()).hexdigest().upper()==s['Sha256']
if __name__=='__main__':
 p=Path(sys.argv[1])
 with zipfile.ZipFile(p) as z:files={n:z.read(n) for n in z.namelist() if not n.endswith('/')}
 check(files);bad=[]
 x=dict(files);del x['Assets/LinuxKernel/worker-state.json'];bad.append(x)
 for k,v in [('Tls',False),('Signals',False),('ExceptionRouter',False),('PrivateTrampolines',False),('RouterSlots',1),('GuestParallelEnabled',not json.loads(files['Assets/LinuxKernel/worker-state.json'])['GuestParallelEnabled']),('Schema','bad')]:
  x=dict(files);m=json.loads(x['Assets/LinuxKernel/worker-state.json']);m[k]=v;x['Assets/LinuxKernel/worker-state.json']=json.dumps(m).encode();bad.append(x)
 x=dict(files);m=json.loads(x['Assets/LinuxKernel/worker-state.json']);m['Sources'][0]['Sha256']='0'*64;x['Assets/LinuxKernel/worker-state.json']=json.dumps(m).encode();bad.append(x)
 for x in bad:
  try:check(x)
  except (AssertionError,KeyError):pass
  else:raise AssertionError('Invalid worker state contract accepted')
 r=dict(WorkerStateSeparated=True,Package=str(p.resolve()),Sha256=hashlib.sha256(p.read_bytes()).hexdigest().upper(),NegativeCases=len(bad),GuestParallelEnabled=json.loads(files.get('Assets/LinuxKernel/worker-pool.json',b'{}')).get('Enabled',False),PackageInstalled=False,CertificateImported=False)
 (p.parent/'worker-state-package-validation.json').write_text(json.dumps(r,indent=2))
 print('PASS: worker state isolation, private trampolines, routing ABI sources and nine rejection cases')
