# SPDX-License-Identifier: GPL-2.0-or-later
import hashlib,importlib.util,json,sys,zipfile
from pathlib import Path
root=Path(__file__).resolve().parents[2]
spec=importlib.util.spec_from_file_location('m28',Path(__file__).with_name('Test-M28Package.py'))
base=importlib.util.module_from_spec(spec);spec.loader.exec_module(base)
def digest(p):return hashlib.sha256(p.read_bytes()).hexdigest().upper()
def check(files):
    base.check(files)
    m=json.loads(files['Assets/LinuxKernel/native-ipc.json'])
    assert m['Schema']=='moco-native-ipc-v1' and m['Milestone']=='M29'
    assert m['KernelObjectsAuthoritative'] and m['PosixQueues'] and m['SemUndo']
    assert m['Sysv']==['shared memory','semaphores','messages']
    assert (m['SemidDsNativeBytes'],m['SemidDsLklBytes'],m['ShmidDsBytes'],m['MsqidDsBytes'],m['MqAttrBytes'])==(104,88,112,120,64)
    assert m['ShmAttachPrivateService']=='-0x4d4f4355' and m['AttachmentsPerVm']==128 and m['SemopMax']==500
    assert m['Notifications'][:2]==['SIGEV_NONE','SIGEV_SIGNAL through M28 native queues'] and m['Notifications'][2:] in ([],['SIGEV_THREAD through musl pthreads/netlink'])
    kernel=root/'MoCoLinux/.native-kernel'
    config=(kernel/'build-lkl-native/.config').read_text()
    for option in ('SYSVIPC','POSIX_MQUEUE'):
        assert 'CONFIG_'+option+'=y\n' in config
        assert ('CONFIG_'+option+'=y\n').encode() in files['Assets/LinuxKernel/config']
    assert m['KernelObjectSha256']==digest(kernel/'build-lkl-native/lkl-msvc.obj')
    assert len(m['KernelSources'])==5 and len(m['Sources'])==8
    for item in m['KernelSources']:assert item['Sha256']==digest(kernel/'lkl-source'/item['Path']),'Stale IPC kernel source '+item['Path']
    for item in m['Sources']:assert item['Sha256']==digest(root/item['Path']),'Stale IPC source '+item['Path']
    assert not any('m29-ipc' in n or 'm29_ipc_test' in n for n in files),'Fixture packaged'
if __name__=='__main__':
    package=Path(sys.argv[1])
    with zipfile.ZipFile(package) as z:files={n:z.read(n) for n in z.namelist() if not n.endswith('/')}
    check(files);negative=[]
    broken=dict(files);del broken['Assets/LinuxKernel/native-ipc.json'];negative.append(broken)
    for k,v in [('KernelObjectsAuthoritative',False),('PosixQueues',False),('SemUndo',False),('SemidDsNativeBytes',88),('ShmAttachPrivateService','none'),('KernelObjectSha256','0'*64)]:
        broken=dict(files);m=json.loads(broken['Assets/LinuxKernel/native-ipc.json']);m[k]=v;broken['Assets/LinuxKernel/native-ipc.json']=json.dumps(m).encode();negative.append(broken)
    for field in ('Sources','KernelSources'):
        broken=dict(files);m=json.loads(broken['Assets/LinuxKernel/native-ipc.json']);m[field][0]['Sha256']='0'*64;broken['Assets/LinuxKernel/native-ipc.json']=json.dumps(m).encode();negative.append(broken)
    for broken in negative:
        try:check(broken)
        except (AssertionError,KeyError):pass
        else:raise AssertionError('Invalid M29 package accepted')
    result=dict(Milestone='M29',Passed=True,Package=str(package.resolve()),Sha256=digest(package),NegativeCases=len(negative),KernelIpcProvenance=True,ProfileAndDependencyClosure=True,PackageInstalled=False,CertificateImported=False,HardwareExecuted=False)
    (package.parent/'m29-package-validation.json').write_text(json.dumps(result,indent=2)+'\n')
    print('PASS: M29 IPC objects, native ABI/lifetimes, M28 closure and nine rejection cases')
