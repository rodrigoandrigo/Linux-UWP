#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Foot payload integrity and dependency closure, without app registration."""
import hashlib,json,sys,zipfile
from pathlib import Path
from m6_package_audit import audit

def check(files):
    base='Assets/LinuxFoot/'
    manifest=json.loads(files[base+'build.json'])
    assert manifest['Milestone']=='M24' and manifest['Upstream']=='Foot 1.13.1'
    assert manifest['RenderWorkers']==0
    records={item['Name']:item for item in manifest['Files']}
    required=['foot','libfcft.so.4','libfontconfig.so.1','libfreetype.so.6','libexpat.so.1','libwayland-cursor.so.0']
    required += [name+'.moco' for name in required]
    required += ['DejaVuSansMono.ttf','fonts.conf','foot.ini','Compose','foot.terminfo','sources.lock.json']
    required += ['licenses/foot-1.13.1-LICENSE','licenses/fcft-3.1.5-LICENSE','licenses/freetype-2.12.1-FTL.TXT','licenses/fontconfig-2.14.1-COPYING','licenses/expat-2.5.0-COPYING','licenses/dejavu-core-2.37-6-copyright']
    assert all(name in records for name in required),'Incomplete Foot manifest'
    assert set(records)=={name[len(base):] for name in files if name.startswith(base) and name!=base+'build.json'},'Untracked Foot payload'
    for name,item in records.items():
        data=files[base+name]
        assert len(data)==item['Bytes'] and hashlib.sha256(data).hexdigest().upper()==item['Sha256'],'Stale Foot asset: '+name
    config=files[base+'foot.ini']
    assert b'workers=0' in config and b'max-shm-pool-size-mb=0' in config and b'term=foot' in config
    assert files[base+'foot'][:4]==b'\x7fELF'
    audit(files,require_m7=True,require_m8=True,require_alsa=True,require_fat_ntfs=True)

if __name__=='__main__':
    package=Path(sys.argv[1])
    with zipfile.ZipFile(package) as archive:files={n:archive.read(n) for n in archive.namelist() if not n.endswith('/')}
    check(files)
    for name in ('libfcft.so.4','foot.moco','DejaVuSansMono.ttf','foot.terminfo','licenses/foot-1.13.1-LICENSE'):
        broken=dict(files);del broken['Assets/LinuxFoot/'+name]
        try:check(broken)
        except (AssertionError,KeyError):pass
        else:raise AssertionError('Missing dependency accepted: '+name)
    broken=dict(files);broken['Assets/LinuxFoot/DejaVuSansMono.ttf']+=b'corrupt'
    try:check(broken)
    except AssertionError:pass
    else:raise AssertionError('Corrupt font accepted')
    result={'Milestone':'M24','Package':str(package.resolve()),'Sha256':hashlib.sha256(package.read_bytes()).hexdigest().upper(),'FootPayloadIntegrity':True,'ElfAndPeClosure':True,'NegativeCases':6,'PackageInstalled':False,'CertificateImported':False,'HardwareExecuted':False}
    (package.parent/'m24-package-validation.json').write_text(json.dumps(result,indent=2)+'\n')
    print('PASS: Foot assets, licenses, font, terminfo, profiles, ELF/PE closure and six rejection cases')
