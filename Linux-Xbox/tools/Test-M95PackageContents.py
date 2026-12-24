#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
from pathlib import Path
import hashlib,json,sys,zipfile
project=Path(__file__).resolve().parent.parent
package=Path(sys.argv[1]);checked=[]
with zipfile.ZipFile(package) as archive:
    for name in archive.namelist():
        if name.endswith('/'):continue
        source=None
        if name.startswith('Assets/'):
            source=project/name
            if not source.is_file():source=project/'x64/Debug/Linux-Xbox'/name
            linked={'ld-musl-x86_64.so.1':'lib/libc.so','ld-musl-x86_64.so.1.moco':'lib/libc.so.moco','MUSL-SHARED-COPYRIGHT':'COPYRIGHT','COMPILER-RT-LICENSE.TXT':'COMPILER-RT-LICENSE.TXT'}
            if name.startswith('Assets/LinuxUserspace/') and Path(name).name in linked:
                original=project.parent/'MoCoLinux/.native-kernel/musl-shared'/linked[Path(name).name]
                assert archive.read(name)==original.read_bytes(),f'Stale linked build input: {original}'
        elif name in ('Linux-Xbox.exe','resources.pri','DirectXPage.xbf','App.xbf'):source=project/'x64/Debug/Linux-Xbox'/name
        if source is not None:
            assert source.is_file(),f'Missing current build input: {source}'
            assert archive.read(name)==source.read_bytes(),f'Stale package content: {name}'
            checked.append(name)
    assert 'Linux-Xbox.exe' in checked and 'resources.pri' in checked
    for name in ('moco-desktop-app','moco-wayland','moco-sessiond'):
        assert 'Assets/LinuxGraphics/'+name in checked
    assert not any('m95-fixture' in name for name in archive.namelist()),'Guest test fixture must not be packaged'
result={'Package':str(package.resolve()),'Sha256':hashlib.sha256(package.read_bytes()).hexdigest().upper(),'CurrentBuildFilesMatched':len(checked),'Files':checked,'TestFixtureExcluded':True,'Installed':False}
(package.parent/'current-build-content-validation.json').write_text(json.dumps(result,indent=2)+'\n',encoding='utf-8')
print(f'PASS: {len(checked)} packaged assets and build outputs match the current build; test fixture excluded')
