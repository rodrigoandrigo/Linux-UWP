import hashlib, importlib.util, json, sys, zipfile
from pathlib import Path
root=Path(__file__).resolve().parents[2]
spec=importlib.util.spec_from_file_location('pool',Path(__file__).with_name('Test-WorkerPoolPackage.py'))
base=importlib.util.module_from_spec(spec);spec.loader.exec_module(base)

def check(files):
    base.check(files)
    m=json.loads(files['Assets/LinuxKernel/native-preemption.json'])
    assert m['Schema']=='moco-native-preemption-v1' and m['Milestone']=='M37'
    assert m['QuantumMs']==8 and m['Workers']==2
    for key in ('Enabled','CpuOnly','SerialAndPool','DynamicModules','HandlerThunksExcluded','ControllerRestoresBeforeVmMutation','PendingMainStackCaptured','CrossPageFetch','ReservationBoundariesRespected'): assert m[key] is True
    assert len(m['Sources'])==5 and len(m['Limits'])==4
    for s in m['Sources']: assert hashlib.sha256((root/'MoCoLinux/src/colinux/os/uwp'/s['Path']).read_bytes()).hexdigest().upper()==s['Sha256']
    assert not any('preemption_test' in n or '/preemption/' in n for n in files)

if __name__=='__main__':
    p=Path(sys.argv[1])
    with zipfile.ZipFile(p) as z: files={n:z.read(n) for n in z.namelist() if not n.endswith('/')}
    check(files);bad=[]
    x=dict(files);del x['Assets/LinuxKernel/native-preemption.json'];bad.append(x)
    for key,value in [('Schema','bad'),('QuantumMs',0),('Workers',3)]+[(k,False) for k in ('Enabled','CpuOnly','SerialAndPool','DynamicModules','HandlerThunksExcluded','ControllerRestoresBeforeVmMutation','PendingMainStackCaptured','CrossPageFetch','ReservationBoundariesRespected')]:
        x=dict(files);m=json.loads(x['Assets/LinuxKernel/native-preemption.json']);m[key]=value;x['Assets/LinuxKernel/native-preemption.json']=json.dumps(m).encode();bad.append(x)
    x=dict(files);m=json.loads(x['Assets/LinuxKernel/native-preemption.json']);m['Sources'][0]['Sha256']='0'*64;x['Assets/LinuxKernel/native-preemption.json']=json.dumps(m).encode();bad.append(x)
    for x in bad:
        try: check(x)
        except (AssertionError,KeyError): pass
        else: raise AssertionError('Invalid preemption package accepted')
    r=dict(Milestone='M37',Passed=True,CpuOnlyPreemption=True,QuantumMs=8,NegativeCases=len(bad),Sha256=hashlib.sha256(p.read_bytes()).hexdigest().upper(),PackageInstalled=False,CertificateImported=False,HardwareExecuted=False)
    (p.parent/'preemption-package-validation.json').write_text(json.dumps(r,indent=2))
    print('PASS: timed Linux preemption, current source provenance and fourteen rejection cases')
