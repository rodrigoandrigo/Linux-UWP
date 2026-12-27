#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Functional payload, PE import/export and ELF/profile closure checks."""
import argparse,base64,hashlib,json,struct,zipfile,xml.etree.ElementTree as ET
from pathlib import Path
OS=set('kernel32 kernelbase ntdll combase ole32 oleaut32 bcrypt bcryptprimitives advapi32 sechost rpcrt4 user32 gdi32 d2d1 d3d11 d3d12 dxgi dwrite windowscodecs runtimeobject twinapi.appcore shcore shlwapi shell32 ws2_32 xaudio2_9 crypt32 normaliz version winmm dcomp dwmapi kernel.appcore ucrtbase msvcrt psapi propsys profapi wintrust'.split())
def platform(name):
    n=name.lower();return n.startswith(('api-ms-win-','ext-ms-win-')) or n.removesuffix('.dll') in OS
def cstr(data,at): return data[at:data.index(b'\0',at)].decode('ascii')
def pe(data):
    nt=struct.unpack_from('<I',data,60)[0];assert data[nt:nt+4]==b'PE\0\0'
    machine,count=struct.unpack_from('<HH',data,nt+4);size=struct.unpack_from('<H',data,nt+20)[0];opt=nt+24
    assert machine==0x8664 and struct.unpack_from('<H',data,opt)[0]==0x20b,'Non-x64 PE'
    base=struct.unpack_from('<Q',data,opt+24)[0];sections=[]
    for i in range(count):
        p=opt+size+i*40;vsize,va,rawsize,raw=struct.unpack_from('<IIII',data,p+8);sections.append((va,max(vsize,rawsize),raw))
    def offset(rva):
        for va,n,raw in sections:
            if va<=rva<va+n:return raw+rva-va
        raise ValueError('Unmapped PE RVA')
    imports={};exports=set();forward=[]
    def thunks(name,table):
        symbols=[];p=offset(table)
        while (value:=struct.unpack_from('<Q',data,p)[0]):
            symbols.append('#'+str(value&0xffff) if value>>63 else cstr(data,offset(value)+2));p+=8
        imports.setdefault(name.lower(),[]).extend(symbols)
    rva,length=struct.unpack_from('<II',data,opt+112+8)
    if rva:
        p=offset(rva)
        while any(values:=struct.unpack_from('<IIIII',data,p)):
            original,_,_,name,table=values;thunks(cstr(data,offset(name)),original or table);p+=20
    rva,length=struct.unpack_from('<II',data,opt+112+13*8)
    if rva:
        p=offset(rva)
        while any(values:=struct.unpack_from('<8I',data,p)):
            attributes,name,_,_,table,_,_,_=values
            if not attributes&1:name-=base;table-=base
            thunks(cstr(data,offset(name)),table);p+=32
    rva,length=struct.unpack_from('<II',data,opt+112)
    if rva:
        p=offset(rva);ordinal,functions,names,addresses,nameptr,_=struct.unpack_from('<IIIIII',data,p+16)
        for i in range(functions):
            address=struct.unpack_from('<I',data,offset(addresses)+i*4)[0]
            if address:exports.add('#'+str(ordinal+i))
            if rva<=address<rva+length:
                target=cstr(data,offset(address));module=target.rsplit('.',1)[0].lower();forward.append(module if module.endswith('.dll') else module+'.dll')
        for i in range(names):exports.add(cstr(data,offset(struct.unpack_from('<I',data,offset(nameptr)+i*4)[0])))
    return imports,exports,forward
def elf_needed(data):
    ph=struct.unpack_from('<Q',data,32)[0];count=struct.unpack_from('<H',data,56)[0];loads=[];dynamic=None
    for i in range(count):
        kind,_,off,va,_,size,_,_=struct.unpack_from('<IIQQQQQQ',data,ph+i*56)
        if kind==1:loads.append((va,size,off))
        if kind==2:dynamic=(off,size)
    if not dynamic:return []
    tags={};needed=[]
    for p in range(dynamic[0],sum(dynamic),16):
        tag,value=struct.unpack_from('<QQ',data,p)
        if not tag:break
        if tag==1:needed.append(value)
        tags[tag]=value
    if not needed:return []
    for va,size,off in loads:
        if va<=tags[5]<va+size:return [cstr(data,off+tags[5]-va+n) for n in needed]
    raise ValueError('Missing ELF string table')
def audit(files,require_m7=False,require_m8=False,require_alsa=False,require_fat_ntfs=False):
    assert not any(k.lower().endswith(('.pfx','.p12','.key')) for k in files),'Private signing material in payload'
    lower={k.lower():k for k in files};assert len(lower)==len(files),'Case-colliding paths'
    manifest=ET.fromstring(files['AppxManifest.xml']);ns={'p':'http://schemas.microsoft.com/appx/manifest/foundation/windows10'}
    assert not manifest.findall('p:Dependencies/p:PackageDependency',ns),'External framework dependency'
    assert manifest.find('p:Identity',ns).get('ProcessorArchitecture')=='x64'
    required=['Linux-Xbox.exe','resources.pri','Linux_Xbox.winmd','Assets/LinuxHomeSeed.img']
    required+=['Assets/LinuxGraphics/'+n for n in ['moco-wayland','moco-wayland-client','moco-desktop-app','moco-sessiond','headless-backend.so','libweston-10.so.0','libweston-desktop-10.so.0','libwayland-client.so.0','libwayland-server.so.0','libpixman-1.so.0','libxkbcommon.so.0','libdrm.so.2','libffi.so.8']]
    required+=['Assets/LinuxUserspace/'+n for n in ['busybox.elf','ld-musl-x86_64.so.1']]
    if require_m7:
        required+=['Assets/LinuxM7/'+n for n in ['m7-static.elf','program.elf','libneeded.so','liblate.so','libbroken.so','MUSL-COPYRIGHT']]
    if require_alsa:required+=['Assets/LinuxAlsa/libasound.so.2','Assets/LinuxAlsa/libasound.so.2.moco','Assets/LinuxAlsa/COPYING','Assets/LinuxAlsa/build.json']
    if require_fat_ntfs:required+=['Assets/LinuxKernel/config','Assets/LinuxKernel/features.json','Assets/LinuxKernel/source.lock.json','Assets/LinuxKernel/COPYING']
    for path in required:assert path in files,'Missing '+path
    if require_alsa:
        manifest=json.loads(files['Assets/LinuxAlsa/build.json'])
        records={entry['Name']:entry['Sha256'].lower() for entry in manifest['Files']}
        assert manifest['Version']=='1.2.13','Unexpected packaged ALSA build'
        for name in ('COPYING','libasound.so.2','libasound.so.2.moco'):
            assert records.get(name)==hashlib.sha256(files['Assets/LinuxAlsa/'+name]).hexdigest(),'Stale ALSA build manifest: '+name
        assert b'GNU LESSER GENERAL PUBLIC LICENSE' in files['Assets/LinuxAlsa/COPYING'],'Missing ALSA license text'
    if require_fat_ntfs:
        features=json.loads(files['Assets/LinuxKernel/features.json'])
        config=files['Assets/LinuxKernel/config'].decode('utf-8').splitlines()
        for name in ('FAT_FS','MSDOS_FS','VFAT_FS','NTFS3_FS','NTFS3_LZX_XPRESS','NLS_CODEPAGE_437','NLS_UTF8'):
            assert 'CONFIG_'+name+'=y' in config,'Missing built-in filesystem feature '+name
        assert features['ExternalKernelModules']==0,'External kernel module dependency'
        assert features['ConfigSha256'].lower()==hashlib.sha256(files['Assets/LinuxKernel/config']).hexdigest(),'Kernel config hash mismatch'
        assert features['SourceLockSha256'].lower()==hashlib.sha256(files['Assets/LinuxKernel/source.lock.json']).hexdigest(),'Kernel source lock mismatch'
    parsed={k.lower():pe(v) for k,v in files.items() if v[:2]==b'MZ' and k.lower().endswith(('.exe','.dll'))};system=set();local=set()
    for name,(imports,_,forward) in parsed.items():
        for dep in set(imports)|set(forward):
            if platform(dep):system.add(dep);continue
            assert dep in parsed,'Missing PE dependency '+dep+' from '+name
            local.add(dep)
            for symbol in imports.get(dep,[]):assert symbol in parsed[dep][1],f'Missing export {dep}!{symbol} used by {name}'
    # A bounded ELF32 diagnostic has its own exact-image verifier and no Linux
    # syscall sites. Every other ELF still requires the normal native profile.
    diagnostic_paths=('Assets/LinuxElf32/probe.elf','Assets/LinuxM41/probe.elf');diagnostics=0
    for diagnostic in diagnostic_paths:
        if diagnostic not in files:continue
        fixture=json.loads(files[str(Path(diagnostic).parent).replace('\\','/')+'/fixture.json'])
        data=files[diagnostic]
        assert fixture['Schema']=='moco-elf32-fixture-v1' and fixture['Class']==1 and fixture['Machine']==3
        assert fixture['MachineEmulation'] is False and fixture['LinuxSyscalls'] is False
        assert data[:7]==b'\x7fELF\1\1\1' and struct.unpack_from('<H',data,18)[0]==3
        assert fixture['Sha256']==hashlib.sha256(data).hexdigest().upper() and fixture['Bytes']==len(data)
        diagnostics+=1
    elf={Path(k).name:k for k,v in files.items() if v[:4]==b'\x7fELF' and k not in diagnostic_paths};profiles=0;fs_sites=0
    for name,path in elf.items():
        data=files[path];profile=files.get(path+'.moco',b'');assert len(profile)>=64 and profile[:8]==b'MOCOELF1','Missing profile '+path
        size,count=struct.unpack_from('<QQ',profile,8)
        assert size==len(data) and len(profile)==64+count*8 and profile[24:56]==hashlib.sha256(data).digest(),'Mismatched profile '+path
        version=struct.unpack_from('<Q',profile,56)[0]
        assert version in (0,1),'Unsupported instruction profile version '+path
        if require_m8:assert version==1,'M8 requires an FS instruction profile '+path
        entries=struct.unpack_from('<'+'Q'*count,profile,64)
        assert len(set(entries))==len(entries),'Duplicate instruction sites '+path
        fs_sites+=sum(bool(site>>63) for site in entries)
        for dep in elf_needed(data):assert dep in elf or dep=='libc.so','Missing ELF dependency '+dep
        profiles+=1
    assert len([k for k in files if '/licenses/' in k])>=7,'Missing licenses'
    return {'Architecture':'x64','ExternalPackageDependencies':0,'LocalPeDependencies':sorted(local),'WindowsPlatformDependencies':sorted(system),'ProfiledElfs':profiles,'ControlledElf32Fixtures':diagnostics,'SoftwareFsSites':fs_sites,'M8ProfilesRequired':require_m8,'AlsaRequired':require_alsa,'FatNtfsRequired':require_fat_ntfs,'Files':len(files)}
def blockmap(files):
    root=ET.fromstring(files['AppxBlockMap.xml']);ns={'b':'http://schemas.microsoft.com/appx/2010/blockmap'};count=0;covered=set()
    for node in root.findall('b:File',ns):
        name=node.get('Name').replace('\\','/');covered.add(name);data=files[name];assert int(node.get('Size'))==len(data)
        blocks=node.findall('b:Block',ns)
        for i,block in enumerate(blocks):assert base64.b64decode(block.get('Hash'))==hashlib.sha256(data[i*65536:(i+1)*65536]).digest(),'Block hash mismatch '+name
        assert len(blocks)==(len(data)+65535)//65536;count+=1
    assert set(files)-covered<=set(['AppxBlockMap.xml','AppxSignature.p7x','[Content_Types].xml','AppxMetadata/CodeIntegrity.cat']),'Uncovered payload files'
    return count
if __name__=='__main__':
    p=argparse.ArgumentParser();p.add_argument('payload');p.add_argument('--output',required=True);p.add_argument('--trim-runtime',action='store_true');p.add_argument('--require-m7',action='store_true');p.add_argument('--require-m8',action='store_true');p.add_argument('--require-alsa',action='store_true');p.add_argument('--require-fat-ntfs',action='store_true');a=p.parse_args();path=Path(a.payload)
    if path.is_dir():files={str(f.relative_to(path)).replace('\\','/'):f.read_bytes() for f in path.rglob('*') if f.is_file()}
    else:
        with zipfile.ZipFile(path) as z:
            assert len(set(z.namelist()))==len(z.namelist()),'Duplicate ZIP paths';files={n:z.read(n) for n in z.namelist()}
    if a.trim_runtime:
        assert path.is_dir(),'Trimming requires a staged directory'
        live=set();pending=['linux-xbox.exe'];byname={k.lower():k for k in files}
        while pending:
            name=pending.pop()
            if name in live or name not in byname:continue
            live.add(name);imports,_,forward=pe(files[byname[name]])
            pending.extend(n for n in set(imports)|set(forward) if not platform(n))
        for name in list(files):
            if '/' not in name and name.lower().endswith('.dll') and name.lower() not in live:
                target=(path/name).resolve();assert target.parent==path.resolve();target.unlink();del files[name]
    result=audit(files,a.require_m7,a.require_m8,a.require_alsa,a.require_fat_ntfs)
    result['M7AssetsRequired']=a.require_m7
    if 'AppxBlockMap.xml' in files:result['VerifiedBlockmapFiles']=blockmap(files)
    Path(a.output).write_text(json.dumps(result,indent=2),encoding='utf-8');print(json.dumps(result))
