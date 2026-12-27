#!/usr/bin/env python3
"""Audit writable brokered storage and dependency closure without installation."""
import hashlib,json,sys,zipfile,xml.etree.ElementTree as ET
from pathlib import Path
from m6_package_audit import audit,blockmap
package=Path(sys.argv[1]);project=Path(__file__).resolve().parent.parent
with zipfile.ZipFile(package) as archive:
    files={n:archive.read(n) for n in archive.namelist() if not n.endswith('/')}
types={'.txt','.json','.jsonl','.cfg','.conf','.log','.sh','.elf','.moco','.moco-tmp','.so','.img','.raw','.bin','.png','.jpg','.jpeg','.bmp','.pdf','.zip','.tar','.gz'}
def validate(payload):
    audit(payload,True,True,True,True)
    manifest=ET.fromstring(payload['AppxManifest.xml'])
    assert any(n.attrib.get('Name')=='removableStorage' for n in manifest.iter()),'Missing removableStorage'
    assert not any(n.attrib.get('Name') in ('broadFileSystemAccess','runFullTrust') for n in manifest.iter()),'Unsupported privilege'
    associations=[n for n in manifest.iter() if n.tag.endswith('FileTypeAssociation') and n.attrib.get('Name')=='linux-external-files']
    assert len(associations)==1
    assert {n.text for n in associations[0].iter() if n.tag.endswith('FileType')}==types
    assert 'CONFIG_FUSE_FS=y' in payload['Assets/LinuxKernel/config'].decode().splitlines()
    meta=json.loads(payload['Assets/LinuxKernel/external-storage.json'])
    assert meta['Schema']=='moco-external-storage-v1' and meta['Milestone']=='M17'
    for key in ('ReadWrite','WriteThrough','FlushOnSyncAndCheckpoint','RootProtected','FileTypesFiltered'):assert meta[key] is True,key
    for key in ('PhysicalBlockAccess','RecursiveDelete','Rmdir','DirectoryRename'):assert meta[key] is False,key
    assert meta['MaxIoBytes']==65536 and meta['Namespace']=='/mnt/usb'
    assert meta['OpenFileRenameOrUnlink']=='EBUSY'
    assert len(meta['Sources'])==7
    for record in meta['Sources']:
        source=(project.parent/record['Path']).resolve()
        assert source.is_relative_to(project.parent.resolve())
        assert hashlib.sha256(source.read_bytes()).hexdigest().upper()==record['Sha256'],'Stale source '+record['Path']
    # The shared FUSE transport now accepts /proc as well as /mnt/usb. The
    # namespace is a separate argument; source hashes above bind its default.
    assert b' brokered file namespace mounted at ' in payload['Linux-Xbox.exe']
    assert b'/mnt/usb' in payload['Linux-Xbox.exe']
    assert b'external stream checkpoint; status=' in payload['Linux-Xbox.exe']
    assert b'USB files: read/write; supported file types' in payload['Assets/LinuxGraphics/moco-desktop-app']
    assert not any('usb_write_test' in n or 'm17-usb-' in n for n in payload)
validate(files);blockmap(files)
features=json.loads(files['Assets/LinuxKernel/features.json'])
assert 'FUSE_FS' in features['RequiredBuiltins']
assert features['KernelObjectSha256'].lower()==hashlib.sha256((project.parent/'MoCoLinux/.native-kernel/build-lkl-native/lkl-msvc.obj').read_bytes()).hexdigest(),'Stale kernel object'
negative=[]
for key,value in [('ReadWrite',False),('WriteThrough',False),('FlushOnSyncAndCheckpoint',False),('RootProtected',False),('RecursiveDelete',True),('PhysicalBlockAccess',True),('MaxIoBytes',131072)]:
    altered=files.copy();meta=json.loads(altered['Assets/LinuxKernel/external-storage.json']);meta[key]=value;altered['Assets/LinuxKernel/external-storage.json']=json.dumps(meta).encode();negative.append((key,altered))
altered=files.copy();del altered['Assets/LinuxKernel/external-storage.json'];negative.append(('missing contract',altered))
altered=files.copy();meta=json.loads(altered['Assets/LinuxKernel/external-storage.json']);meta['Sources'][0]['Sha256']='0'*64;altered['Assets/LinuxKernel/external-storage.json']=json.dumps(meta).encode();negative.append(('stale source',altered))
for name in ('removableStorage','linux-external-files'):
    altered=files.copy();altered['AppxManifest.xml']=altered['AppxManifest.xml'].replace(name.encode(),('missing-'+name).encode());negative.append((name,altered))
for label,altered in negative:
    try:validate(altered)
    except (AssertionError,KeyError,ValueError):continue
    raise AssertionError('Invalid write contract accepted: '+label)
report={'Passed':True,'Package':str(package.resolve()),'Sha256':hashlib.sha256(package.read_bytes()).hexdigest().upper(),'ReadWriteBrokeredFiles':True,'PhysicalBlockAccess':False,'NegativeCases':[name for name,_ in negative],'HardwareExecuted':False,'AppContainerExecuted':False,'Installed':False,'CertificateImported':False}
(package.parent/'external-storage-write-package-validation.json').write_text(json.dumps(report,indent=2)+'\n',encoding='utf-8')
print('PASS: M17 write contract, current sources, manifest, FUSE, checkpoint flush and eleven negative cases')
