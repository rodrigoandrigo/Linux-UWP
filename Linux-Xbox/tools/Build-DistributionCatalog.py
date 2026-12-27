"""Rebuild the packaged catalog from the prepared seed and optional live ISOs."""
import argparse,json
from pathlib import Path
from inspect_distribution import inspect
from distribution_catalog import entry,write_catalog

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--iso',nargs=3,action='append',default=[],metavar=('ID','NAME','PATH'))
    p.add_argument('--sevenzip',default=r'C:\Program Files\7-Zip\7z.exe')
    a=p.parse_args();project=Path(__file__).resolve().parents[1];out=project/'Assets/LinuxDistributions'
    seed=inspect(project/'Assets/LinuxRootfs/LinuxRootfsSeed.img',a.sevenzip)
    if not seed['CanStart']:raise ValueError('Packaged native rootfs is not ready')
    items=[entry(seed,'alpine','Alpine 3.25.1 (nativo)','LinuxRootfs/LinuxRootfsSeed.img','shared')]
    # An absent ISO keeps its prior fingerprint report, not an invented capability.
    reports={f.stem:json.loads(f.read_text()) for f in out.glob('*.inspection.json')}
    reports={key.removesuffix('.inspection'):value for key,value in reports.items()}
    for identity,name,path in a.iso:
        report=inspect(path,a.sevenzip);report['CatalogName']=name;reports[identity]=report
    out.mkdir(parents=True,exist_ok=True)
    for identity,report in sorted(reports.items()):
        items.append(entry(report,identity,report.get('CatalogName',report['SourceName'])))
        (out/(identity+'.inspection.json')).write_text(json.dumps(report,indent=2)+'\n',encoding='utf-8')
    write_catalog(out/'catalog.tsv',items)
    print('Catalog:',', '.join(e['Id']+':'+('ready' if e['Console']=='1' else 'blocked') for e in items))
