#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
import hashlib,json,sys,zipfile
from pathlib import Path
from m6_package_audit import audit,blockmap
package=Path(sys.argv[1]);project=Path(__file__).resolve().parent.parent
with zipfile.ZipFile(package) as archive:
    files={name:archive.read(name) for name in archive.namelist() if not name.endswith('/')}
audit(files,True,True,True,True);blockmap(files)
features=json.loads(files['Assets/LinuxKernel/features.json'])
kernel=project.parent/'MoCoLinux/.native-kernel/build-lkl-native/lkl-msvc.obj'
assert features['KernelObjectSha256'].lower()==hashlib.sha256(kernel.read_bytes()).hexdigest(),'Stale packaged kernel provenance'
cases=[]
for name in ('config','features.json','source.lock.json','COPYING'):
    altered=files.copy();del altered['Assets/LinuxKernel/'+name];cases.append(('missing '+name,altered))
for feature in ('NTFS3_FS','VFAT_FS'):
    altered=files.copy();config=altered['Assets/LinuxKernel/config'].replace(('CONFIG_'+feature+'=y').encode(),('CONFIG_'+feature+'=m').encode());altered['Assets/LinuxKernel/config']=config
    meta=json.loads(altered['Assets/LinuxKernel/features.json']);meta['ConfigSha256']=hashlib.sha256(config).hexdigest();altered['Assets/LinuxKernel/features.json']=json.dumps(meta).encode();cases.append(('module instead of builtin '+feature,altered))
altered=files.copy();altered['Assets/LinuxKernel/source.lock.json']+=b' ';cases.append(('source lock hash mismatch',altered))
altered=files.copy();meta=json.loads(altered['Assets/LinuxKernel/features.json']);meta['ExternalKernelModules']=1;altered['Assets/LinuxKernel/features.json']=json.dumps(meta).encode();cases.append(('external kernel module',altered))
for name,altered in cases:
    try:audit(altered,True,True,True,True)
    except (AssertionError,KeyError,ValueError):continue
    raise RuntimeError('Accepted invalid filesystem payload: '+name)
result={'Package':str(package.resolve()),'Sha256':hashlib.sha256(package.read_bytes()).hexdigest().upper(),'Passed':True,'FatNtfsRequired':True,'CurrentKernelObjectMatched':True,'KernelObjectSha256':features['KernelObjectSha256'],'NegativeCases':[name for name,_ in cases],'Installed':False,'CertificateImported':False}
(package.parent/'filesystem-payload-validation.json').write_text(json.dumps(result,indent=2)+'\n',encoding='utf-8')
print('PASS: built-in FAT/NTFS3 kernel provenance and eight negative filesystem package cases')
