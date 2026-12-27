# SPDX-License-Identifier: GPL-2.0-or-later
import hashlib,importlib.util,json,sys,zipfile
from pathlib import Path
root=Path(__file__).resolve().parents[2]
spec=importlib.util.spec_from_file_location('m32',Path(__file__).with_name('Test-M32Package.py'))
base=importlib.util.module_from_spec(spec);spec.loader.exec_module(base)
def digest(p):return hashlib.sha256(p.read_bytes()).hexdigest().upper()
def check(files):
    base.check(files)
    m=json.loads(files['Assets/LinuxKernel/receive-waitall.json'])
    assert m['Schema']=='moco-receive-waitall-v1' and m['Milestone']=='M33'
    assert all(m[k] for k in ('Recv','Recvmsg','UnixStreams','TcpIPv4','TcpIPv6','Peek','PartialSignals','ReceiveTimeout','AncillaryBoundary','PinnedDescription'))
    assert len(m['Sources'])==5
    for entry in m['Sources']:assert entry['Sha256']==digest(root/entry['Path']),'Stale M33 source'
    assert not any('m33-process' in n or 'm33_waitall_test' in n for n in files),'Fixture packaged'
if __name__=='__main__':
    package=Path(sys.argv[1])
    with zipfile.ZipFile(package) as z:files={n:z.read(n) for n in z.namelist() if not n.endswith('/')}
    check(files);negative=[]
    broken=dict(files);del broken['Assets/LinuxKernel/receive-waitall.json'];negative.append(broken)
    for key,value in [('Schema','bad'),('Recv',False),('Recvmsg',False),('Peek',False),('ReceiveTimeout',False),('AncillaryBoundary',False)]:
        broken=dict(files);m=json.loads(broken['Assets/LinuxKernel/receive-waitall.json']);m[key]=value;broken['Assets/LinuxKernel/receive-waitall.json']=json.dumps(m).encode();negative.append(broken)
    broken=dict(files);m=json.loads(broken['Assets/LinuxKernel/receive-waitall.json']);m['Sources'][0]['Sha256']='0'*64;broken['Assets/LinuxKernel/receive-waitall.json']=json.dumps(m).encode();negative.append(broken)
    broken=dict(files);broken['Assets/LinuxUserspace/m33_waitall_test.c']=b'fixture';negative.append(broken)
    for broken in negative:
        try:check(broken)
        except (AssertionError,KeyError):pass
        else:raise AssertionError('Invalid M33 package accepted')
    result=dict(Milestone='M33',Passed=True,Package=str(package.resolve()),Sha256=digest(package),NegativeCases=len(negative),ReceiveWaitAll=True,ProfileAndDependencyClosure=True,PackageInstalled=False,CertificateImported=False,HardwareExecuted=False)
    (package.parent/'m33-package-validation.json').write_text(json.dumps(result,indent=2)+'\n')
    print('PASS: M33 recv/recvmsg WAITALL, source provenance, M32 closure and nine rejection cases')
