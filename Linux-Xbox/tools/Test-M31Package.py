# SPDX-License-Identifier: GPL-2.0-or-later
import hashlib,importlib.util,json,sys,zipfile
from pathlib import Path
root=Path(__file__).resolve().parents[2]
spec=importlib.util.spec_from_file_location('m30',Path(__file__).with_name('Test-M30Package.py'))
base=importlib.util.module_from_spec(spec);spec.loader.exec_module(base)
def digest(p):return hashlib.sha256(p.read_bytes()).hexdigest().upper()
def check(files):
    base.check(files)
    m=json.loads(files['Assets/LinuxKernel/multithread-process.json'])
    assert m['Schema']=='moco-multithread-process-v1' and m['Milestone']=='M31'
    assert all(m[k] for k in ('MultithreadFork','MultithreadExec','LeaderPidPreserved','CrossThreadWait','FailedExecKeepsPeers','CallbackFork'))
    assert m['TaskLimit']==64 and m['SnapshotBudgetBytes']==536870912 and len(m['Sources'])==9
    for i in m['Sources']:assert i['Sha256']==digest(root/i['Path']),'Stale M31 source '+i['Path']
    kernel=root/'MoCoLinux/.native-kernel'
    for key,path in [('ForkSourceSha256','musl-source/src/process/fork.c'),('MqSourceSha256','musl-source/src/mq/mq_notify.c'),('StaticMuslSha256','musl-native/lib/libc.a'),('SharedMuslSha256','musl-shared/lib/libc.so'),('KernelObjectSha256','build-lkl-native/lkl-msvc.obj')]:assert m[key]==digest(kernel/path),'Stale '+key
    assert m['SharedMuslSha256']==hashlib.sha256(files['Assets/LinuxUserspace/ld-musl-x86_64.so.1']).hexdigest().upper()
    assert json.loads(files['Assets/LinuxKernel/ipc-namespaces.json'])['MultithreadForkExec']
    assert not any('m31-process' in n or 'm31_process_test' in n for n in files),'Fixture packaged'
if __name__=='__main__':
    package=Path(sys.argv[1])
    with zipfile.ZipFile(package) as z:files={n:z.read(n) for n in z.namelist() if not n.endswith('/')}
    check(files);negative=[]
    broken=dict(files);del broken['Assets/LinuxKernel/multithread-process.json'];negative.append(broken)
    for k,v in [('MultithreadFork',False),('MultithreadExec',False),('LeaderPidPreserved',False),('FailedExecKeepsPeers',False),('CallbackFork',False),('SharedMuslSha256','0'*64),('ForkSourceSha256','0'*64)]:
        broken=dict(files);m=json.loads(broken['Assets/LinuxKernel/multithread-process.json']);m[k]=v;broken['Assets/LinuxKernel/multithread-process.json']=json.dumps(m).encode();negative.append(broken)
    broken=dict(files);m=json.loads(broken['Assets/LinuxKernel/multithread-process.json']);m['Sources'][0]['Sha256']='0'*64;broken['Assets/LinuxKernel/multithread-process.json']=json.dumps(m).encode();negative.append(broken)
    for broken in negative:
        try:check(broken)
        except (AssertionError,KeyError):pass
        else:raise AssertionError('Invalid M31 package accepted')
    result=dict(Milestone='M31',Passed=True,Package=str(package.resolve()),Sha256=digest(package),NegativeCases=len(negative),MultithreadForkExec=True,LeaderPidPreserved=True,MuslForkProvenance=True,ProfileAndDependencyClosure=True,PackageInstalled=False,CertificateImported=False,HardwareExecuted=False)
    (package.parent/'m31-package-validation.json').write_text(json.dumps(result,indent=2)+'\n')
    print('PASS: M31 multithread fork/exec, musl/helper provenance, M30 closure and nine rejection cases')
