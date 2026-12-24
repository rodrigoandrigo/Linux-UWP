#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
import hashlib,json,sys,zipfile
from pathlib import Path
from m6_package_audit import audit,blockmap
package=Path(sys.argv[1])
with zipfile.ZipFile(package) as archive:
    files={name:archive.read(name) for name in archive.namelist() if not name.endswith('/')}
audit(files,True,True,True);blockmap(files)
cases=[]
for name in ('libasound.so.2','libasound.so.2.moco','COPYING','build.json'):
    altered=files.copy();del altered['Assets/LinuxAlsa/'+name];cases.append((name,altered))
altered=files.copy();profile=bytearray(altered['Assets/LinuxAlsa/libasound.so.2.moco']);profile[24]^=1;altered['Assets/LinuxAlsa/libasound.so.2.moco']=bytes(profile);cases.append(('profile mismatch',altered))
for name,altered in cases:
    try:audit(altered,True,True,True)
    except (AssertionError,KeyError,ValueError):continue
    raise RuntimeError('Accepted malformed ALSA payload: '+name)
result={'Package':str(package.resolve()),'Sha256':hashlib.sha256(package.read_bytes()).hexdigest().upper(),'Passed':True,'AlsaRequired':True,'AlsaNegativeCases':[name for name,_ in cases],'Installed':False,'CertificateImported':False}
(package.parent/'alsa-payload-validation.json').write_text(json.dumps(result,indent=2)+'\n',encoding='utf-8')
print('PASS: bundled ALSA library/profile/license/manifest and five negative ALSA package cases')
