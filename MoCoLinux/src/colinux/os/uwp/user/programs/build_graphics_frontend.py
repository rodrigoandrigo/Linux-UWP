#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
from pathlib import Path
import os,sys,subprocess,json,re,unicodedata
root=Path(sys.argv[1]); prefix=root/'.native-kernel/graphics-prefix'
build=root/'.native-kernel/build-graphics/frontend'; build.mkdir(exist_ok=True)
sources=root/'.native-kernel/graphics-sources'; programs=Path(__file__).parent
os.environ['MOCO_GRAPHICS_PREFIX']=str(prefix)
font=(root/'.native-kernel/lkl-source/lib/fonts/font_8x8.c').read_text(encoding='latin1')
glyphs=re.findall(r'^\s*(0x[0-9a-fA-F]{2}),',font,re.M)
assert len(glyphs)==2048
vga=[int(x,16) for x in glyphs];latin=[]
for cp in range(256):
    ch=chr(cp)
    try:index=ch.encode('cp437')[0];rows=vga[index*8:index*8+8]
    except UnicodeEncodeError:
        decomposition=unicodedata.normalize('NFD',ch)
        if len(decomposition)==2 and ord(decomposition[0])<128:
            base=ord(decomposition[0]);rows=vga[base*8:base*8+8].copy()
            accent={'\u0303':(0x36,0x6c),'\u0301':(0x0c,0x18),'\u0300':(0x30,0x18),'\u0302':(0x18,0x24),'\u0308':(0x24,0x00)}.get(decomposition[1],(0,0))
            rows[0],rows[1]=accent
        else:rows=vga[ord('?')*8:ord('?')*8+8]
    latin+=rows
assert latin[0xe3*8:0xe3*8+8]!=latin[ord('?')*8:ord('?')*8+8]
assert latin[0xf5*8:0xf5*8+8]!=latin[ord('o')*8:ord('o')*8+8]
(build/'desktop_font.h').write_text('/* SPDX-License-Identifier: GPL-2.0; derived from Linux lib/fonts/font_8x8.c; Unicode Latin-1 indices */\nstatic const unsigned char desktop_font[2048]={'+','.join(hex(x) for x in latin)+'};\n')
cc=[sys.executable,str(programs/'graphics_cc.py')]
keysyms={1:'Escape',14:'BackSpace',15:'Tab',28:'Return',29:'Control_L',42:'Shift_L',54:'Shift_R',56:'Alt_L',57:'space',58:'Caps_Lock',97:'Control_R',100:'Alt_R',102:'Home',103:'Up',104:'Prior',105:'Left',106:'Right',107:'End',108:'Down',109:'Next',110:'Insert',111:'Delete',125:'Super_L',126:'Super_R'}
for keys,text in [ (range(2,12),'1234567890'),(range(16,26),'qwertyuiop'),(range(30,39),'asdfghjkl'),(range(44,51),'zxcvbnm') ]:
    for key,char in zip(keys,text): keysyms[key]=char+','+char.upper() if char.isalpha() else char
for key,pair in {12:'minus,underscore',13:'equal,plus',26:'bracketleft,braceleft',27:'bracketright,braceright',39:'semicolon,colon',40:'apostrophe,quotedbl',41:'grave,asciitilde',43:'backslash,bar',51:'comma,less',52:'period,greater',53:'slash,question'}.items(): keysyms[key]=pair
for n in range(12): keysyms[59+n if n<10 else 87+n-10]='F'+str(n+1)
for key,shift in zip(range(2,12),['exclam','at','numbersign','dollar','percent','asciicircum','ampersand','asterisk','parenleft','parenright']): keysyms[key]+=','+shift
keymap='xkb_keymap { xkb_keycodes "uwp" { minimum=8; maximum=255; '
keymap+=''.join(f'<K{k:03}>={k+8};' for k in keysyms)
keymap+=''' }; xkb_types "uwp" {
type "ONE_LEVEL" { modifiers=None; map[None]=Level1; };
type "TWO_LEVEL" { modifiers=Shift; map[None]=Level1; map[Shift]=Level2; };
type "ALPHABETIC" { modifiers=Shift+Lock; map[None]=Level1; map[Shift]=Level2; map[Lock]=Level2; map[Shift+Lock]=Level1; };
}; xkb_compatibility "uwp" { '''
for symbol,modifier in [('Shift_L','Shift'),('Shift_R','Shift'),('Control_L','Control'),('Control_R','Control'),('Alt_L','Mod1'),('Alt_R','Mod1'),('Super_L','Mod4'),('Super_R','Mod4')]:
    keymap+=f'interpret {symbol}+AnyOf(all) {{ action=SetMods(modifiers={modifier}); }};'
keymap+='interpret Caps_Lock+AnyOf(all) { action=LockMods(modifiers=Lock); }; }; xkb_symbols "uwp" { '
for k,v in keysyms.items():
    kind='ALPHABETIC' if len(v)==3 and v[1]==',' and v[0].isalpha() else 'TWO_LEVEL' if ',' in v else 'ONE_LEVEL'
    keymap+=f'key <K{k:03}> {{ type="{kind}", [ {v} ] }};'
keymap+=''' modifier_map Shift { <K042>, <K054> }; modifier_map Control { <K029>, <K097> };
modifier_map Mod1 { <K056>, <K100> }; modifier_map Mod4 { <K125>, <K126> }; modifier_map Lock { <K058> }; }; };'''
(build/'graphics_keymap.h').write_text('static const char moco_keymap[]='+json.dumps(keymap)+';\n')
scanner=root/'.native-kernel/build-graphics/native/bin/wayland-scanner.exe'
xml=sources/'wayland-protocols-1.31/stable/xdg-shell/xdg-shell.xml'
for mode,name in [('client-header','xdg-shell-client-protocol.h'),('private-code','xdg-shell-protocol.c')]: subprocess.run([str(scanner),mode,str(xml),str(build/name)],check=True)
common=['-O2','-g','-fPIC','-Wall','-Wextra','-Werror','-Wno-missing-field-initializers','-I'+str(build),'-Wl,--dynamic-linker=/lib/ld-musl-x86_64.so.1','-Wl,-z,now','-Wl,--hash-style=both']
weston=sources/'weston-10.0.1'
subprocess.run(cc+common+['-I'+str(prefix/'include/libweston-10'),'-I'+str(prefix/'include/pixman-1'),'-I'+str(weston),'-I'+str(root/'.native-kernel/build-graphics/weston-10.0.1'),str(programs/'wayland_compositor.c'),'-lweston-desktop-10','-lweston-10','-lwayland-server','-lxkbcommon','-lpixman-1','-o',str(build/'moco-wayland')],check=True)
subprocess.run(cc+common+[str(programs/'wayland_client.c'),str(build/'xdg-shell-protocol.c'),'-lwayland-client','-o',str(build/'moco-wayland-client')],check=True)
subprocess.run(cc+common+['-DMOCO_DESKTOP_APPS',str(programs/'wayland_client.c'),str(programs/'desktop_apps.c'),str(build/'xdg-shell-protocol.c'),'-lwayland-client','-lxkbcommon','-o',str(build/'moco-desktop-app')],check=True)
subprocess.run(cc+common+[str(programs/'session_service.c'),'-o',str(build/'moco-sessiond')],check=True)
