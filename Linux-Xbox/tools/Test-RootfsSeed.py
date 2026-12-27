import hashlib,json,struct,sys
from pathlib import Path
from minix_rootfs import MinixImage
from m6_package_audit import elf_needed
def sha(b):return hashlib.sha256(b).hexdigest().upper()
def check(data,meta,loader=None):
    assert len(data)==meta['SeedBytes']==64*1024*1024 and sha(data)==meta['SeedSha256']
    assert meta['Schema']=='moco-rootfs-v1' and meta['Architecture']=='x86_64' and not meta['MachineEmulation']
    image=MinixImage(data);assert image.read('/etc/moco-rootfs-release').startswith(b'moco-rootfs-v1\nalpine\n3.25.1\n')
    assert b'ID=alpine' in image.read('/etc/os-release')
    original='lib/ld-musl-x86_64.so.1'
    for name,digest in meta['UpstreamFiles'].items():
        path='usr/lib/moco/upstream-ld-musl-x86_64.so.1' if name==original else name
        assert sha(image.read(path))==digest,'Vendor file changed: '+name
    assert sha(image.read(original))==meta['RuntimeLoaderSha256']
    if loader is not None:assert image.read(original)==loader,'Runtime overlay differs from packaged loader'
    elf=0;sites=0;dependencies=0
    for path,ino in image.tree().items():
        mode=image.inode(ino)[0]
        if mode&0xf000!=0x8000:continue
        content=image.content(ino)
        if content[:4]!=b'\x7fELF':continue
        assert content[4:6]==b'\x02\x01' and struct.unpack_from('<H',content,18)[0]==62
        profile=image.read(path+'.moco');assert profile[:8]==b'MOCOELF1' and profile[24:56]==hashlib.sha256(content).digest()
        size,count=struct.unpack_from('<QQ',profile,8);assert size==len(content) and count<=8192 and len(profile)==64+count*8
        entries=struct.unpack_from('<'+'Q'*count,profile,64);assert len(set(entries))==count
        for needed in elf_needed(content):
            found=False
            for directory in ('lib','usr/lib','usr/local/lib'):
                try:target=image.read(directory+'/'+needed);sidecar=image.read(directory+'/'+needed+'.moco')
                except KeyError:continue
                assert target[:4]==b'\x7fELF' and sidecar[24:56]==hashlib.sha256(target).digest();found=True;break
            assert found,'Missing rootfs ELF dependency '+needed
            dependencies+=1
        elf+=1;sites+=count
    assert elf>=18 and sites>1556
    for alias in ('bin/sh','bin/cat','bin/ls','usr/bin/sha256sum'):assert image.read(alias+'.moco')==image.read('bin/busybox.moco')
    return dict(VendorFiles=len(meta['UpstreamFiles']),ProfiledElfs=elf,InstructionSites=sites,ElfDependencies=dependencies)
if __name__=='__main__':
    p=Path(sys.argv[1]);m=json.loads((p/'rootfs.json').read_text(encoding='utf-8-sig'));r=check((p/'LinuxRootfsSeed.img').read_bytes(),m);print('PASS: independent Minix seed, vendor bytes, native ELF profiles and loader overlay',r)
