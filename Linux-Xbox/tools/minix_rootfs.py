"""Read-only Minix v3 reader for independent seed/package validation."""
import posixpath,struct
class MinixImage:
    def __init__(self,data):
        self.data=data;s=1024
        self._contents={};self._directories={}
        self.ninodes=struct.unpack_from('<I',data,s)[0]
        self.imap,self.zmap=struct.unpack_from('<HH',data,s+6)
        self.shift=struct.unpack_from('<H',data,s+12)[0]
        assert struct.unpack_from('<H',data,s+24)[0]==0x4d5a
        self.block=struct.unpack_from('<H',data,s+28)[0];assert self.block==1024 and self.shift==0
        self.table=(2+self.imap+self.zmap)*self.block
    def inode(self,n):
        assert 0<n<=self.ninodes
        off=self.table+(n-1)*64;mode=struct.unpack_from('<H',self.data,off)[0];size=struct.unpack_from('<I',self.data,off+8)[0];zones=struct.unpack_from('<10I',self.data,off+24)
        return mode,size,zones
    def content(self,n):
        if n in self._contents:return self._contents[n]
        mode,size,zones=self.inode(n);assert size<=64*1024*1024
        per=self.block//4
        def indirect(zone,index):
            assert 0<=index<per
            return struct.unpack_from('<I',self.data,zone*self.block+index*4)[0] if zone else 0
        out=bytearray()
        for i in range((size+self.block-1)//self.block):
            if i<7:z=zones[i]
            elif i<7+per:z=indirect(zones[7],i-7)
            else:
                k=i-7-per;assert k<per*per
                z=indirect(indirect(zones[8],k//per),k%per)
            if z:assert z*self.block+self.block<=len(self.data)
            out+=self.data[z*self.block:(z+1)*self.block] if z else bytes(self.block)
        self._contents[n]=bytes(out[:size]);return self._contents[n]
    def entries(self,n):
        if n in self._directories:return self._directories[n]
        assert self.inode(n)[0]&0xf000==0x4000
        data=self.content(n);out={}
        for off in range(0,len(data),64):
            ino=struct.unpack_from('<I',data,off)[0]
            if ino:
                name=data[off+4:off+64].split(b'\0')[0].decode();out[name]=ino
        self._directories[n]=out;return out
    def lookup(self,path,follow=True,depth=0):
        assert depth<40
        parts=posixpath.normpath('/'+path.lstrip('/')).strip('/').split('/');current=1;walked=[]
        if parts==['']:return 1
        for i,part in enumerate(parts):
            current=self.entries(current)[part];mode=self.inode(current)[0]
            if mode&0xf000==0xa000 and (follow or i<len(parts)-1):
                target=self.content(current).decode();base=target if target.startswith('/') else '/'.join(walked+[target]);return self.lookup(posixpath.join(base,*parts[i+1:]),follow,depth+1)
            walked.append(part)
        return current
    def read(self,path):return self.content(self.lookup(path))
    def tree(self,n=1,prefix=''):
        out={}
        for name,ino in self.entries(n).items():
            if name in ('.','..'):continue
            path=prefix+name;out[path]=ino
            if self.inode(ino)[0]&0xf000==0x4000:out.update(self.tree(ino,path+'/'))
        return out
