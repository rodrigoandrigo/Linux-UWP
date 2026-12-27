# SPDX-License-Identifier: GPL-2.0-or-later
import hashlib,importlib.util,json,sys,zipfile
from pathlib import Path
root=Path(__file__).resolve().parents[2]
spec=importlib.util.spec_from_file_location('busybox_package',Path(__file__).with_name('Test-M25Package.py'))
base=importlib.util.module_from_spec(spec);spec.loader.exec_module(base)
def check(files):
    base.check(files)
    m=json.loads(files['Assets/LinuxKernel/native-proc.json'])
    assert m['Milestone']=='M26' and m['Mount']=='/proc'
    assert m['NativePidsOnly'] and m['ReadOnly'] and m['ThreadDirectories']
    assert m['Authority']=='RunScheduled NativeTask table' and m['Transport']=='existing ExternalFuse'
    assert m['ClockTicks']==100 and m['LogicalCpus']==1 and m['TaskLimit']==64
    assert m['States']==['R','S','T','Z']
    for item in m['Sources']:
        assert item['Sha256']==hashlib.sha256((root/item['Path']).read_bytes()).hexdigest().upper(),'Stale M26 source '+item['Path']
    names=json.loads(files['Assets/LinuxUserspace/busybox.applets.json'])
    assert {'ps','top'}<=set(names) and len(names)==47
    config=files['Assets/LinuxUserspace/busybox.config']
    for option in ('DESKTOP','PS','TOP','FEATURE_SHOW_THREADS','FEATURE_TOP_INTERACTIVE','FEATURE_TOP_CPU_USAGE_PERCENTAGE'):
        assert ('CONFIG_'+option+'=y').encode() in config
    assert not any('m26-proc.elf' in name or 'm26_proc_test' in name for name in files),'Test fixture packaged'
if __name__=='__main__':
    package=Path(sys.argv[1])
    with zipfile.ZipFile(package) as z:files={n:z.read(n) for n in z.namelist() if not n.endswith('/')}
    check(files)
    negatives=[]
    broken=dict(files);del broken['Assets/LinuxKernel/native-proc.json'];negatives.append(broken)
    for key,value in [('NativePidsOnly',False),('ReadOnly',False),('ClockTicks',1000)]:
        broken=dict(files);m=json.loads(broken['Assets/LinuxKernel/native-proc.json']);m[key]=value;broken['Assets/LinuxKernel/native-proc.json']=json.dumps(m).encode();negatives.append(broken)
    broken=dict(files);m=json.loads(broken['Assets/LinuxKernel/native-proc.json']);m['Sources'][0]['Sha256']='0'*64;broken['Assets/LinuxKernel/native-proc.json']=json.dumps(m).encode();negatives.append(broken)
    broken=dict(files);broken['Assets/LinuxUserspace/busybox.config']+=b'corrupt';negatives.append(broken)
    for broken in negatives:
        try:check(broken)
        except (KeyError,AssertionError):pass
        else:raise AssertionError('Invalid M26 payload accepted')
    result=dict(Milestone='M26',Passed=True,Package=str(package.resolve()),Sha256=hashlib.sha256(package.read_bytes()).hexdigest().upper(),AppletCount=47,NegativeCases=len(negatives),NativeProcProvenance=True,ProfileAndDependencyClosure=True,PackageInstalled=False,CertificateImported=False,HardwareExecuted=False)
    (package.parent/'m26-package-validation.json').write_text(json.dumps(result,indent=2)+'\n')
    print('PASS: M26 native /proc provenance, ps/top, complete M25/Foot closure and six rejection cases')
