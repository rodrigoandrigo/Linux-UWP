# SPDX-License-Identifier: GPL-2.0-or-later
import hashlib, importlib.util, json, sys, zipfile
from pathlib import Path
root=Path(__file__).resolve().parents[2]
spec=importlib.util.spec_from_file_location('m31',Path(__file__).with_name('Test-M31Package.py'))
base=importlib.util.module_from_spec(spec);spec.loader.exec_module(base)
def digest(p):return hashlib.sha256(p.read_bytes()).hexdigest().upper()
def check(files):
    base.check(files)
    m=json.loads(files['Assets/LinuxKernel/terminal-reads.json'])
    assert m['Schema']=='moco-terminal-reads-v1' and m['Milestone']=='M32'
    assert all(m[k] for k in ('VminVtime','Readv','PartialSignalCompletion','PinnedDescription'))
    assert len(m['Sources'])==2
    for entry in m['Sources']:assert entry['Sha256']==digest(root/entry['Path']),'Stale M32 source'
    assert not any('m32-process' in n or 'm32_read_test' in n for n in files),'Fixture packaged'
if __name__=='__main__':
    package=Path(sys.argv[1])
    with zipfile.ZipFile(package) as z:files={n:z.read(n) for n in z.namelist() if not n.endswith('/')}
    check(files);negative=[]
    broken=dict(files);del broken['Assets/LinuxKernel/terminal-reads.json'];negative.append(broken)
    for key,value in [('Schema','bad'),('Milestone','M31'),('VminVtime',False),('Readv',False),('PartialSignalCompletion',False),('PinnedDescription',False)]:
        broken=dict(files);m=json.loads(broken['Assets/LinuxKernel/terminal-reads.json']);m[key]=value;broken['Assets/LinuxKernel/terminal-reads.json']=json.dumps(m).encode();negative.append(broken)
    broken=dict(files);m=json.loads(broken['Assets/LinuxKernel/terminal-reads.json']);m['Sources'][0]['Sha256']='0'*64;broken['Assets/LinuxKernel/terminal-reads.json']=json.dumps(m).encode();negative.append(broken)
    broken=dict(files);broken['Assets/LinuxUserspace/m32_read_test.c']=b'fixture';negative.append(broken)
    for broken in negative:
        try:check(broken)
        except (AssertionError,KeyError):pass
        else:raise AssertionError('Invalid M32 package accepted')
    result=dict(Milestone='M32',Passed=True,Package=str(package.resolve()),Sha256=digest(package),NegativeCases=len(negative),TerminalReads=True,ProfileAndDependencyClosure=True,PackageInstalled=False,CertificateImported=False,HardwareExecuted=False)
    (package.parent/'m32-package-validation.json').write_text(json.dumps(result,indent=2)+'\n')
    print('PASS: M32 terminal reads, current source provenance, M31 closure and nine rejection cases')
