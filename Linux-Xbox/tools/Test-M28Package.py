# SPDX-License-Identifier: GPL-2.0-or-later
import hashlib, importlib.util, json, sys, zipfile
from pathlib import Path
root=Path(__file__).resolve().parents[2]
spec=importlib.util.spec_from_file_location('m27',Path(__file__).with_name('Test-M27Package.py'))
base=importlib.util.module_from_spec(spec);spec.loader.exec_module(base)

def check(files):
    base.check(files)
    m=json.loads(files['Assets/LinuxKernel/native-signals.json'])
    assert m['Schema']=='moco-native-signals-v1' and m['Milestone']=='M28'
    assert all(m[k] for k in ('SA_SIGINFO','Sigaltstack','SS_AUTODISARM','RealtimeSignals'))
    assert m['SignalRange']==[1,64] and m['RealtimeRange']==[32,64] and m['MuslRealtimeRange']==[34,64]
    assert (m['QueueLimitPerProcess'],m['HandlerDepthLimit'],m['MinimumAltStackBytes'],m['MinimumPublishedAuxv'])==(256,16,16384,51)
    assert (m['SiginfoBytes'],m['StackAbiBytes'],m['UcontextBytes'],m['FpstateBytes'])==(128,24,936,512)
    assert {'rt_sigreturn','sigaltstack','rt_sigtimedwait','rt_sigqueueinfo','rt_tgsigqueueinfo'}<=set(m['Syscalls'])
    expected={'native_signal_abi.h','native_signal_context.h','native_process_state.h','native_elf.cpp','native_entry_x64.asm','native_mappings.h','kernel_syscalls.cpp','kernel_notifications.h'}
    assert {Path(i['Path']).name for i in m['Sources']}==expected
    for i in m['Sources']:
        assert i['Sha256']==hashlib.sha256((root/i['Path']).read_bytes()).hexdigest().upper(),'Stale M28 source '+i['Path']
    assert json.loads(files['Assets/LinuxKernel/busybox-terminal.json'])['RealtimeSignals']
    assert not any('m28-signals' in n or 'm28_signal_test' in n for n in files),'Test fixture packaged'

if __name__=='__main__':
    package=Path(sys.argv[1])
    with zipfile.ZipFile(package) as z:files={n:z.read(n) for n in z.namelist() if not n.endswith('/')}
    check(files);negatives=[]
    broken=dict(files);del broken['Assets/LinuxKernel/native-signals.json'];negatives.append(broken)
    for k,v in [('SA_SIGINFO',False),('Sigaltstack',False),('SS_AUTODISARM',False),('RealtimeSignals',False),('QueueLimitPerProcess',0),('UcontextBytes',0),('MinimumAltStackBytes',2048)]:
        broken=dict(files);m=json.loads(broken['Assets/LinuxKernel/native-signals.json']);m[k]=v;broken['Assets/LinuxKernel/native-signals.json']=json.dumps(m).encode();negatives.append(broken)
    broken=dict(files);m=json.loads(broken['Assets/LinuxKernel/native-signals.json']);m['Sources'][0]['Sha256']='0'*64;broken['Assets/LinuxKernel/native-signals.json']=json.dumps(m).encode();negatives.append(broken)
    for broken in negatives:
        try:check(broken)
        except (AssertionError,KeyError):pass
        else:raise AssertionError('Invalid M28 payload accepted')
    result=dict(Milestone='M28',Passed=True,Package=str(package.resolve()),Sha256=hashlib.sha256(package.read_bytes()).hexdigest().upper(),NegativeCases=len(negatives),NativeSignalsProvenance=True,ProfileAndDependencyClosure=True,PackageInstalled=False,CertificateImported=False,HardwareExecuted=False)
    (package.parent/'m28-package-validation.json').write_text(json.dumps(result,indent=2)+'\n')
    print('PASS: M28 native signals, M27 dependency closure and nine rejection cases')
