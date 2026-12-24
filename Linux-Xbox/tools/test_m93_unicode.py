#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
from pathlib import Path
import json,re,struct,sys
work=Path(sys.argv[1]);project=Path(__file__).resolve().parent.parent
font=project.parent/'MoCoLinux/.native-kernel/build-graphics/frontend/desktop_font.h'
glyphs=[int(x,16) for x in re.findall(r'0x[0-9a-f]+',font.read_text())]
assert len(glyphs)==2048
def load(name):
    raw=(work/name).read_bytes();assert len(raw)==1280*720*4
    return struct.unpack('<921600I',raw)
def matches(pixels,x,y,text,fg,bg):
    for i,ch in enumerate(text):
        rows=glyphs[ord(ch)*8:ord(ch)*8+8]
        for r,bits in enumerate(rows):
            for c in range(8):
                expected=fg if bits&(128>>c) else bg
                for yy in (0,1):
                    if pixels[(y+r*2+yy)*1280+x+i*8+c]&0xffffff!=expected:return False
    return True
initial=load('desktop.bgra')
assert any(matches(initial,100,230+r*24,'a\u00e7\u00e3o',0xdce9f5,0x142132) for r in range(12)), 'Files UTF-8 glyph pixels missing'
terminal=load('desktop.bgra.terminal-utf8.bgra')
assert any(matches(terminal,562+c*8,450+r*16,'a\u00e7\u00e3o \u00f5',0x142132,0xedf2f6) for r in range(13) for c in range(70)), 'PTY UTF-8 glyph pixels missing'
transcript=(work/'desktop.log').read_text(encoding='utf-8')
assert 'linux$ echo a\u00e7\u00e3o \u00f5\na\u00e7\u00e3o \u00f5\nlinux$ ' in transcript.replace('\r',''), 'Console UTF-8 reply missing'
print('PASS: Portuguese UTF-8 console reply, exact Files glyph pixels and BusyBox PTY glyph pixels (cedilla and tildes)')
(work/'unicode-validation.json').write_text(json.dumps({'ConsoleUtf8Reply':True,'FilesGlyphPixels':True,'BusyBoxPtyGlyphPixels':True})+'\n')
