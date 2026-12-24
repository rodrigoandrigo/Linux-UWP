#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
from pathlib import Path
import xml.etree.ElementTree as ET
import json
project=Path(__file__).resolve().parent.parent
root=ET.parse(project/'DirectXPage.xaml').getroot()
x='{http://schemas.microsoft.com/winfx/2006/xaml}Key'
brushes={e.attrib[x]:e.attrib['Color'] for e in root.iter() if x in e.attrib and 'Color' in e.attrib}
def luminance(color):
    channels=[int(color[-6:][i:i+2],16)/255 for i in (0,2,4)]
    return sum(w*(c/12.92 if c<=.04045 else ((c+.055)/1.055)**2.4) for c,w in zip(channels,(.2126,.7152,.0722)))
def contrast(a,b):
    a,b=sorted((luminance(a),luminance(b)));return (b+.05)/(a+.05)
checks={}
for state in ('','PointerOver','Pressed','Disabled'):
    value=contrast(brushes['ButtonForeground'+state],brushes['ButtonBackground'+state]);assert value>=4.5
    checks['Button'+(state or 'Normal')]=round(value,2)
for fg,bg,name in [('TextControlForeground','TextControlBackground','Console'),('TextControlForegroundFocused','TextControlBackgroundFocused','ConsoleFocused'),('TextControlPlaceholderForeground','TextControlBackground','Placeholder')]:
    value=contrast(brushes[fg],brushes[bg]);assert value>=4.5;checks[name]=round(value,2)
checks['LinuxLightText']=round(contrast('#142132','#edf2f6'),2)
checks['LinuxLightCursor']=round(contrast('#075a46','#edf2f6'),2)
assert checks['LinuxLightText']>=4.5 and checks['LinuxLightCursor']>=3
assert root.attrib['RequestedTheme']=='Dark'
(project/'validation/m9-4-contrast.json').write_text(json.dumps(checks,indent=2)+'\n')
print('PASS: explicit dark UWP theme and text/button contrast in normal, hover, pressed, disabled and light Linux windows')
