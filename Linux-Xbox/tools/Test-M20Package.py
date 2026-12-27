import json,sys,zipfile,hashlib
from pathlib import Path
p=Path(sys.argv[1]);root=Path(__file__).resolve().parents[2]
with zipfile.ZipFile(p) as z:
 m=json.loads(z.read('Assets/LinuxKernel/d3d12.json'))
 assert m['StagedPresentation'] and m['DirectSharedTexture']
 assert m['HeaderSha256']==hashlib.sha256((root/'MoCoLinux/src/colinux/os/uwp/user/d3d12_bridge.h').read_bytes()).hexdigest().upper()
 assert b'd3d12.dll' in z.read('Linux-Xbox.exe').lower()
print('PASS: D3D12 bridge source and staged presentation contract, D3D12 system dependency included')

with zipfile.ZipFile(p) as z:
 m=json.loads(z.read('Assets/LinuxKernel/d3d12-shaders.json'))
 assert m['SharedTexture'] and m['SharedFence'] and not m['DirectPresentationCpuMap']
 for item in m['Sources']:
  assert item['Sha256']==hashlib.sha256((root/'MoCoLinux/src/colinux/os/uwp/user'/item['Name']).read_bytes()).hexdigest().upper()
print('PASS: shader bytecode and source hashes, shared texture/fence contract')

with zipfile.ZipFile(p) as z:
 m=json.loads(z.read('Assets/LinuxKernel/d3d12-buffers.json'))
 assert all(m[k] is True for k in ('VertexBuffers','Index16','Index32','ConfigurableDraw','ConfigurableDispatch'))
 assert m['MaxBuffers']==16 and m['MaxBufferBytes']==16777216 and m['MaxOwnerBufferBytes']==67108864
 assert m['HeaderSha256']==hashlib.sha256((root/'MoCoLinux/src/colinux/os/uwp/user/d3d12_bridge.h').read_bytes()).hexdigest().upper()
print('PASS: vertex/index buffer and configurable draw/dispatch source contract')

with zipfile.ZipFile(p) as z:
 m=json.loads(z.read('Assets/LinuxKernel/d3d12-layouts.json'))
 assert m['ConfigurableLayouts'] and m['TransactionalPipelineChanges'] and m['PreserveComputeBuffer']
 assert m['MaxElements']==16 and m['InputSlots']==1 and m['Topologies']==[1,2,3,4,5]
 assert m['HeaderSha256']==hashlib.sha256((root/'MoCoLinux/src/colinux/os/uwp/user/d3d12_bridge.h').read_bytes()).hexdigest().upper()
print('PASS: configurable input layouts, topologies and pipeline/resource preservation contract')
