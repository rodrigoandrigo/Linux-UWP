#!/usr/bin/env python3
"""Validate the external-storage contract in the signed package, without installing."""
import hashlib,json,sys,zipfile,xml.etree.ElementTree as ET
from pathlib import Path
from m6_package_audit import audit,blockmap
package=Path(sys.argv[1]);project=Path(__file__).resolve().parent.parent
with zipfile.ZipFile(package) as archive:
    files={n:archive.read(n) for n in archive.namelist() if not n.endswith('/')}
types={'.txt','.json','.jsonl','.cfg','.conf','.log','.sh','.elf','.moco','.so','.img','.raw','.bin','.png','.jpg','.jpeg','.bmp','.pdf','.zip','.tar','.gz'}
def validate(payload):
    audit(payload,True,True,True,True)
    manifest=ET.fromstring(payload['AppxManifest.xml'])
    assert any(n.attrib.get('Name')=='removableStorage' for n in manifest.iter()),'Missing removableStorage'
    assert not any(n.attrib.get('Name') in ('broadFileSystemAccess','runFullTrust') for n in manifest.iter()),'Unsupported privilege'
    association=[n for n in manifest.iter() if n.tag.endswith('FileTypeAssociation') and n.attrib.get('Name')=='linux-external-files']
    assert len(association)==1,'Missing external file association'
    assert {n.text for n in association[0].iter() if n.tag.endswith('FileType')}==types,'External type contract mismatch'
    config=payload['Assets/LinuxKernel/config'].decode().splitlines()
    assert 'CONFIG_FUSE_FS=y' in config,'Missing built-in FUSE'
    meta=json.loads(payload['Assets/LinuxKernel/features.json'])
    assert 'FUSE_FS' in meta['RequiredBuiltins'],'Missing FUSE provenance'
    assert b'read-only brokered file namespace mounted at /mnt/usb' in payload['Linux-Xbox.exe'],'Missing FUSE bridge'
    assert b'[USB]' in payload['Assets/LinuxGraphics/moco-desktop-app'],'Missing desktop USB navigation'
    assert not any('usb_storage_test' in n or 'm16-usb-' in n for n in payload),'Fixture packaged'
validate(files)
blockmap(files)
meta=json.loads(files['Assets/LinuxKernel/features.json'])
assert meta['KernelObjectSha256'].lower()==hashlib.sha256((project.parent/'MoCoLinux/.native-kernel/build-lkl-native/lkl-msvc.obj').read_bytes()).hexdigest(),'Stale kernel object'
negative=[]
for label,old,new in [('fuse builtin',b'CONFIG_FUSE_FS=y',b'CONFIG_FUSE_FS=m')]:
    altered=files.copy();data=altered['Assets/LinuxKernel/config'].replace(old,new);altered['Assets/LinuxKernel/config']=data
    record=json.loads(altered['Assets/LinuxKernel/features.json']);record['ConfigSha256']=hashlib.sha256(data).hexdigest();altered['Assets/LinuxKernel/features.json']=json.dumps(record).encode()
    negative.append((label,altered))
for name in ('removableStorage','linux-external-files'):
    altered=files.copy();altered['AppxManifest.xml']=altered['AppxManifest.xml'].replace(name.encode(),('missing-'+name).encode());negative.append((name,altered))
for label,altered in negative:
    try:validate(altered)
    except (AssertionError,KeyError,ValueError):continue
    raise AssertionError('Accepted invalid external storage contract: '+label)
report={'Passed':True,'Package':str(package.resolve()),'Sha256':hashlib.sha256(package.read_bytes()).hexdigest().upper(),'ReadOnlyBrokeredFiles':True,'PhysicalBlockAccess':False,'FileTypeCount':len(types),'NegativeCases':[n for n,_ in negative],'HardwareExecuted':False,'AppContainerExecuted':False,'Installed':False,'CertificateImported':False}
(package.parent/'external-storage-package-validation.json').write_text(json.dumps(report,indent=2)+'\n',encoding='utf-8')
print('PASS: external storage capability, file types, built-in FUSE, bridge and desktop navigation')
