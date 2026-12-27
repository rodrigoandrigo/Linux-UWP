# SPDX-License-Identifier: GPL-2.0-or-later
import hashlib,importlib.util,json,sys,zipfile
from pathlib import Path
root=Path(__file__).resolve().parents[2]
spec=importlib.util.spec_from_file_location('m26',Path(__file__).with_name('Test-M26Package.py'))
base=importlib.util.module_from_spec(spec);spec.loader.exec_module(base)
def check(files):
    base.check(files)
    m=json.loads(files['Assets/LinuxKernel/native-accounting.json'])
    assert m['Schema']=='moco-native-accounting-v1' and m['Milestone']=='M27'
    assert m['NativeTablesAuthoritative'] and m['Maps'] and m['Wait4Rusage'] and m['Times']
    assert m['Descriptors']==['fd','fdinfo','cwd','root']
    assert m['Getrusage']==['RUSAGE_SELF','RUSAGE_THREAD','RUSAGE_CHILDREN']
    assert m['RusageAbiBytes']==144 and m['ClockTicks']==100
    for item in m['Sources']:
        assert item['Sha256']==hashlib.sha256((root/item['Path']).read_bytes()).hexdigest().upper(),'Stale M27 source '+item['Path']
    kernel=root/'MoCoLinux/.native-kernel'
    assert m['KernelObjectSha256']==hashlib.sha256((kernel/'build-lkl-native/lkl-msvc.obj').read_bytes()).hexdigest().upper()
    assert m['KernelDispatcherSha256']==hashlib.sha256((kernel/'lkl-source/arch/lkl/kernel/syscalls.c').read_bytes()).hexdigest().upper()
    assert json.loads(files['Assets/LinuxKernel/busybox-terminal.json'])['WaitRusage']
    assert not any('m27-native' in n or 'm27_native_test' in n for n in files),'Test fixture packaged'
if __name__=='__main__':
    package=Path(sys.argv[1])
    with zipfile.ZipFile(package) as z:files={n:z.read(n) for n in z.namelist() if not n.endswith('/')}
    check(files);cases=[]
    broken=dict(files);del broken['Assets/LinuxKernel/native-accounting.json'];cases.append(broken)
    for key,value in [('Maps',False),('Wait4Rusage',False),('NativeTablesAuthoritative',False),('RusageAbiBytes',272)]:
        broken=dict(files);m=json.loads(broken['Assets/LinuxKernel/native-accounting.json']);m[key]=value;broken['Assets/LinuxKernel/native-accounting.json']=json.dumps(m).encode();cases.append(broken)
    for key in ('KernelObjectSha256','KernelDispatcherSha256'):
        broken=dict(files);m=json.loads(broken['Assets/LinuxKernel/native-accounting.json']);m[key]='0'*64;broken['Assets/LinuxKernel/native-accounting.json']=json.dumps(m).encode();cases.append(broken)
    broken=dict(files);m=json.loads(broken['Assets/LinuxKernel/native-accounting.json']);m['Sources'][0]['Sha256']='0'*64;broken['Assets/LinuxKernel/native-accounting.json']=json.dumps(m).encode();cases.append(broken)
    for broken in cases:
        try:check(broken)
        except (AssertionError,KeyError):pass
        else:raise AssertionError('Invalid M27 package accepted')
    result=dict(Milestone='M27',Passed=True,Package=str(package.resolve()),Sha256=hashlib.sha256(package.read_bytes()).hexdigest().upper(),NegativeCases=len(cases),KernelVfsProvenance=True,DescriptorMapsAccounting=True,ProfileAndDependencyClosure=True,PackageInstalled=False,CertificateImported=False,HardwareExecuted=False)
    (package.parent/'m27-package-validation.json').write_text(json.dumps(result,indent=2)+'\n')
    print('PASS: M27 descriptors/maps/accounting, kernel/VFS provenance, complete M26 closure and eight rejection cases')
