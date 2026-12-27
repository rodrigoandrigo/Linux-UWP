"""Child-process watchdog, native GS canaries and rejection tests. No install."""
import copy,hashlib,json,os,subprocess,tempfile
from pathlib import Path
from validate_elf32_report import check

p=Path(__file__).resolve().parents[1];repo=p.parent
probe=repo/'MoCoLinux/.native-kernel/host/kernel_boot_probe.exe'
fixture=p/'Assets/LinuxElf32/probe.elf';work=Path(tempfile.mkdtemp(prefix='elf32-',dir=p/'validation'))
results=[]

def run(name,source=fixture,mode='elf32-probe',software=False,code=0):
    env=os.environ.copy();env['MOCO_DIAGNOSTIC_LOG']=str(work/(name+'.runtime.jsonl'))
    if software:env['MOCO_FORCE_SOFTWARE_TLS']='1'
    report=work/(name+'.json');report.write_text('{"stale":true}')
    c=subprocess.run([str(probe),mode,str(source),str(report)],capture_output=True,timeout=20,env=env)
    (work/(name+'.stdout')).write_bytes(c.stdout);(work/(name+'.stderr')).write_bytes(c.stderr)
    assert c.returncode==code,(name,c.returncode,c.stdout,c.stderr)
    r=json.loads(report.read_text());assert r['complete'] and 'stale' not in r
    assert not r['hardwareExecuted'] and not r['linuxI386Ready'] and not r['machineEmulation']
    results.append(name);return r

for n in range(4):
    r=run('native-'+str(n),software=n>=2);check(r,require_native=True)
    log=(work/('native-'+str(n)+'.runtime.jsonl')).read_text()
    assert 'kernel boot' in log and 'Linux version' not in log # explicit no-boot marker
    records=[json.loads(line) for line in log.splitlines()];assert len(records)>=16 and all(x['channel']=='elf32' for x in records)
baseline=copy.deepcopy(r)
r=run('inspect',mode='elf32-inspect');check(r);assert not r['attempted'] and not r['arithmeticSupported'] and not r['hostGsTlsSupported']

raw=fixture.read_bytes()
for name,at in [('magic',0),('class',4),('machine',18),('entry',24),('phoff',28),('phflags',76),('instruction',4096)]:
    bad=bytearray(raw);bad[at]^=1;source=work/(name+'.elf');source.write_bytes(bad)
    r=run(name,source,code=2);assert not r['assetsLoaded'] and not r['attempted'] and not r['collectionPassed']
for name,bad in [('truncated',raw[:40]),('appended',raw+b'\0')]:
    source=work/(name+'.elf');source.write_bytes(bad);r=run(name,source,code=2);assert not r['attempted']
r=run('missing',work/'missing.elf',code=2);assert not r['attempted']
unwritable=work/'absent-directory/report.json'
c=subprocess.run([str(probe),'elf32-probe',str(fixture),str(unwritable)],capture_output=True,timeout=20)
assert c.returncode==3 and not unwritable.exists();results.append('unwritable-report-no-execution')

rejected=[]
mutations=[('machineEmulation',True),('linuxI386Ready',True),('linuxGsTcbConfigured',True),('i386ExceptionRecoveryValidated',True),('complete',False),('hardwareExecuted',True)]
for key,value in mutations:
    bad=copy.deepcopy(baseline);bad[key]=value
    try:check(bad,require_native=True)
    except AssertionError:rejected.append(key)
    else:raise AssertionError('Invalid evidence accepted: '+key)
for key in ('tlsCanary','tlsCounter','tlsOffset'):
    bad=copy.deepcopy(baseline);bad['workers'][0]['phases'][2][key]^=1
    try:check(bad,require_native=True)
    except AssertionError:rejected.append(key)
    else:raise AssertionError('Invalid TLS evidence accepted: '+key)
try:check(baseline,require_xbox=True)
except AssertionError:rejected.append('pc-is-not-xbox')
else:raise AssertionError('Desktop evidence accepted as Xbox')

result=dict(Passed=True,ProcessCases=results,ReportNegativeCases=rejected,NativeArithmetic=True,NativeGsCanaries=True,
            LinuxI386Ready=False,I386ExceptionRecoveryValidated=False,ProbeSha256=hashlib.sha256(probe.read_bytes()).hexdigest().upper(),
            Work=str(work),PackageInstalled=False,HardwareExecuted=False)
(p/'validation/elf32-tests.json').write_text(json.dumps(result,indent=2)+'\n')
print('PASS:',len(results),'process cases,',len(rejected),'report rejection cases; native ELF32/GS canaries; no installation;',work)
