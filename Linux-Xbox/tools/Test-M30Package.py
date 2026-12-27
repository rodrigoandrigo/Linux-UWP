# SPDX-License-Identifier: GPL-2.0-or-later
import hashlib,importlib.util,json,sys,zipfile
from pathlib import Path
root=Path(__file__).resolve().parents[2]
spec=importlib.util.spec_from_file_location('m29',Path(__file__).with_name('Test-M29Package.py'))
base=importlib.util.module_from_spec(spec);spec.loader.exec_module(base)
def digest(p):return hashlib.sha256(p.read_bytes()).hexdigest().upper()
def check(files):
    base.check(files)
    m=json.loads(files['Assets/LinuxKernel/ipc-namespaces.json'])
    assert m['Schema']=='moco-ipc-namespaces-v1' and m['Milestone']=='M30'
    assert all(m[k] for k in ('IpcNamespaces','SigevThread','CallbackAttributes','CallbackRearm','ThreadCancellationCookies'))
    assert m['CookieBytes']==32 and m['NamespaceHandles']=='real LKL nsproxy and nsfs file references'
    assert m['Syscalls']==['unshare(CLONE_NEWIPC)','clone(CLONE_NEWIPC)','setns(fd, CLONE_NEWIPC or zero)']
    for option in ('NAMESPACES','IPC_NS','SYSVIPC','POSIX_MQUEUE'):assert ('CONFIG_'+option+'=y\n').encode() in files['Assets/LinuxKernel/config']
    kernel=root/'MoCoLinux/.native-kernel'
    assert m['KernelObjectSha256']==digest(kernel/'build-lkl-native/lkl-msvc.obj')
    assert m['SharedMuslSha256']==digest(kernel/'musl-shared/lib/libc.so')==hashlib.sha256(files['Assets/LinuxUserspace/ld-musl-x86_64.so.1']).hexdigest().upper()
    assert m['StaticMuslSha256']==digest(kernel/'musl-native/lib/libc.a')
    assert len(m['Sources'])==10 and len(m['KernelSources'])==4
    for i in m['Sources']:assert i['Sha256']==digest(root/i['Path']),'Stale M30 source '+i['Path']
    for i in m['KernelSources']:assert i['Sha256']==digest(kernel/'lkl-source'/i['Path']),'Stale M30 kernel source '+i['Path']
    previous=json.loads(files['Assets/LinuxKernel/native-ipc.json'])
    assert previous['IpcNamespaces'] and previous['Notifications'][-1]=='SIGEV_THREAD through musl pthreads/netlink'
    assert not any('m30-ipc' in n or 'm30_ipc_test' in n for n in files),'Fixture packaged'
if __name__=='__main__':
    package=Path(sys.argv[1])
    with zipfile.ZipFile(package) as z:files={n:z.read(n) for n in z.namelist() if not n.endswith('/')}
    check(files);negative=[]
    broken=dict(files);del broken['Assets/LinuxKernel/ipc-namespaces.json'];negative.append(broken)
    for k,v in [('IpcNamespaces',False),('SigevThread',False),('CallbackRearm',False),('CookieBytes',0),('KernelObjectSha256','0'*64),('SharedMuslSha256','0'*64)]:
        broken=dict(files);m=json.loads(broken['Assets/LinuxKernel/ipc-namespaces.json']);m[k]=v;broken['Assets/LinuxKernel/ipc-namespaces.json']=json.dumps(m).encode();negative.append(broken)
    for field in ('Sources','KernelSources'):
        broken=dict(files);m=json.loads(broken['Assets/LinuxKernel/ipc-namespaces.json']);m[field][0]['Sha256']='0'*64;broken['Assets/LinuxKernel/ipc-namespaces.json']=json.dumps(m).encode();negative.append(broken)
    for broken in negative:
        try:check(broken)
        except (AssertionError,KeyError):pass
        else:raise AssertionError('Invalid M30 package accepted')
    result=dict(Milestone='M30',Passed=True,Package=str(package.resolve()),Sha256=digest(package),NegativeCases=len(negative),KernelNamespaceAndNetlinkProvenance=True,MuslPthreadCallbacks=True,ProfileAndDependencyClosure=True,PackageInstalled=False,CertificateImported=False,HardwareExecuted=False)
    (package.parent/'m30-package-validation.json').write_text(json.dumps(result,indent=2)+'\n')
    print('PASS: M30 IPC namespaces, pthread callbacks, kernel/musl provenance, M29 closure and nine rejection cases')
