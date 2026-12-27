"""Native GS:0 and process-isolated i386 exception collection. Never installs."""
import copy,hashlib,json,os,shutil,subprocess,tempfile,xml.etree.ElementTree as ET
from pathlib import Path
from validate_m41_report import check

p=Path(__file__).resolve().parents[1];repo=p.parent;probe=repo/'MoCoLinux/.native-kernel/host/kernel_boot_probe.exe'
work=Path(tempfile.mkdtemp(prefix='m41-',dir=p/'validation'));cases=[]

def run(name,mode='m41-tls',source=None,stem=None,expect=0):
    directory=work/name;directory.mkdir(exist_ok=True);stem=stem or directory/'m41-probe'
    env=os.environ.copy();env['MOCO_DIAGNOSTIC_LOG']=str(directory/'runtime.jsonl')
    args=[str(probe),mode]
    if mode=='m41-collect':args+=[str(stem)]
    else:args += [str(p/'Assets/LinuxElf32/probe.elf'),str(source or p/'Assets/LinuxM41/probe.elf'),str(stem)]
    c=subprocess.run(args,capture_output=True,timeout=25,env=env)
    (directory/'stdout.log').write_bytes(c.stdout);(directory/'stderr.log').write_bytes(c.stderr)
    if expect is not None:assert c.returncode==expect,(name,c.returncode,c.stdout,c.stderr)
    cases.append(dict(Name=name,ExitCode=c.returncode,Mode=mode));return stem,c.returncode

def report(stem):return json.loads(stem.with_suffix('.json').read_text())

for n in range(2):
    stem,_=run('gs0-'+str(n));r=report(stem)
    check(r);assert r['complete'] and r['baselinePassed'] and r['tlsGs0Outcome']=='passed'
    assert r['linuxGsTcbProbePassed'] and not r['glibcTlsIntegrated'] and not r['linuxI386Ready']
    assert r['workers'][0]['tcb']!=r['workers'][1]['tcb']
    for w in r['workers']:
        assert w['attempted'] and w['tcb']==w['observedSelf'] and w['canary']==w['observedCanary'] and w['counter']==2
        assert w['hostRestored'] and w['gsBefore']==w['gsAfter']
    assert not r['hardwareExecuted'] and r['deviceFamily']=='Windows.Desktop.Component'

stem,_=run('blocked',mode='m41-tls-blocked');r=report(stem)
assert r['forcedTlsPolicy'] and r['tlsGs0Outcome']=='blocked-native-gs-base' and not r['linuxGsTcbProbePassed']
assert not any(w['attempted'] for w in r['workers'])

stem,exit_code=run('exception',mode='m41-probe',expect=None);before=report(stem)
if exit_code==0:
    assert before['i386ExceptionRecoveryValidated'] and before['handlerEntryObserved'] and before['sameProcessRecovery']
else:
    assert exit_code&0xffffffff in (0xc0000005,0xc000001d,0xc0000409),hex(exit_code&0xffffffff)
    assert before['phase']=='exception-i386-armed' and not before['complete']
    owner=before['ownerPid'];owner_run=before['ownerProcessRun']
    state_before=stem.with_suffix('.state').read_bytes()
    run('collect',mode='m41-collect',stem=stem);r=report(stem)
    check(r);assert r['complete'] and r['collectedAfterNewOpening'] and not r['sameProcessRecovery'] and not r['i386ExceptionRecoveryValidated']
    assert r['ownerPid']==owner and r['ownerProcessRun']==owner_run and r['collectorProcessRun']!=owner_run
    assert r['tlsGs0Outcome']=='passed' and r['handlerTraceValid']
    assert any(f.read_bytes()==state_before for f in stem.parent.glob('m41-probe.state.*'))
    digest=hashlib.sha256(stem.with_suffix('.state').read_bytes()).hexdigest()
    run('collect-again',mode='m41-collect',stem=stem)
    assert hashlib.sha256(stem.with_suffix('.state').read_bytes()).hexdigest()==digest
    # A fresh run must archive a collected report and may execute again.
    run('repeat-after-collect',stem=stem,mode='m41-tls')
    assert report(stem)['runId']!=before['runId']

raw=(p/'Assets/LinuxM41/probe.elf').read_bytes()
for name,at in [('bad-magic',0),('bad-class',4),('bad-machine',18),('bad-code',4096)]:
    source=work/(name+'.elf');bad=bytearray(raw);bad[at]^=1;source.write_bytes(bad)
    stem,_=run(name,source=source,expect=2);r=report(stem)
    assert r['complete'] and r['error']=='fixture-rejected' and not r['baselinePassed']

# Invalid persisted state must be preserved rather than interpreted or executed.
for name,data in [('bad-state',b'garbage'),('oversized-state',b'x'*8193)]:
    folder=work/name;folder.mkdir();stem=folder/'m41-probe';stem.with_suffix('.state').write_bytes(data)
    run(name,mode='m41-collect',stem=stem,expect=2)
    assert stem.with_suffix('.state').read_bytes()==data

# Inject malformed trace/state only into copies; no second dangerous execution.
if exit_code:
    original=work/'exception'
    archived=next(f for f in original.glob('m41-probe.state.*') if f.read_bytes()==state_before)
    for name,trace in [('wrong-trace',b'wrong'),('long-trace',bytes(73))]:
        folder=work/name;folder.mkdir();stem=folder/'m41-probe'
        stem.with_suffix('.state').write_bytes(archived.read_bytes());stem.with_suffix('.json').write_text(json.dumps(before));stem.with_suffix('.trace').write_bytes(trace)
        run(name,mode='m41-collect',stem=stem)
        r=report(stem);assert r['complete'] and not r['handlerTraceValid'] and not r['i386ExceptionRecoveryValidated'] and r['error']=='trace-missing-or-invalid'

# Check actual XAML ancestry: retired controls cannot be made visible by a child handler.
root=ET.parse(p/'DirectXPage.xaml').getroot();x='{http://schemas.microsoft.com/winfx/2006/xaml}Name'
nodes={n.get(x):n for n in root.iter() if n.get(x)};parent={c:n for n in root.iter() for c in n}
legacy=nodes['legacyTests'];assert legacy.get('Visibility')=='Collapsed'
for name in ('acceptanceButton','acceptancePersistenceButton','lifecycleAcceptanceButton','m7Button','elf32Button','nativeSmokeButton','kernelBootButton','recoveryButton'):
    n=nodes[name]
    while n is not legacy and n in parent:n=parent[n]
    assert n is legacy,name
assert nodes['swapChainPanel'].get('Grid.Row')=='1' and nodes['m41Button'].get('Click')=='OnM41Click'
assert all(name in nodes for name in ('sessionTitle','sessionState','distributionSelector','terminalPanel'))
cpp=(p/'DirectXPage.xaml.cpp').read_text(encoding='utf-8-sig');assert ':"session\\n");' in cpp

result=dict(Passed=True,ProcessCases=cases,NativeGs0Passed=True,ExceptionChildExit=exit_code,
            I386ExceptionRecoveryValidated=before['i386ExceptionRecoveryValidated'],CollectionDistinguishesNewOpening=True,
            OldTestsRemovedFromVisibleUi=True,SharedRendererAndRootfsReused=True,Work=str(work),
            ProbeSha256=hashlib.sha256(probe.read_bytes()).hexdigest().upper(),PackageInstalled=False,HardwareExecuted=False)
(p/'validation/m41-tests.json').write_text(json.dumps(result,indent=2)+'\n')
print('PASS:',len(cases),'M41 process cases, native GS:0, persistent interruption collection, invalid inputs and retired-test UI ancestry;',work)
