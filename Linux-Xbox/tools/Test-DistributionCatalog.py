"""Scripted catalog selection, rejection, PTY console and disk persistence."""
import hashlib,json,os,shutil,subprocess,tempfile
from pathlib import Path
from distribution_catalog import FIELDS,HEADER,register,write_catalog

project=Path(__file__).resolve().parents[1];repo=project.parent
probe=repo/'MoCoLinux/.native-kernel/host/kernel_boot_probe.exe'
work=Path(tempfile.mkdtemp(prefix='distribution-',dir=project/'validation'))
catalog=project/'Assets/LinuxDistributions/catalog.tsv';assets=project/'Assets'
entries=[dict(zip(FIELDS,line.split('\t'),strict=True)) for line in catalog.read_text(encoding='utf-8').splitlines()[1:]]
tests=[]

def run(args,expected=0,label='check',software=False):
    env=os.environ.copy();env['MOCO_DIAGNOSTIC_LOG']=str(work/(label+'.runtime.jsonl'))
    if software:env['MOCO_FORCE_SOFTWARE_TLS']='1'
    result=subprocess.run([str(probe),*map(str,args)],capture_output=True,timeout=90,env=env)
    output=result.stdout.decode('utf-8','replace');(work/(label+'.log')).write_text(output,encoding='utf-8')
    assert result.returncode==expected,(label,result.returncode,output[-3000:],result.stderr)
    assert 'LKL HOST PANIC' not in output,label
    tests.append(label);return output

def check(cat,base,identity,mode,code=0,label='check'):
    text=run(['distribution-check',cat,base,identity,mode],code,label)
    assert 'LKL: booting' not in text and 'Kernel command line' not in text
    return text

for item in entries:
    for mode in ('console','graphical'):
        expected=0 if item['Console']=='1' else 4
        text=check(catalog,assets,item['Id'],mode,expected,item['Id']+'-'+mode)
        assert ('READY' if expected==0 else 'BLOCKED') in text
        if item['Id'] in ('coreplus','dsl'):assert 'i386' in text and item['Libc']=='glibc'

bad=work/'invalid.tsv'
for label,transform in (
 ('traversal',lambda e:e.update(Image='../root.img')),
 ('absolute',lambda e:e.update(Image='C:/root.img')),
 ('windows-traversal',lambda e:e.update(Image='.. /root.img')),
 ('windows-normalization',lambda e:e.update(Image='folder./root.img')),
 ('architecture',lambda e:e.update(Architecture='i386')),
 ('libc',lambda e:e.update(Libc='glibc')),
 ('bad-sha',lambda e:e.update(Sha256='0')),
 ('bad-home',lambda e:e.update(HomePolicy='replace')),
 ('shell-path',lambda e:e.update(Shell='/../bin/sh')),
 ('duplicate',None),
):
    e=dict(entries[0]);transform(e) if transform else None
    # Native parser must reject the entire catalog, before any disk is opened.
    values=HEADER+'\t'.join(e[k] for k in FIELDS)+'\n'
    if label=='duplicate':values+='\t'.join(e[k] for k in FIELDS)+'\n'
    bad.write_text(values,encoding='utf-8',newline='\n')
    check(bad,assets,'alpine','console',2,label)

e=dict(entries[0]);e['Sha256']='0'*64;write_catalog(bad,[e])
assert 'HASH_MISMATCH' in check(bad,assets,'alpine','console',5,'hash-mismatch')
check(catalog,assets,'absent','console',3,'missing-id')
check(catalog,assets,'alpine','invalid',2,'invalid-mode')

# A new prepared distribution entry requires no changes to the native UI.
seed=assets/'LinuxRootfs/LinuxRootfsSeed.img';local=work/'Distributions'
registered=register(seed,local,'native-test','Outra distribuicao preparada','private',r'C:\Program Files\7-Zip\7z.exe')
assert registered['HomePolicy']=='private'
check(local/'catalog.tsv',local,'native-test','console',label='additional-console')
check(local/'catalog.tsv',local,'native-test','graphical',label='additional-graphical')
try:register(seed,local,'native-test','Duplicada','private','')
except ValueError:tests.append('duplicate-registration')
else:raise AssertionError('Duplicate ID accepted')

for software in (False,True):
    root=work/('root-'+str(software)+'.img');home=work/('home-'+str(software)+'.img')
    shutil.copyfile(seed,root);shutil.copyfile(assets/'LinuxHomeSeed.img',home)
    for reopen in (False,True):
        commands=work/'console.txt'
        script='test -t 0 && test -t 1 || exit 11\n'
        if reopen:script+='test "$(cat /etc/catalog-persist)" = kept || exit 12\ntest "$(cat /home/catalog-persist)" = kept || exit 13\n'
        else:script+='echo kept > /etc/catalog-persist\necho kept > /home/catalog-persist\n'
        script+='printf "um\\ndois\\n" | wc -l\nuname -m\necho CONSOLE_PTY_OK\nexit 0\n'
        commands.write_text(script,encoding='utf-8')
        text=run(['rootfs-console',root,commands,home,'-'],label=f'pty-{software}-{reopen}',software=software)
        assert 'ROOTFS status=0; exit=0; root=0; unroot=0; home=0; home_unmount=0; flush=0;' in text,text[-4000:]
        assert 'CONSOLE_PTY_OK' in text and 'shell: encerrado; codigo=0' in text
    commands.write_text('exit 17\n');text=run(['rootfs-console',root,commands,home,'-'],17,f'exit-status-{software}',software)
    assert 'ROOTFS status=0; exit=17;' in text

result=dict(Passed=True,Checks=tests,Work=str(work),ProbeSha256=hashlib.sha256(probe.read_bytes()).hexdigest().upper(),
            OriginalCorePlusBooted=False,OriginalDslBooted=False,BlockedArchitectures=['i386'],MachineEmulation=False,
            PackageInstalled=False,HardwareExecuted=False)
(project/'validation/distribution-catalog-tests.json').write_text(json.dumps(result,indent=2)+'\n')
print('PASS:',len(tests),'catalog, compatibility, PTY, persistence and exit-status checks;',work)
