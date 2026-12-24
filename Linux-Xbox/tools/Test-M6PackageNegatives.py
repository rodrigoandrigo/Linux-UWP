# SPDX-License-Identifier: GPL-2.0-or-later
import sys,zipfile,copy
from m6_package_audit import audit,blockmap
with zipfile.ZipFile(sys.argv[1]) as z: original={n:z.read(n) for n in z.namelist()}
audit(original);blockmap(original);cases=[]
f=original.copy();del f['concrt140d_app.dll'];cases.append((f,audit))
f=original.copy();del f['Assets/LinuxGraphics/moco-sessiond'];cases.append((f,audit))
f=original.copy();p='Assets/LinuxGraphics/moco-desktop-app.moco';b=bytearray(f[p]);b[24]^=1;f[p]=bytes(b);cases.append((f,audit))
f=original.copy();p='Assets/LinuxHomeSeed.img';b=bytearray(f[p]);b[1024]^=1;f[p]=bytes(b);cases.append((f,blockmap))
f=original.copy();f['private-signing-key.pfx']=b'not-a-key';cases.append((f,audit))
for index,(files,test) in enumerate(cases):
    try:test(files)
    except (AssertionError,KeyError,ValueError):continue
    raise RuntimeError('Accepted invalid payload case '+str(index))
print('PASS: valid package and 5 negative payload cases (DLL, ELF, profile, block hash and private signing material)')
