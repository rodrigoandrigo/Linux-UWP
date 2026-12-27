import hashlib,json,sys,zipfile
from pathlib import Path
package=Path(sys.argv[1])
with zipfile.ZipFile(package) as archive:
    files={n:archive.read(n) for n in archive.namelist() if not n.endswith('/')}
meta=json.loads(files['Assets/LinuxGraphics/build.json'])
assert meta['GpuSceneVersion']==1
assert meta['Renderer']=='libweston-10.0.1/UWP-D3D11-Direct2D'
assert meta['FallbackRenderer']=='Pixman-0.42.2'
for item in meta['Files']:
    data=files['Assets/LinuxGraphics/'+item['Name']]
    assert len(data)==item['Bytes'] and hashlib.sha256(data).hexdigest().upper()==item['Sha256'],item['Name']
for name in ('moco-wayland','libweston-10.so.0'):
    assert b'moco-uwp-gpu-v1' in files['Assets/LinuxGraphics/'+name],name
assert b'M15 renderer=D3D11/Direct2D' in files['Linux-Xbox.exe']
assert not any('gpu-bridge' in n or 'gpu_compositor_tests' in n for n in files)
report={'Passed':True,'Package':str(package.resolve()),'GpuSceneVersion':1,'ManifestFilesVerified':len(meta['Files']),'GpuNegotiationInFrontendAndWeston':True,'HostRendererIncluded':True,'TestFixturesExcluded':True,'Installed':False}
(package.parent/'gpu-package-validation.json').write_text(json.dumps(report,indent=2),encoding='utf-8')
print('PASS: GPU frontend, Weston renderer, host and complete graphics manifest match')
