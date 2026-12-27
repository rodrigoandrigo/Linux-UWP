# SPDX-License-Identifier: GPL-2.0-or-later
"""Check real captured terminal pixels; decode BGRA without extra libraries."""
import hashlib,json,struct,sys,zlib
from pathlib import Path
frames=[Path(p) for p in sys.argv[1:]]
assert len(frames)==2
lines=[]
def chunk(t,b):return struct.pack('>I',len(b))+t+b+struct.pack('>I',zlib.crc32(t+b)&0xffffffff)
for path in frames:
    data=path.read_bytes();assert len(data)==1280*720*4
    # The first line is produced by printf in the actual Foot PTY. Check visible
    # foreground ink, including the accented portion, rather than a blank surface.
    line=b''.join(data[(y*1280+552)*4:(y*1280+1100)*4] for y in range(413,432))
    accent=b''.join(data[(y*1280+802)*4:(y*1280+900)*4] for y in range(413,432))
    def ink(area):return sum(area[i]>150 and area[i+1]>140 and area[i+2]>120 for i in range(0,len(area),4))
    assert ink(line)>250 and ink(accent)>45,'Foot text/UTF-8 region is blank'
    lines.append(hashlib.sha256(line).hexdigest())
    rgb=bytearray()
    for y in range(720):
        rgb.append(0)
        for x in range(1280):
            i=(y*1280+x)*4;rgb.extend((data[i+2],data[i+1],data[i]))
    path.with_suffix('.png').write_bytes(b'\x89PNG\r\n\x1a\n'+chunk(b'IHDR',struct.pack('>IIBBBBB',1280,720,8,2,0,0,0))+chunk(b'IDAT',zlib.compress(rgb))+chunk(b'IEND',b''))
assert lines[0]==lines[1],'Terminal text pixels differ after reopening on the same disk'
(frames[0].parent/'pixels.json').write_text(json.dumps({'CapturedFrames':2,'VisibleText':True,'AccentedRegionInk':True,'TextPixelsEqualAfterReopen':True,'LineSha256':lines[0]},indent=2)+'\n')
print('PASS: visible Foot text/accent region and identical terminal text pixels after reopen')
