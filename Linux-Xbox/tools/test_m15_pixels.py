import json,sys
from pathlib import Path
a,b=map(lambda p:Path(p).read_bytes(),sys.argv[1:3])
assert len(a)==len(b)==1280*720*4,'Invalid scene size'
rgb=[abs(a[i]-b[i]) for i in range(len(a)) if i%4!=3]
report={'Pixels':1280*720,'MaxRgbError':max(rgb),'DifferentChannels':sum(v!=0 for v in rgb),'Tolerance':1}
Path(sys.argv[3]).write_text(json.dumps(report,indent=2),encoding='utf-8')
assert max(rgb)<=1,report
print('PASS: real Weston CPU/GPU RGB differential',report)
