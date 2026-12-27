import hashlib,json,re,struct,sys,zipfile
from pathlib import Path

repo=Path(__file__).resolve().parents[2]

def check(files):
    prefix='Assets/LinuxElf32/'
    m=json.loads(files[prefix+'contract.json'])
    assert m['Schema']=='moco-elf32-probe-contract-v1' and m['Milestone']=='M40' and m['Workers']==2
    for key in ('ExactFixtureOnly','NativeArithmetic','NativeGsOffsetCanary','LowAddressRegions','WriteXorExecute','ExistingNativeRegionAndUnwindRouter'):assert m[key] is True
    for key in ('GsBaseModified','LinuxI386Ready','LinuxGsTcbConfigured','I386ExceptionRecoveryValidated','MachineEmulation','KernelBooted','DisksModified'):assert m[key] is False
    assert m['FaultInjectionMode']=='x64-only' and m['Report']=='elf32-probe.json'
    assert len(m['Sources'])==14
    for s in m['Sources']:assert hashlib.sha256((repo/s['Path']).read_bytes()).hexdigest().upper()==s['Sha256']
    fixture=json.loads(files[prefix+'fixture.json']);elf=files[prefix+'probe.elf']
    assert fixture['Class']==1 and fixture['Machine']==3 and fixture['Bytes']==len(elf)
    assert fixture['Sha256']==hashlib.sha256(elf).hexdigest().upper()
    assert elf[:7]==b'\x7fELF\1\1\1' and struct.unpack_from('<H',elf,18)[0]==3
    header=(repo/'MoCoLinux/src/colinux/os/uwp/user/programs/elf32_probe_image.h').read_text()
    array=header.split('Image[]={',1)[1].split('};',1)[0]
    assert elf==bytes(int(x,16) for x in re.findall('0x([0-9a-f]{2})',array))
    ph=struct.unpack_from('<I',elf,28)[0];offset,vaddr,_,size=struct.unpack_from('<IIII',elf,ph+4)
    assert vaddr==4096 and struct.unpack_from('<I',elf,ph+24)[0]==5
    code=elf[offset:offset+size]
    for forbidden in (b'\xcd\x80',b'\x0f\x05',b'\x0f\x0b'):assert forbidden not in code
    assert 'probe32_fault' not in fixture['Symbols']
    assert len(files[prefix+'NOTICE.txt'])>100
    return True

if __name__=='__main__':
    path=Path(sys.argv[1])
    with zipfile.ZipFile(path) as z:files={n:z.read(n) for n in z.namelist() if not n.endswith('/')}
    check(files);negatives=[]
    for name in ('probe.elf','fixture.json','contract.json','NOTICE.txt'):
        b=dict(files);del b['Assets/LinuxElf32/'+name];negatives.append(b)
    for key in ('MachineEmulation','LinuxI386Ready','GsBaseModified','I386ExceptionRecoveryValidated'):
        b=dict(files);m=json.loads(b['Assets/LinuxElf32/contract.json']);m[key]=True;b['Assets/LinuxElf32/contract.json']=json.dumps(m).encode();negatives.append(b)
    b=dict(files);elf=bytearray(b['Assets/LinuxElf32/probe.elf']);elf[4096]^=1;b['Assets/LinuxElf32/probe.elf']=bytes(elf);negatives.append(b)
    b=dict(files);m=json.loads(b['Assets/LinuxElf32/contract.json']);m['Sources'][0]['Sha256']='0'*64;b['Assets/LinuxElf32/contract.json']=json.dumps(m).encode();negatives.append(b)
    for b in negatives:
        try:check(b)
        except (AssertionError,KeyError):pass
        else:raise AssertionError('Invalid native ELF32 probe package accepted')
    result=dict(Passed=True,Milestone='M40',NegativeCases=len(negatives),Sha256=hashlib.sha256(path.read_bytes()).hexdigest().upper(),LinuxI386Ready=False,I386ExceptionRecoveryValidated=False,PackageInstalled=False,HardwareExecuted=False)
    (path.parent/'elf32-probe-package-validation.json').write_text(json.dumps(result,indent=2)+'\n')
    print('PASS: exact ELF32 fixture, native source provenance, bounded GS diagnostic and ten package rejection cases')
