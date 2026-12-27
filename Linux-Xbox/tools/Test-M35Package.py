# SPDX-License-Identifier: GPL-2.0-or-later
import hashlib,importlib.util,json,sys,zipfile
from pathlib import Path
root=Path(__file__).resolve().parents[2]
spec=importlib.util.spec_from_file_location('m35',Path(__file__).with_name('Test-M34Package.py'))
base=importlib.util.module_from_spec(spec);spec.loader.exec_module(base)
def digest(p):return hashlib.sha256(p.read_bytes()).hexdigest().upper()
def check(files):
    base.check(files)
    m=json.loads(files['Assets/LinuxKernel/scheduler-fairness.json'])
    assert m['Schema']=='moco-scheduler-fairness-v1' and m['Milestone']=='M35'
    assert m['Quantum']==32 and m['TaskLimit']==64 and m['SnapshotBudget']==536870912
    assert m['RoundRobin'] and m['SafePoints'] and m['Accounting'] and m['Parallel']==json.loads(files.get('Assets/LinuxKernel/worker-pool.json',b'{}')).get('Enabled',False) and len(m['Sources'])==17
    for entry in m['Sources']:assert entry['Sha256']==digest(root/entry['Path']),'Stale M35 source '+entry['Path']
    assert not any('m35-process' in n or 'm35_fairness_test' in n for n in files),'Fixture packaged'
if __name__=='__main__':
    package=Path(sys.argv[1])
    with zipfile.ZipFile(package) as z:files={n:z.read(n) for n in z.namelist() if not n.endswith('/')}
    check(files);negative=[]
    broken=dict(files);del broken['Assets/LinuxKernel/scheduler-fairness.json'];negative.append(broken)
    for key,value in [('Schema','bad'),('RoundRobin',False),('SafePoints',False),('Accounting',False),('Quantum',0),('Parallel',not json.loads(files['Assets/LinuxKernel/scheduler-fairness.json'])['Parallel'])]:
        broken=dict(files);m=json.loads(broken['Assets/LinuxKernel/scheduler-fairness.json']);m[key]=value;broken['Assets/LinuxKernel/scheduler-fairness.json']=json.dumps(m).encode();negative.append(broken)
    broken=dict(files);m=json.loads(broken['Assets/LinuxKernel/scheduler-fairness.json']);m['Sources'][0]['Sha256']='0'*64;broken['Assets/LinuxKernel/scheduler-fairness.json']=json.dumps(m).encode();negative.append(broken)
    broken=dict(files);broken['Assets/LinuxUserspace/m35_fairness_test.c']=b'fixture';negative.append(broken)
    for broken in negative:
        try:check(broken)
        except (AssertionError,KeyError):pass
        else:raise AssertionError('Invalid M35 package accepted')
    result=dict(Milestone='M35',Passed=True,Package=str(package.resolve()),Sha256=digest(package),NegativeCases=len(negative),SchedulerFairness=True,ProfileAndDependencyClosure=True,PackageInstalled=False,CertificateImported=False,HardwareExecuted=False)
    (package.parent/'m35-package-validation.json').write_text(json.dumps(result,indent=2)+'\n')
    print('PASS: M35 cooperative scheduler fairness, source provenance, M34 closure and nine rejection cases')


