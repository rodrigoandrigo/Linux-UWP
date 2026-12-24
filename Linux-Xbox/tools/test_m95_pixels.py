#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
from pathlib import Path
import json,re,struct,sys
work=Path(sys.argv[1]);project=Path(__file__).resolve().parent.parent
glyphs=[int(x,16) for x in re.findall(r'0x[0-9a-f]+',(project.parent/'MoCoLinux/.native-kernel/build-graphics/frontend/desktop_font.h').read_text())]
pixels=struct.unpack('<921600I',(work/'recovered.bgra').read_bytes())
def matches(x,y,text):
    for i,ch in enumerate(text):
        for row,bits in enumerate(glyphs[ord(ch)*8:ord(ch)*8+8]):
            for col in range(8):
                expected=0x142132 if bits&(128>>col) else 0xedf2f6
                for yy in (0,1):
                    if pixels[(y+row*2+yy)*1280+x+i*8+col]&0xffffff!=expected:return False
    return True
assert matches(562,140,'desktop persist ok'), 'Recovered saved text pixels missing'
assert matches(562,156,'unsaved draft'), 'Recovered draft pixels missing'
for x,y in ((550,410),(1229,410),(550,699),(1229,699),(558,446),(1221,446),(558,668),(1221,668)):
    assert pixels[y*1280+x]&0xffffff==0x234563, f'Terminal border missing at {x},{y}'
text=(work/'recovery.log').read_text(encoding='utf-8').replace('\r','')
assert 'linux$ cat /home/Documents/note.txt\ndesktop persist ok\n\nlinux$ ' in text, 'Saved document was overwritten'
assert 'linux$ cat /home/.local/state/moco/recovery.txt\ndesktop persist ok\nunsaved draft\nlinux$ ' in text
(work/'pixel-validation.json').write_text(json.dumps({'RecoveredEditorText':True,'UnsavedDraftPixels':True,'TerminalBorderSamples':8,'SavedDocumentUnchanged':True})+'\n')
print('PASS: recovered saved/draft glyph pixels, eight terminal border samples and exact saved/draft file contents')
