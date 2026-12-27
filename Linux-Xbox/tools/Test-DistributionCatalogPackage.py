import hashlib,json,sys,zipfile
from pathlib import Path
from distribution_catalog import FIELDS,HEADER

repo=Path(__file__).resolve().parents[2]

def check(files):
    prefix='Assets/LinuxDistributions/'
    meta=json.loads(files[prefix+'catalog.json'])
    assert meta['Schema']=='moco-distribution-catalog-v1' and meta['Milestone']=='M39'
    for key in ('I386Backend','GlibcIntegration','OriginalX11Desktop','MachineEmulation'):assert meta[key] is False
    for key in ('ConsolePty','AppWayland','PerDistributionRoot'):assert meta[key] is True
    assert len(meta['Sources'])==13
    for s in meta['Sources']:assert hashlib.sha256((repo/s['Path']).read_bytes()).hexdigest().upper()==s['Sha256']
    catalog=files[prefix+'catalog.tsv'].decode('utf-8');assert catalog.startswith(HEADER)
    entries=[dict(zip(FIELDS,line.split('\t'),strict=True)) for line in catalog[len(HEADER):].splitlines()]
    assert {e['Id'] for e in entries}=={'alpine','coreplus','dsl'}
    for e in entries:
        if e['Id']=='alpine':
            assert e['Architecture']=='x86_64' and e['Libc']=='musl' and e['Format']=='minix'
            assert e['Console']==e['AppWayland']=='1'
            assert hashlib.sha256(files['Assets/'+e['Image']]).hexdigest().upper()==e['Sha256']
        else:
            assert e['Architecture']=='i386' and e['Libc']=='glibc' and e['Format']=='live-iso'
            assert e['Console']==e['AppWayland']=='0' and not e['Image']
            report=json.loads(files[prefix+e['Id']+'.inspection.json'])
            assert report['CanStart'] is False and report['SourceSha256']==e['Sha256']
            assert report['OriginalGraphics']=='X11' and report['OriginalDesktopSupported'] is False
            assert all(s['Class']==1 and s['Machine']==3 for s in report['Executables'])
    assert not any(n.lower().endswith('.iso') for n in files)
    return entries

if __name__=='__main__':
    path=Path(sys.argv[1])
    with zipfile.ZipFile(path) as z:files={n:z.read(n) for n in z.namelist() if not n.endswith('/')}
    entries=check(files);negatives=[]
    for key in ('catalog.tsv','catalog.json','coreplus.inspection.json','dsl.inspection.json'):
        broken=dict(files);del broken['Assets/LinuxDistributions/'+key];negatives.append(broken)
    for key in ('I386Backend','GlibcIntegration','OriginalX11Desktop','MachineEmulation'):
        broken=dict(files);meta=json.loads(broken['Assets/LinuxDistributions/catalog.json']);meta[key]=True
        broken['Assets/LinuxDistributions/catalog.json']=json.dumps(meta).encode();negatives.append(broken)
    broken=dict(files);broken['Assets/LinuxDistributions/catalog.tsv']=broken['Assets/LinuxDistributions/catalog.tsv'].replace(b'live-iso\ti386',b'live-iso\tx86_64');negatives.append(broken)
    for broken in negatives:
        try:check(broken)
        except (AssertionError,KeyError):pass
        else:raise AssertionError('Invalid catalog package accepted')
    result=dict(Passed=True,Milestone='M39',NegativeCases=len(negatives),Entries=entries,
                Sha256=hashlib.sha256(path.read_bytes()).hexdigest().upper(),PackageInstalled=False,HardwareExecuted=False)
    (path.parent/'distribution-catalog-package-validation.json').write_text(json.dumps(result,indent=2)+'\n')
    print('PASS: catalog, current sources, native image hash and explicit i386/glibc/X11 blockers;',len(negatives),'negative cases')
