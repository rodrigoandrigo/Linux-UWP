#!/usr/bin/env python3
"""Validate truthful virtual KMS capabilities, current sources and CPU provenance."""
import hashlib,json,subprocess,sys,zipfile
from pathlib import Path
from m6_package_audit import audit,blockmap
package=Path(sys.argv[1]);project=Path(__file__).resolve().parent.parent
with zipfile.ZipFile(package) as archive:files={n:archive.read(n) for n in archive.namelist() if not n.endswith('/')}
def validate(payload):
    audit(payload,True,True,True,True)
    meta=json.loads(payload['Assets/LinuxKernel/drm-kms.json'])
    assert meta['Schema']=='moco-drm-kms-v1' and meta['Milestone']=='M18'
    for key in ('VirtualKms','LegacyModeset','DumbSharedMappings','SoftwareFlipEvents','CpuNoHandoffRelease','CpuShutdownGateGuard','CpuInvariantRetained','CpuMountOptionsPage'):assert meta[key] is True,key
    for key in ('KernelDrmCore','PhysicalGpuAccess','HardwareVblank','Prime','RenderNode'):assert meta[key] is False,key
    assert meta['Atomic'] is True and meta['GemNameSharing'] is True
    assert meta['Node']=='/dev/dri/card0' and meta['Mode']=='1280x720' and meta['PixelFormat']=='XRGB8888'
    assert meta['MaxBuffersPerFile']==16 and meta['MaxBufferBytes']==67108864
    assert len(meta['Sources'])==9
    for record in meta['Sources']:
        source=(project.parent/record['Path']).resolve();assert source.is_relative_to(project.parent.resolve())
        assert hashlib.sha256(source.read_bytes()).hexdigest().upper()==record['Sha256'],'Stale source '+record['Path']
    cpu=project.parent/'MoCoLinux/.native-kernel/lkl-source/arch/lkl/kernel/cpu.c'
    assert meta['CpuSourceSha256']==hashlib.sha256(cpu.read_bytes()).hexdigest().upper(),'Stale CPU fix'
    assert meta['CpuSchedSourceSha256']==hashlib.sha256((project.parent/'MoCoLinux/.native-kernel/lkl-source/arch/lkl/include/asm/sched.h').read_bytes()).hexdigest().upper()
    assert b'M18 UWP virtual KMS card opened; render/PRIME=false; atomic=true; GEM names=true' in payload['Linux-Xbox.exe']
    assert b'M18 KMS scanout submitted; sequence=' in payload['Linux-Xbox.exe']
    assert not any('drm_kms_test' in n or 'm18-kms-' in n for n in payload)
validate(files);blockmap(files)
subprocess.run([sys.executable,str(project/'tools/Test-M17Package.py'),str(package)],check=True)
negative=[]
for key,value in [('CpuMountOptionsPage',False),('CpuNoHandoffRelease',False),('CpuShutdownGateGuard',False),('CpuInvariantRetained',False),('DumbSharedMappings',False),('Atomic',False),('Prime',True),('HardwareVblank',True),('PhysicalGpuAccess',True),('KernelDrmCore',True)]:
    altered=files.copy();meta=json.loads(altered['Assets/LinuxKernel/drm-kms.json']);meta[key]=value;altered['Assets/LinuxKernel/drm-kms.json']=json.dumps(meta).encode();negative.append((key,altered))
altered=files.copy();del altered['Assets/LinuxKernel/drm-kms.json'];negative.append(('missing contract',altered))
altered=files.copy();meta=json.loads(altered['Assets/LinuxKernel/drm-kms.json']);meta['Sources'][0]['Sha256']='0'*64;altered['Assets/LinuxKernel/drm-kms.json']=json.dumps(meta).encode();negative.append(('stale source',altered))
for label,altered in negative:
    try:validate(altered)
    except (AssertionError,KeyError,ValueError):continue
    raise AssertionError('Invalid DRM/KMS contract accepted: '+label)
report={'Milestone':'M18','Passed':True,'Package':str(package.resolve()),'Sha256':hashlib.sha256(package.read_bytes()).hexdigest().upper(),'VirtualKms':True,'CpuFixCurrent':True,'NegativeCases':[n for n,_ in negative],'HardwareExecuted':False,'Installed':False,'CertificateImported':False}
(package.parent/'drm-kms-package-validation.json').write_text(json.dumps(report,indent=2)+'\n',encoding='utf-8')
print('PASS: M18 virtual KMS, conditional CPU release/shutdown guard, source hashes and twelve negative contracts')
