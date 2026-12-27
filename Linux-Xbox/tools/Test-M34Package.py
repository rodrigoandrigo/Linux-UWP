# SPDX-License-Identifier: GPL-2.0-or-later
import hashlib,importlib.util,json,sys,zipfile
from pathlib import Path
root=Path(__file__).resolve().parents[2]
spec=importlib.util.spec_from_file_location('m33',Path(__file__).with_name('Test-M33Package.py'))
base=importlib.util.module_from_spec(spec);spec.loader.exec_module(base)
def digest(p):return hashlib.sha256(p.read_bytes()).hexdigest().upper()
def check(files):
    base.check(files)
    m=json.loads(files['Assets/LinuxKernel/backend-inventory.json'])
    assert m['Schema']=='moco-backend-inventory-v1' and m['Milestone']=='M34'
    assert all(m[k] for k in ('AudioInventory','VideoInventory','StorageInventory','ReadOnly','SharedCapabilities','LiveAudioAvailability','BlockIoctlConsistency','ExistingFuse','PathsPrivate'))
    assert not m['PhysicalHardwareEnumeration'] and len(m['Sources'])==15
    for entry in m['Sources']:assert entry['Sha256']==digest(root/entry['Path']),'Stale M34 source '+entry['Path']
    assert not any('m34-process' in n or 'm34_inventory_test' in n for n in files),'Fixture packaged'
if __name__=='__main__':
    package=Path(sys.argv[1])
    with zipfile.ZipFile(package) as z:files={n:z.read(n) for n in z.namelist() if not n.endswith('/')}
    check(files);negative=[]
    broken=dict(files);del broken['Assets/LinuxKernel/backend-inventory.json'];negative.append(broken)
    for key,value in [('Schema','bad'),('AudioInventory',False),('VideoInventory',False),('StorageInventory',False),('ReadOnly',False),('PhysicalHardwareEnumeration',True)]:
        broken=dict(files);m=json.loads(broken['Assets/LinuxKernel/backend-inventory.json']);m[key]=value;broken['Assets/LinuxKernel/backend-inventory.json']=json.dumps(m).encode();negative.append(broken)
    broken=dict(files);m=json.loads(broken['Assets/LinuxKernel/backend-inventory.json']);m['Sources'][0]['Sha256']='0'*64;broken['Assets/LinuxKernel/backend-inventory.json']=json.dumps(m).encode();negative.append(broken)
    broken=dict(files);broken['Assets/LinuxUserspace/m34_inventory_test.c']=b'fixture';negative.append(broken)
    for broken in negative:
        try:check(broken)
        except (AssertionError,KeyError):pass
        else:raise AssertionError('Invalid M34 package accepted')
    result=dict(Milestone='M34',Passed=True,Package=str(package.resolve()),Sha256=digest(package),NegativeCases=len(negative),BackendInventory=True,ProfileAndDependencyClosure=True,PackageInstalled=False,CertificateImported=False,HardwareExecuted=False)
    (package.parent/'m34-package-validation.json').write_text(json.dumps(result,indent=2)+'\n')
    print('PASS: M34 coherent backend inventory, source provenance, M33 closure and nine rejection cases')
