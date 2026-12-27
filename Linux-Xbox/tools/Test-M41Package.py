import hashlib,json,re,struct,sys,zipfile,xml.etree.ElementTree as ET
from pathlib import Path

repo=Path(__file__).resolve().parents[2]
def check(files):
    prefix='Assets/LinuxM41/';m=json.loads(files[prefix+'contract.json'])
    assert m['Schema']=='moco-m41-contract-v1' and m['Milestone']=='M41'
    for key in ('ExactFixtureOnly','Gs0ConditionalOnEffectiveNativeInstructions','Gs0TcbSelfAndCanary','PersistentCheckpointBeforeFault','CollectAfterNewOpening','IsolatedFromLinuxSession','RealSessionDesktop'):assert m[key] is True
    for key in ('MachineEmulation','DisksModified','LinuxI386Ready','GlibcTlsIntegrated','ExceptionRecoveryAssumed','AutomaticDangerousReplay','LegacyTestsVisible'):assert m[key] is False
    assert m['Report']=='m41-probe.json' and m['State']=='m41-probe.state' and m['Trace']=='m41-probe.trace'
    assert len(m['Sources'])==16
    for s in m['Sources']:assert hashlib.sha256((repo/s['Path']).read_bytes()).hexdigest().upper()==s['Sha256']
    data=files[prefix+'probe.elf'];fixture=json.loads(files[prefix+'fixture.json'])
    assert fixture['Sha256']==hashlib.sha256(data).hexdigest().upper() and fixture['Class']==1 and fixture['Machine']==3
    header=(repo/'MoCoLinux/src/colinux/os/uwp/user/programs/m41_probe_image.h').read_text().split('Image[]={',1)[1].split('};',1)[0]
    assert data==bytes(int(x,16) for x in re.findall('0x([0-9a-f]{2})',header))
    ph=struct.unpack_from('<I',data,28)[0];off=struct.unpack_from('<I',data,ph+4)[0];size=struct.unpack_from('<I',data,ph+16)[0]
    assert struct.unpack_from('<I',data,ph+24)[0]==5
    code=data[off:off+size];assert code.count(b'\x0f\x0b')==1 and b'\xcd\x80' not in code and b'\x0f\x05' not in code
    assert all(n in fixture['Symbols'] for n in ('m41_gs0','m41_fault','m41_ud2','m41_return'))
    assert len(files[prefix+'NOTICE.txt'])>100
    root=ET.parse(repo/'Linux-Xbox/DirectXPage.xaml').getroot();x='{http://schemas.microsoft.com/winfx/2006/xaml}Name'
    nodes={n.get(x):n for n in root.iter() if n.get(x)};parents={c:n for n in root.iter() for c in n}
    assert nodes['legacyTests'].get('Visibility')=='Collapsed' and nodes['swapChainPanel'].get('Grid.Row')=='1'
    for name in ('m7Button','acceptanceButton','lifecycleAcceptanceButton','elf32Button','kernelBootButton'):
        n=nodes[name]
        while n in parents and n is not nodes['legacyTests']:n=parents[n]
        assert n is nodes['legacyTests']
    return True

if __name__=='__main__':
    path=Path(sys.argv[1])
    with zipfile.ZipFile(path) as z:files={n:z.read(n) for n in z.namelist() if not n.endswith('/')}
    check(files);bad=[]
    for name in ('contract.json','fixture.json','probe.elf','NOTICE.txt'):
        f=dict(files);del f['Assets/LinuxM41/'+name];bad.append(f)
    for key in ('MachineEmulation','LinuxI386Ready','ExceptionRecoveryAssumed','AutomaticDangerousReplay','LegacyTestsVisible'):
        f=dict(files);m=json.loads(f['Assets/LinuxM41/contract.json']);m[key]=True;f['Assets/LinuxM41/contract.json']=json.dumps(m).encode();bad.append(f)
    f=dict(files);data=bytearray(f['Assets/LinuxM41/probe.elf']);data[4096]^=1;f['Assets/LinuxM41/probe.elf']=bytes(data);bad.append(f)
    for f in bad:
        try:check(f)
        except (AssertionError,KeyError):pass
        else:raise AssertionError('Invalid M41 package accepted')
    (path.parent/'m41-package-validation.json').write_text(json.dumps(dict(Passed=True,Milestone='M41',NegativeCases=len(bad),Sha256=hashlib.sha256(path.read_bytes()).hexdigest().upper(),ExceptionRecoveryAssumed=False,PackageInstalled=False,HardwareExecuted=False),indent=2)+'\n')
    print('PASS: native M41 fixture, persistent isolation contract, session-first UI and ten rejection cases')
