/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "elf_dynamic.h"
#include "elf_stage.h"
#include <algorithm>
#include <cstring>
#include <map>
#include <set>
#include <new>
#include <stdexcept>
namespace moco { namespace uwp { namespace {
constexpr std::uint64_t Budget=60*1024*1024;
struct Ehdr { unsigned char ident[16]; std::uint16_t type,machine; std::uint32_t version; std::uint64_t entry,phoff,shoff; std::uint32_t flags; std::uint16_t ehsize,phentsize,phnum,shentsize,shnum,shstr; };
struct Phdr { std::uint32_t type,flags; std::uint64_t offset,vaddr,paddr,filesz,memsz,align; };
struct Dyn { std::int64_t tag; std::uint64_t value; };
struct Sym { std::uint32_t name; unsigned char info,other; std::uint16_t section; std::uint64_t value,size; };
struct Rela { std::uint64_t offset,info; std::int64_t addend; };
static_assert(sizeof(Ehdr)==64 && sizeof(Phdr)==56 && sizeof(Sym)==24 && sizeof(Rela)==24,"ELF64");
void Need(bool ok,int error=-8) { if(!ok) throw error; }
std::uint64_t Align(std::uint64_t n,std::uint64_t a) { Need(n<=UINT64_MAX-(a-1)); return (n+a-1)&~(a-1); }
template<class T> T At(const std::vector<unsigned char>& b,std::uint64_t at) { Need(at<=b.size() && sizeof(T)<=b.size()-at); T v; std::memcpy(&v,b.data()+at,sizeof(v)); return v; }
template<class T> void Put(std::vector<unsigned char>& b,std::size_t at,const T& v) { Need(at<=b.size() && sizeof(T)<=b.size()-at); std::memcpy(b.data()+at,&v,sizeof(v)); }
struct Object {
    ProfiledElf image; Ehdr header{}; std::vector<Phdr> loads; std::map<std::int64_t,std::uint64_t> tags;
    std::vector<std::string> needed; std::vector<Sym> symbols; std::vector<Rela> relocs;
    std::map<std::string,Sym> exports;
    std::vector<std::size_t> dependencies; std::string path,soname,runpath,interpreter;
    std::vector<Phdr> relro;
    std::uint64_t low=UINT64_MAX,high=0,bias=0; bool dynamic=false,hasTls=false;
    std::uint64_t Offset(std::uint64_t va,std::uint64_t size) const {
        for(const auto& p:loads) if(va>=p.vaddr && va-p.vaddr<=p.filesz && size<=p.filesz-(va-p.vaddr)) return p.offset+va-p.vaddr;
        throw -8;
    }
    bool Contains(std::uint64_t va,std::uint64_t size,unsigned flags) const {
        for(const auto& p:loads) if((p.flags&flags)==flags && va>=p.vaddr && va-p.vaddr<=p.memsz && size<=p.memsz-(va-p.vaddr)) return true;
        return false;
    }
    std::string String(std::uint64_t index) const {
        const auto table=tags.at(5),size=tags.at(10); Need(index<size && size<=1024*1024);
        const auto at=Offset(table+index,size-index); const auto first=reinterpret_cast<const char*>(image.bytes.data()+at);
        const auto end=static_cast<const char*>(std::memchr(first,0,static_cast<std::size_t>(size-index))); Need(end!=nullptr);
        return std::string(first,end);
    }
    std::uint64_t Tag(std::int64_t n) const { const auto it=tags.find(n); return it==tags.end()?0:it->second; }
};
Object Parse(const ProfiledElf& image,bool raw=false) {
    Need(image.bytes.size()>=64 && image.bytes.size()<=16*1024*1024 && image.sites.size()<=8192);
    Object o; o.image=image; o.header=At<Ehdr>(image.bytes,0); const auto& h=o.header;
    const unsigned char magic[]={0x7f,'E','L','F',2,1,1};
    Need(!std::memcmp(h.ident,magic,7) && h.machine==62 && h.version==1 && h.ehsize==64 && h.phentsize==56 && h.phnum && h.phnum<=128);
    Need(h.type==2 || h.type==3,-95); Need(h.phoff<=image.bytes.size() && h.phnum<=(image.bytes.size()-h.phoff)/56);
    Phdr dynamic{};
    for(unsigned i=0;i<h.phnum;++i) {
        const auto p=At<Phdr>(image.bytes,h.phoff+i*56);
        Need(p.offset<=image.bytes.size() && p.filesz<=image.bytes.size()-p.offset);
        if(p.type==2) { Need(!o.dynamic); o.dynamic=true; dynamic=p; }
        if(p.type==3) { Need(o.interpreter.empty() && p.filesz>1 && p.filesz<=256 && image.bytes[p.offset+p.filesz-1]==0); o.interpreter=std::string(reinterpret_cast<const char*>(image.bytes.data()+p.offset),static_cast<std::size_t>(p.filesz-1)); Need(o.interpreter==ProfiledInterpreter || (raw && o.interpreter==MuslInterpreter),-95); }
        if(p.type==7 && p.memsz) o.hasTls=true;
        if(p.type==0x6474e552) o.relro.push_back(p);
        if(p.type==0x6474e551) Need(!(p.flags&1),-95);
        if(p.type!=1 || !p.memsz) continue;
        Need(p.filesz<=p.memsz && !(p.flags&~7u) && (p.flags&4) && (p.flags&3)!=3,-95);
        Need(p.align<=65536 && (p.align<=1 || (!(p.align&(p.align-1)) && p.vaddr%p.align==p.offset%p.align)));
        Need(p.vaddr<UserMmu::UserEnd && p.memsz<UserMmu::UserEnd-p.vaddr && p.memsz<=Budget);
        const auto begin=p.vaddr&~std::uint64_t(4095),end=Align(p.vaddr+p.memsz,4096);
        for(const auto& old:o.loads) Need(begin>=Align(old.vaddr+old.memsz,4096) || end<=(old.vaddr&~std::uint64_t(4095)),-95);
        o.low=(std::min)(o.low,begin&~std::uint64_t(65535)); o.high=(std::max)(o.high,end); o.loads.push_back(p);
    }
    Need(!o.loads.empty() && o.high-o.low<=Budget);
    for(const auto& p:o.relro) if(p.memsz) Need(o.Contains(p.vaddr,p.memsz,4));
    if(o.dynamic && !raw) {
        Need(!o.hasTls,-95); // Dynamic TLS needs a loader-aware libc, not static musl's DTV.
        Need(dynamic.filesz>=16 && dynamic.filesz%16==0 && dynamic.filesz<=65536);
        Need(o.Offset(dynamic.vaddr,dynamic.filesz)==dynamic.offset);
        bool ended=false; std::vector<std::uint64_t> needed;
        for(std::uint64_t at=0;at<dynamic.filesz;at+=16) {
            auto d=At<Dyn>(image.bytes,dynamic.offset+at); if(!d.tag) { ended=true; break; }
            if(d.tag==1) { Need(needed.size()<16); needed.push_back(d.value); continue; }
            static const std::set<std::int64_t> supported{2,3,4,5,6,7,8,9,10,11,12,13,14,15,20,21,23,24,25,26,27,28,29,30,0x6ffffef5,0x6ffffff9,0x6ffffffb};
            Need(supported.count(d.tag)!=0,-95);
            Need(o.tags.emplace(d.tag,d.value).second);
        }
        Need(ended);
        // Fail closed for semantics not supplied by this source-port ABI.
        for(auto t:{16LL,17LL,18LL,19LL,22LL,32LL,33LL,35LL,36LL,37LL,0x6ffffff0LL,0x6ffffffcLL,0x6ffffffeLL}) Need(!o.tags.count(t),-95);
        Need(!(o.Tag(30)&~8ULL) && !(o.Tag(0x6ffffffb)&~0x8000001ULL),-95);
        Need(o.Tag(5) && o.Tag(10) && o.Tag(6) && o.Tag(11)==24 && o.Tag(4),-95);
        o.Offset(o.Tag(5),o.Tag(10)); const auto hash=o.Offset(o.Tag(4),8); const auto chains=At<std::uint32_t>(image.bytes,hash+4);
        const auto buckets=At<std::uint32_t>(image.bytes,hash);
        Need(chains && chains<=65536 && buckets && buckets<=65536); o.Offset(o.Tag(4),8+4ULL*(chains+buckets)); o.Offset(o.Tag(6),chains*24ULL);
        for(unsigned i=0;i<chains;++i) {
            auto s=At<Sym>(image.bytes,o.Offset(o.Tag(6)+i*24ULL,24)); Need(s.name<o.Tag(10));
            Need((s.info>>4)<=2 && !(s.other&~3u) && s.section!=0xfff2,-95);
            const auto name=o.String(s.name);
            if(s.section && s.section!=0xfff1) Need(o.Contains(s.value,s.size,0));
            o.symbols.push_back(s);
            if(s.section && (s.info>>4) && (s.other&3)!=1 && (s.other&3)!=2) o.exports.emplace(name,s);
        }
        for(auto n:needed) { auto name=o.String(n); Need(!name.empty() && name.size()<=255 && name.find('/')==std::string::npos && name!="." && name!=".."); o.needed.push_back(name); }
        if(o.Tag(14)) o.soname=o.String(o.Tag(14));
        if(o.Tag(29)) o.runpath=o.String(o.Tag(29));
        else if(o.Tag(15)) o.runpath=o.String(o.Tag(15));
        auto reloc=[&](std::uint64_t address,std::uint64_t size) {
            Need(size%24==0 && size<=1024*1024 && o.relocs.size()+size/24<=65536);
            for(std::uint64_t at=0;at<size;at+=24) o.relocs.push_back(At<Rela>(image.bytes,o.Offset(address+at,24)));
        };
        if(o.Tag(8)) { Need(o.Tag(9)==24); reloc(o.Tag(7),o.Tag(8)); }
        if(o.Tag(2)) { Need(o.Tag(20)==7,-95); reloc(o.Tag(23),o.Tag(2)); }
    } else if(!o.dynamic) Need(h.type==2 && o.interpreter.empty(),-95);
    if(o.dynamic && raw) {
        Need(dynamic.filesz>=16 && dynamic.filesz%16==0 && dynamic.filesz<=65536 && o.Offset(dynamic.vaddr,dynamic.filesz)==dynamic.offset);
        bool end=false;
        for(std::uint64_t i=0;i<dynamic.filesz;i+=16) { const auto d=At<Dyn>(image.bytes,dynamic.offset+i); if(!d.tag) { end=true; break; } Need(d.tag!=22,-95); }
        Need(end);
    }
    auto sites=image.sites; std::sort(sites.begin(),sites.end()); Need(std::adjacent_find(sites.begin(),sites.end())==sites.end());
    Need(o.dynamic || !sites.empty());
    for(auto encoded:sites) {
        const auto site=SiteAddress(encoded);Need(o.Contains(site,2,1));const auto at=o.Offset(site,2);
        if(encoded&FsSiteTag) {SoftwareFsInstruction d;Need(DecodeSoftwareFs(image.bytes.data()+at,(std::min)(std::size_t(15),image.bytes.size()-static_cast<std::size_t>(at)),d),-95);Need(o.Contains(site,d.length,1));}
        else Need(image.bytes[at]==15 && image.bytes[at+1]==5);
    }
    return o;
}
std::string Directory(const std::string& path) { const auto at=path.find_last_of('/'); return at==std::string::npos?".":(at==0?"/":path.substr(0,at)); }
std::vector<std::string> Search(const Object& o) {
    std::vector<std::string> paths;
    if(!o.runpath.empty()) {
        std::size_t begin=0;
        while(begin<=o.runpath.size()) {
            const auto end=o.runpath.find(':',begin); auto path=o.runpath.substr(begin,end-begin);
            if(path.compare(0,7,"$ORIGIN")==0 && (path.size()==7 || path[7]=='/')) path=Directory(o.path)+path.substr(7);
            Need(!path.empty() && path[0]=='/' && path.find('$')==std::string::npos && paths.size()<16,-95);
            paths.push_back(path); if(end==std::string::npos) break; begin=end+1;
        }
    }
    paths.push_back("/lib"); paths.push_back("/usr/lib"); return paths;
}
struct Segment { Phdr ph; std::vector<unsigned char> bytes; };
} // namespace
std::int64_t ValidateProfiledModule(const ProfiledElf& image,bool loader) {
    try { Parse(image,loader); return 0; } catch(int error) { return error; } catch(const std::bad_alloc&) { return -12; } catch(const std::out_of_range&) { return -8; }
}
std::int64_t InspectProfiledModule(const ProfiledElf& image,ModuleLayout& output) {
    try {
        const auto o=Parse(image,true); ModuleLayout m; m.image=image; m.low=o.low; m.high=o.high; m.entry=o.header.entry; m.type=o.header.type; m.phnum=o.header.phnum; m.interpreter=o.interpreter;
        for(const auto& p:o.loads) {
            m.segments.push_back({p.vaddr,p.memsz,p.offset,p.filesz,p.flags});
            if(o.header.phoff>=p.offset && o.header.phoff-p.offset<=p.filesz && std::uint64_t(m.phnum)*56<=p.filesz-(o.header.phoff-p.offset)) m.phdr=p.vaddr+o.header.phoff-p.offset;
        }
        Need(m.phdr && o.Offset(o.low,64)==0,-95);
        for(unsigned i=0;i<o.header.phnum;++i) {
            const auto p=At<Phdr>(image.bytes,o.header.phoff+i*56);
            if(p.type==2) m.dynamic=p.vaddr;
            if(p.type==7 && p.memsz) {
                Need(!m.tlsSize && p.filesz<=p.memsz && p.memsz<=1024*1024 && p.align && p.align<=65536 && !(p.align&(p.align-1)));
                Need(o.Offset(p.vaddr,p.filesz)==p.offset); m.tls=p.vaddr; m.tlsSize=p.memsz; m.tlsLength=p.filesz; m.tlsAlign=p.align;
            }
            if(p.type==0x6474e552) { m.relroStart=p.vaddr&~std::uint64_t(4095); m.relroEnd=(p.vaddr+p.memsz)&~std::uint64_t(4095); }
        }
        output=std::move(m); return 0;
    } catch(int e) { return e; } catch(const std::bad_alloc&) { return -12; }
}
std::int64_t PrepareMuslImage(const ProfiledElf& main,const ProfiledElf& interpreter,ProfiledElf& output) {
    try {
        ModuleLayout app,ldso; auto error=InspectProfiledModule(main,app); if(error) return error;
        const bool direct=interpreter.bytes.empty();
        if(direct) ldso=app; else { error=InspectProfiledModule(interpreter,ldso); if(error) return error; }
        Need((direct || app.interpreter==MuslInterpreter) && ldso.type==3 && ldso.interpreter.empty() && ldso.dynamic && ldso.entry,-95);
        const auto low=app.type==3?0x50000000ULL:app.low; Need(low>=app.low);
        const auto appBias=low-app.low, ldsoBias=direct?appBias:Align(app.high+appBias,65536)-ldso.low;
        const auto headers=Align(ldso.high+ldsoBias,65536); Need(headers-low<Budget,-12);
        const auto count=(direct?0:app.segments.size())+ldso.segments.size()+1; Need(count<=128);
        const auto bytes=Align(64+count*56,4096); ProfiledElf next;next.fsProfiled=app.image.fsProfiled && ldso.image.fsProfiled; next.bytes.resize(static_cast<std::size_t>(bytes));
        auto h=At<Ehdr>(main.bytes,0); h.type=2; h.entry=ldso.entry+ldsoBias; h.phoff=64; h.phnum=static_cast<std::uint16_t>(count); h.shoff=0; h.shnum=h.shentsize=h.shstr=0; Put(next.bytes,0,h);
        Phdr table{1,4,0,headers,headers,bytes,bytes,4096}; Put(next.bytes,64,table); std::size_t index=1;
        auto append=[&](const ModuleLayout& m,std::uint64_t bias) {
            for(const auto& s:m.segments) {
                const auto at=Align(next.bytes.size(),4096)+(s.address&4095); Need(at+s.fileSize<=Budget,-12);
                next.bytes.resize(static_cast<std::size_t>(at)); next.bytes.insert(next.bytes.end(),m.image.bytes.begin()+static_cast<std::size_t>(s.offset),m.image.bytes.begin()+static_cast<std::size_t>(s.offset+s.fileSize));
                Phdr p{1,s.flags,at,s.address+bias,s.address+bias,s.fileSize,s.size,4096}; Put(next.bytes,64+index++*56,p);
            }
            for(auto site:m.image.sites) next.sites.push_back(site+bias);
        };
        if(!direct) append(app,appBias); append(ldso,ldsoBias); Need(!next.sites.empty());
        next.auxEntry=app.entry+appBias; next.auxPhdr=app.phdr+appBias; next.auxPhnum=app.phnum; next.auxBase=ldsoBias;
        StagedElf staged; error=StageElf(next.bytes.data(),next.bytes.size(),staged); if(error) return error;
        output=std::move(next); return 0;
    } catch(int e) { return e; } catch(const std::bad_alloc&) { return -12; }
}
std::int64_t LinkProfiledModules(const ProfiledElf& main,const std::string& path,
    const std::function<std::int64_t(const std::string&,ProfiledElf&)>& read,ProfiledElf& output) {
    try {
        std::vector<Object> objects; objects.reserve(16); objects.push_back(Parse(main)); objects[0].path=path;
        if(!objects[0].dynamic) { auto next=main; output=std::move(next); return 0; }
        Need(objects[0].Contains(objects[0].header.entry,1,1));
        std::map<std::string,std::size_t> names; if(!objects[0].soname.empty()) names[objects[0].soname]=0;
        std::size_t sourceBytes=main.bytes.size();
        for(std::size_t i=0;i<objects.size();++i) for(const auto& name:objects[i].needed) {
            auto known=names.find(name); std::size_t index;
            if(known!=names.end()) index=known->second;
            else {
                Need(objects.size()<16,-12); ProfiledElf image; std::string resolved; std::int64_t status=-2;
                for(const auto& directory:Search(objects[i])) { resolved=directory+"/"+name; Need(resolved.size()<=4080,-36); status=read(resolved,image); if(status!=-2) break; }
                if(status) throw static_cast<int>(status);
                auto object=Parse(image); Need(object.header.type==3 && object.dynamic && object.interpreter.empty(),-95);
                Need(object.soname.empty() || object.soname==name);
                Need(object.image.bytes.size()<=Budget-sourceBytes,-12); sourceBytes+=object.image.bytes.size();
                object.path=resolved; index=objects.size(); objects.push_back(std::move(object)); names[name]=index;
            }
            objects[i].dependencies.push_back(index);
        }
        const auto low=objects[0].header.type==3?0x50000000ULL:objects[0].low;
        Need(low>=65536); std::uint64_t cursor=low; std::vector<Segment> segments;
        for(auto& o:objects) {
            o.bias=cursor-o.low; Need(cursor>=o.low);
            for(auto p:o.loads) {
                p.vaddr+=o.bias; p.paddr=p.vaddr; Segment s{p,{}}; s.bytes.resize(static_cast<std::size_t>(p.memsz));
                std::memcpy(s.bytes.data(),o.image.bytes.data()+p.offset,static_cast<std::size_t>(p.filesz)); segments.push_back(std::move(s));
            }
            cursor=Align(o.high+o.bias,65536); Need(cursor-low<=Budget,-12);
        }
        auto memory=[&](std::uint64_t address,std::uint64_t size,unsigned flags)->unsigned char* {
            for(auto& s:segments) if((s.ph.flags&flags)==flags && address>=s.ph.vaddr && address-s.ph.vaddr<=s.ph.memsz && size<=s.ph.memsz-(address-s.ph.vaddr)) return s.bytes.data()+static_cast<std::size_t>(address-s.ph.vaddr);
            throw -8;
        };
        struct Definition { std::size_t module; Sym symbol; bool found; };
        auto lookup=[&](std::size_t owner,std::size_t number,bool copy)->Definition {
            auto& o=objects[owner]; Need(number<o.symbols.size()); const auto s=o.symbols[number]; const auto name=o.String(s.name);
            Need((s.info&15)!=6 && (s.info&15)!=10,-95);
            if(!copy && s.section && ((s.info>>4)==0 || (s.other&3))) return {owner,s,true};
            for(std::size_t j=0;j<objects.size();++j) if(!copy || j!=owner) {
                const auto found=objects[j].exports.find(name); if(found==objects[j].exports.end()) continue;
                const auto candidate=found->second; Need((candidate.info&15)!=6 && (candidate.info&15)!=10,-95); return {j,candidate,true};
            }
            Need((s.info>>4)==2,-2); return {0,{},false};
        };
        std::set<std::uint64_t> targets;
        for(unsigned pass=0;pass<2;++pass) for(std::size_t i=0;i<objects.size();++i) for(const auto& r:objects[i].relocs) {
            const auto type=static_cast<std::uint32_t>(r.info),number=static_cast<std::uint32_t>(r.info>>32); if(!type) continue;
            if((type==5)!=(pass==1)) continue;
            Need(type==1 || type==2 || type==5 || type==6 || type==7 || type==8 || type==10 || type==11,-95);
            auto& o=objects[i]; const auto address=o.bias+r.offset; Need(address>=o.bias && targets.insert(address).second);
            std::uint64_t value=0; Definition definition{};
            if(type==8) { Need(!number); value=o.bias+static_cast<std::uint64_t>(r.addend); }
            else { definition=lookup(i,number,type==5); if(definition.found) value=definition.symbol.value+(definition.symbol.section==0xfff1?0:objects[definition.module].bias); }
            if(type==5) {
                Need(i==0 && definition.found); const auto count=o.symbols[number].size; Need(count && count<=definition.symbol.size);
                std::memcpy(memory(address,count,2),memory(value,count,4),static_cast<std::size_t>(count)); continue;
            }
            if(type==1 || type==2 || type==10 || type==11) value+=static_cast<std::uint64_t>(r.addend);
            if(type==2) value-=address;
            if(type==2 || type==11) Need(static_cast<std::int64_t>(value)>=INT32_MIN && static_cast<std::int64_t>(value)<=INT32_MAX,-75);
            if(type==10) Need(value<=UINT32_MAX,-75);
            const auto size=(type==2 || type==10 || type==11)?4u:8u; std::memcpy(memory(address,size,2),&value,size);
        }
        // This ABI performs constructors before its freestanding entry and hands
        // rtld_fini in RDX to the source-port CRT. Dynamic TLS is rejected above.
        std::vector<unsigned char> code; std::vector<std::size_t> order; std::set<std::size_t> visited;
        std::function<void(std::size_t)> visit=[&](std::size_t i) { if(!visited.insert(i).second) return; for(auto j:objects[i].dependencies) visit(j); order.push_back(i); }; visit(0);
        auto emit=[&](std::initializer_list<unsigned char> bytes) { code.insert(code.end(),bytes); };
        auto word=[&](std::uint64_t v) { const auto at=code.size(); code.resize(at+8); Put(code,at,v); };
        auto call=[&](std::uint64_t address) { bool executable=false; for(const auto& o:objects) if(address>=o.bias && o.Contains(address-o.bias,1,1)) executable=true; Need(executable); emit({0x48,0xb8}); word(address); emit({0xff,0xd0}); };
        auto array=[&](const Object& o,int tag,int sizeTag,bool reverse) {
            const auto size=o.Tag(sizeTag); Need(size%8==0 && size<=8192); if(!size) return;
            auto data=memory(o.bias+o.Tag(tag),size,4);
            for(std::uint64_t n=0;n<size;n+=8) { std::uint64_t address; std::memcpy(&address,data+(reverse?size-8-n:n),8); if(address && address!=UINT64_MAX) call(address); }
        };
        const auto entry=cursor; emit({0x49,0x89,0xe4}); // mov r12,rsp; aligned original Linux stack
        for(auto i:order) { const auto& o=objects[i]; if(o.Tag(12)) call(o.bias+o.Tag(12)); array(o,25,27,false); }
        emit({0x4c,0x89,0xe4,0x48,0xba}); const auto finiFixup=code.size(); word(0);
        emit({0x48,0xb8}); word(objects[0].bias+objects[0].header.entry); emit({0xff,0xe0});
        const auto fini=entry+code.size(); emit({0x48,0x83,0xec,8});
        for(auto it=order.rbegin();it!=order.rend();++it) { const auto& o=objects[*it]; array(o,26,28,true); if(o.Tag(13)) call(o.bias+o.Tag(13)); }
        emit({0x48,0x83,0xc4,8,0xc3}); Put(code,finiFixup,fini);
        Segment startup{}; startup.ph={1,5,0,entry,entry,code.size(),Align(code.size(),4096),4096}; startup.bytes=std::move(code); startup.bytes.resize(static_cast<std::size_t>(startup.ph.memsz)); segments.push_back(std::move(startup)); cursor=Align(entry+segments.back().ph.memsz,4096);
        Need(segments.size()+1<=128 && cursor-low<Budget,-12);
        // Seal full GNU_RELRO pages after relocation, splitting existing load
        // segments rather than creating overlapping maps in StageElf.
        for(const auto& o:objects) for(const auto& relro:o.relro) {
            Need(relro.vaddr<=UINT64_MAX-relro.memsz);
            const auto begin=(o.bias+relro.vaddr)&~std::uint64_t(4095),end=(o.bias+relro.vaddr+relro.memsz)&~std::uint64_t(4095);
            if(begin==end) continue;
            Need(end>begin); std::vector<Segment> split;
            for(auto& s:segments) {
                const auto first=s.ph.vaddr,last=first+s.ph.memsz;
                std::vector<std::uint64_t> cuts{first,last}; if(begin>first && begin<last) cuts.push_back(begin); if(end>first && end<last) cuts.push_back(end);
                std::sort(cuts.begin(),cuts.end());
                for(std::size_t j=1;j<cuts.size();++j) {
                    auto ph=s.ph; ph.vaddr=ph.paddr=cuts[j-1]; ph.memsz=ph.filesz=cuts[j]-cuts[j-1]; if(ph.vaddr>=begin && ph.vaddr<end) ph.flags&=~2u;
                    Segment part{ph,{}}; part.bytes.assign(s.bytes.begin()+static_cast<std::size_t>(cuts[j-1]-first),s.bytes.begin()+static_cast<std::size_t>(cuts[j]-first)); split.push_back(std::move(part));
                }
            }
            segments.swap(split);
        }
        Need(segments.size()+1<=128,-12);
        // A normal ET_EXEC envelope reuses StageElf, native RX sealing, syscall
        // patching, exception tables, fork banks and failed-exec rollback.
        const auto headers=cursor; const auto headerSize=Align(64+(segments.size()+1)*56,4096);
        Ehdr h=objects[0].header; h.type=2; h.entry=entry; h.phoff=64; h.shoff=0; h.phnum=static_cast<std::uint16_t>(segments.size()+1); h.shentsize=h.shnum=h.shstr=0;
        ProfiledElf linked;linked.fsProfiled=std::all_of(objects.begin(),objects.end(),[](const Object& object) {return object.image.fsProfiled;}); linked.bytes.resize(static_cast<std::size_t>(headerSize)); Put(linked.bytes,0,h);
        linked.auxEntry=objects[0].bias+objects[0].header.entry; linked.auxPhnum=objects[0].header.phnum;
        const auto originalPhdr=objects[0].header.phoff;
        for(const auto& p:objects[0].loads) if(originalPhdr>=p.offset && originalPhdr-p.offset<=p.filesz && std::uint64_t(linked.auxPhnum)*56<=p.filesz-(originalPhdr-p.offset)) linked.auxPhdr=objects[0].bias+p.vaddr+originalPhdr-p.offset;
        Need(linked.auxPhdr!=0,-95);
        Phdr metadata{1,4,0,headers,headers,headerSize,headerSize,4096}; Put(linked.bytes,64,metadata);
        for(std::size_t i=0;i<segments.size();++i) {
            auto& s=segments[i]; s.ph.offset=Align(linked.bytes.size(),4096)+(s.ph.vaddr&4095); s.ph.filesz=s.bytes.size();
            Need(s.ph.offset+s.bytes.size()<=Budget,-12); linked.bytes.resize(static_cast<std::size_t>(s.ph.offset)); linked.bytes.insert(linked.bytes.end(),s.bytes.begin(),s.bytes.end()); Put(linked.bytes,120+i*56,s.ph);
        }
        for(const auto& o:objects) for(auto site:o.image.sites) linked.sites.push_back(o.bias+site);
        Need(!linked.sites.empty() && linked.sites.size()<=8192); std::sort(linked.sites.begin(),linked.sites.end());
        StagedElf staged; const auto result=StageElf(linked.bytes.data(),linked.bytes.size(),staged); if(result) throw static_cast<int>(result);
        output=std::move(linked); return 0;
    } catch(int error) { return error; } catch(const std::bad_alloc&) { return -12; } catch(const std::out_of_range&) { return -8; }
}
} }
