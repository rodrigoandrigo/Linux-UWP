# SPDX-License-Identifier: GPL-2.0-or-later
import hashlib,json,sys,zipfile
from pathlib import Path
import importlib.util
spec=importlib.util.spec_from_file_location('foot_package',Path(__file__).with_name('Test-M24Package.py'))
foot=importlib.util.module_from_spec(spec);spec.loader.exec_module(foot)
root=Path(__file__).resolve().parents[2]
def check(files):
    base='Assets/LinuxUserspace/'
    build=json.loads(files[base+'build.json']);names=json.loads(files[base+'busybox.applets.json'])
    assert build['Milestone'] in ('M25','M26') and build['Version']=='1.37.0'
    assert build['AppletCount']==len(names)==len(set(names)) and len(names)>=45
    required='ash sh cat cp mv rm mkdir rmdir chmod touch ln readlink find grep sed awk sort cut tr tail tee sleep env xargs tar gzip gunzip'.split()
    assert set(required)<=set(names)
    assert build['ElfSha256']==hashlib.sha256(files[base+'busybox.elf']).hexdigest().upper()
    assert build['ConfigurationSha256']==hashlib.sha256(files[base+'busybox.config']).hexdigest().upper()
    config=(root/('MoCoLinux/src/colinux/os/uwp/user/programs/busybox_'+build['Milestone'].lower()+'.config')).read_bytes()
    assert build['InputConfigurationSha256']==hashlib.sha256(config).hexdigest().upper()
    for option in ('ASH_JOB_CONTROL','FEATURE_EDITING','FEATURE_TAB_COMPLETION','FEATURE_EDITING_SAVEHISTORY','FLOAT_DURATION'):
        assert ('CONFIG_'+option+'=y').encode() in files[base+'busybox.config']
    metadata=json.loads(files['Assets/LinuxKernel/busybox-terminal.json'])
    assert metadata['Milestone']=='M25' and metadata['ProfiledAliases'] and metadata['AppletCount']==len(names)
    assert metadata['WaitOptions']==['WNOHANG','WUNTRACED','WCONTINUED']
    assert metadata['ShebangMaxDepth']==4 and metadata['ShebangHeaderBytes']==256
    for item in metadata['Sources']:
        assert item['Sha256']==hashlib.sha256((root/item['Path']).read_bytes()).hexdigest().upper(),'Stale runtime source: '+item['Path']
    for item in metadata['KernelTtySources']:
        assert item['Sha256']==hashlib.sha256((root/'MoCoLinux/.native-kernel/lkl-source'/item['Path']).read_bytes()).hexdigest().upper()
    assert metadata['KernelObjectSha256']==hashlib.sha256((root/'MoCoLinux/.native-kernel/build-lkl-native/lkl-msvc.obj').read_bytes()).hexdigest().upper()
    foot.check(files)
if __name__=='__main__':
    package=Path(sys.argv[1])
    with zipfile.ZipFile(package) as z:files={n:z.read(n) for n in z.namelist() if not n.endswith('/')}
    check(files)
    cases=[]
    for name in ('Assets/LinuxUserspace/busybox.elf.moco','Assets/LinuxKernel/busybox-terminal.json'):
        broken=dict(files);del broken[name];cases.append(broken)
    broken=dict(files);broken['Assets/LinuxUserspace/busybox.config']+=b'corrupt';cases.append(broken)
    broken=dict(files);m=json.loads(broken['Assets/LinuxUserspace/build.json']);m['AppletCount']=12;broken['Assets/LinuxUserspace/build.json']=json.dumps(m).encode();cases.append(broken)
    broken=dict(files);m=json.loads(broken['Assets/LinuxKernel/busybox-terminal.json']);m['Sources'][0]['Sha256']='0'*64;broken['Assets/LinuxKernel/busybox-terminal.json']=json.dumps(m).encode();cases.append(broken)
    for broken in cases:
        try:check(broken)
        except (AssertionError,KeyError):pass
        else:raise AssertionError('Invalid M25 payload accepted')
    report={'Milestone':'M25','Passed':True,'Package':str(package.resolve()),'Sha256':hashlib.sha256(package.read_bytes()).hexdigest().upper(),'AppletCount':len(json.loads(files['Assets/LinuxUserspace/busybox.applets.json'])),'KernelTtyProvenance':True,'ProfileAndDependencyClosure':True,'NegativeCases':len(cases),'PackageInstalled':False,'CertificateImported':False,'HardwareExecuted':False}
    (package.parent/'m25-package-validation.json').write_text(json.dumps(report,indent=2)+'\n')
    print('PASS: M25 BusyBox configuration, applets/profiles, kernel TTY provenance, PE/ELF closure and five rejection cases')
