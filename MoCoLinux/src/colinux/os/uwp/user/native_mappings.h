/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include "native_fs_probe.h"
#include "native_region.h"
#include "native_proc_maps.h"
#include "user_address_space.h"
#include <algorithm>
#include <array>
#include <memory>
#include <cstring>

namespace moco { namespace uwp {
// Backing identity is shared by inherited MAP_SHARED banks. CPU execution is
// cooperative; publish before switching banks, materialize on activation.
struct NativeSharedMapping {
    explicit NativeSharedMapping(std::size_t size):bytes(size) {}
    std::vector<unsigned char> bytes;
    std::shared_ptr<UserMappedFile> file;
    std::shared_ptr<NativeSection> section;
    std::vector<unsigned char> shadow;
    std::uint64_t fileSize=0;
    static auto& Files() { static std::vector<std::weak_ptr<NativeSharedMapping>> files; return files; }
    static std::int64_t FlushFiles() {
        auto& files=Files();
        for(auto i=files.begin();i!=files.end();) {
            if(auto f=i->lock()) { const auto e=f->Flush(); if(e) return e; ++i; }
            else i=files.erase(i);
        }
        return 0;
    }
    static std::int64_t ReloadFiles() {
        for(auto& item:Files()) if(auto f=item.lock()) { const auto e=f->Reload(); if(e) return e; }
        return 0;
    }
    std::int64_t Flush() {
        const auto data=static_cast<const unsigned char*>(section->Data());
        for(std::size_t start=0;start<shadow.size();) {
            const auto end=(std::min)(shadow.size(),start+4096);
            if(std::memcmp(data+start,shadow.data()+start,end-start)) {
                const auto n=file->Write(start,data+start,end-start);
                if(n<0) return n;
                if(n!=static_cast<std::int64_t>(end-start)) return -5;
                std::memcpy(shadow.data()+start,data+start,end-start);
            }
            start=end;
        }
        return 0;
    }
    std::int64_t Reload() {
        std::uint64_t size=0; const auto error=file->Size(size); if(error) return error;
        if(size>NativeSection::Limit) return -27;
        const auto needed=(size+4095)&~std::uint64_t(4095);
        std::size_t used=0;
        for(auto& item:Files()) if(auto f=item.lock()) used+=f->section->Committed();
        if(needed>section->Committed() && needed-section->Committed()>NativeSection::Limit-used) return -12;
        std::vector<unsigned char> next(static_cast<std::size_t>(size));
        for(std::size_t done=0;done<next.size();) {
            const auto n=file->Read(done,next.data()+done,(std::min)(std::size_t(65536),next.size()-done));
            if(n<0) return n;
            if(!n) return -5;
            done+=static_cast<std::size_t>(n);
        }
        if(!section->Commit(static_cast<std::size_t>(size))) return -12;
        auto data=static_cast<unsigned char*>(section->Data());
        if(size) std::memcpy(data,next.data(),static_cast<std::size_t>(size));
        if(size!=fileSize && size<section->Committed()) std::memset(data+size,0,section->Committed()-static_cast<std::size_t>(size));
        shadow.swap(next); fileSize=size; return 0;
    }
};
// Per-execution anonymous CPU mappings. No address-space isolation or W+X.
class NativeMappings final : public UserAddressSpace {
    struct Mapping {
        std::unique_ptr<NativeRegion> region;
        std::vector<unsigned char> present;
        std::shared_ptr<NativeSharedMapping> shared, file;
        std::shared_ptr<const ModuleLayout> module;
        std::uint64_t fileOffset=0,fileSize=0;
        std::vector<NativeRegion::Access> fileAccess;
        bool mayWrite=false;
    };
    std::vector<Mapping> mappings_;
    std::size_t allocated_ = 0;
    bool retained_ = false;
    void* moduleHandler_=nullptr; void* moduleCookie_=nullptr;
    static bool Present(const Mapping& mapping) {
        return std::find(mapping.present.begin(), mapping.present.end(), 1) != mapping.present.end();
    }
    static bool Length(std::uint64_t address, std::uint64_t length, std::uint64_t& rounded) {
        if (address % 4096 || !length || length > 64 * 1024 * 1024) return false;
        rounded = (length + 4095) & ~std::uint64_t(4095);
        return address <= UINT64_MAX - rounded;
    }
    static bool Access(unsigned protection, NativeRegion::Access& access) {
        switch (protection) {
        case 0: access = NativeRegion::Access::None; return true;
        case 1: access = NativeRegion::Access::Read; return true;
        case 2: case 3: access = NativeRegion::Access::ReadWrite; return true;
        // Executable anonymous mappings need instruction profiling/registration.
        default: return false;
        }
    }
    static bool Range(const Mapping& m, std::uint64_t address, std::size_t size, std::size_t& offset) {
        if (!Present(m)) return false;
        const auto base = reinterpret_cast<std::uintptr_t>(m.region->Base());
        if (address < base || address - base > m.region->Size() || size > m.region->Size() - (address - base)) return false;
        offset = static_cast<std::size_t>(address - base);
        if (size) for (auto p = offset / 4096; p <= (offset + size - 1) / 4096; ++p)
            if (!m.present[p]) return false;
        return true;
    }
public:
    struct FrozenMapping {
        NativeRegion::Image region; std::vector<unsigned char> present;
        std::shared_ptr<NativeSharedMapping> shared, file;
        std::shared_ptr<const ModuleLayout> module;
        std::uint64_t fileOffset=0,fileSize=0;
        std::vector<NativeRegion::Access> fileAccess;
        bool mayWrite=false;
    };
    struct Image { std::vector<FrozenMapping> mappings; };
    bool SignalStack(std::uint64_t address,std::uint64_t size)const {for(const auto& m:mappings_){const auto base=reinterpret_cast<std::uintptr_t>(m.region->Base());if(m.file||m.module||address<base||address-base>m.region->Size()||size>m.region->Size()-(address-base))continue;for(auto p=(address-base)/4096;p<=(address-base+size-1)/4096;++p)if(!m.present[p]||m.region->ProcAccess()[p]!=NativeRegion::Access::ReadWrite)return false;return true;}return false;}
    bool MappedAddress(std::uint64_t address)const{for(const auto& m:mappings_){const auto base=reinterpret_cast<std::uintptr_t>(m.region->Base());if(address>=base&&address-base<m.region->Size())return m.present[(address-base)/4096]!=0;}return false;}
    void ProcMaps(NativeProcMaps& out)const {for(const auto& m:mappings_)ProcMappingMaps(reinterpret_cast<std::uintptr_t>(m.region->Base()),m.file?m.fileAccess:m.region->ProcAccess(),m.present,bool(m.shared),m.file?m.file->file:nullptr,m.fileOffset,m.module,out);}
    static void ProcMaps(const Image& image,NativeProcMaps& out){for(const auto& m:image.mappings)ProcMappingMaps(m.region.address,m.file?m.fileAccess:m.region.access,m.present,bool(m.shared),m.file?m.file->file:nullptr,m.fileOffset,m.module,out);}
    std::uint64_t ProcBytes()const {std::uint64_t n=0;for(const auto& m:mappings_)n+=4096*std::count(m.present.begin(),m.present.end(),1);return n;}
private:
    static std::int64_t Validate(const Image& image, std::size_t& total) {
        total = 0;
        if (image.mappings.size() > 256) return -22;
        for (std::size_t i = 0; i < image.mappings.size(); ++i) {
            const auto& frozen = image.mappings[i]; const auto& region = frozen.region;
            const auto size = region.bytes.size();
            if (!region.address || region.address < 65536 || region.address % (frozen.file ? 4096 : 65536) || !size || size % 4096 ||
                size > 64 * 1024 * 1024 - total || size > UINTPTR_MAX - region.address ||
                region.access.size() != size / 4096 || frozen.present.size() != region.access.size() ||
                (frozen.shared && !frozen.file && frozen.shared->bytes.size()!=size) ||
                (frozen.file && (!frozen.file->section || frozen.fileOffset%4096 || frozen.fileOffset>NativeSection::Limit || size>NativeSection::Limit-frozen.fileOffset || frozen.fileAccess.size()!=size/4096 || (frozen.shared && frozen.shared!=frozen.file)))) return -22;
            bool any = false;
            for (std::size_t page = 0; page < frozen.present.size(); ++page) {
                const auto access = region.access[page];
                if (frozen.present[page] > 1 || (!frozen.present[page] && access != NativeRegion::Access::None && !(frozen.module && page*4096>=frozen.module->high-frozen.module->low)) ||
                    (access != NativeRegion::Access::None && access != NativeRegion::Access::Read &&
                    access != NativeRegion::Access::ReadWrite && !(frozen.module && access==NativeRegion::Access::ExecuteRead))) return -22;
                any = any || frozen.present[page] != 0;
            }
            if (!any) return -22;
            for (std::size_t j = 0; j < i; ++j) {
                const auto& other = image.mappings[j].region;
                if (region.address < other.address + other.bytes.size() && other.address < region.address + size) return -22;
            }
            total += size;
        }
        return 0;
    }
    static void Publish(const Mapping& mapping,const NativeRegion::Image& region) {
        if (!mapping.shared || mapping.file) return;
        for (std::size_t page=0;page<mapping.present.size();++page) if(mapping.present[page])
            std::copy_n(region.bytes.data()+page*4096,4096,mapping.shared->bytes.data()+page*4096);
    }
    static NativeRegion::Image Resolve(const FrozenMapping& frozen) {
        auto image=frozen.region;
        if(frozen.shared && !frozen.file) for(std::size_t page=0;page<frozen.present.size();++page) if(frozen.present[page])
            std::copy_n(frozen.shared->bytes.data()+page*4096,4096,image.bytes.data()+page*4096);
        if(frozen.file) {
            const auto size=frozen.file->fileSize;
            if(!frozen.shared && size!=frozen.fileSize) {
                const auto oldEnd=frozen.fileSize>frozen.fileOffset ? (std::min)(std::uint64_t(image.bytes.size()),frozen.fileSize-frozen.fileOffset) : 0;
                const auto newEnd=size>frozen.fileOffset ? (std::min)(std::uint64_t(image.bytes.size()),size-frozen.fileOffset) : 0;
                if(newEnd>oldEnd) std::memcpy(image.bytes.data()+oldEnd,static_cast<unsigned char*>(frozen.file->section->Data())+frozen.fileOffset+oldEnd,static_cast<std::size_t>(newEnd-oldEnd));
                if(newEnd<image.bytes.size()) std::fill(image.bytes.begin()+static_cast<std::size_t>(newEnd),image.bytes.end(),static_cast<unsigned char>(0));
            }
            const auto end=(size+4095)&~std::uint64_t(4095);
            for(std::size_t page=0;page<image.access.size();++page)
                image.access[page]=frozen.present[page] && frozen.fileOffset+page*4096<end ? frozen.fileAccess[page] : NativeRegion::Access::None;
        }
        return image;
    }
    static std::vector<NativeRegion::Image> Resolve(const Image& image) {
        std::vector<NativeRegion::Image> result; result.reserve(image.mappings.size());
        for(const auto& mapping:image.mappings) result.push_back(Resolve(mapping));
        return result;
    }
    static void SetFile(Mapping& m,const FrozenMapping& f) {
        m.shared=f.shared; m.file=f.file; m.module=f.module; m.fileOffset=f.fileOffset; m.fileSize=f.file ? f.file->fileSize : 0;
        m.fileAccess=f.fileAccess; m.mayWrite=f.mayWrite;
    }
    std::int64_t UpdateFileViews() {
        for(auto& m:mappings_) if(m.file && Present(m)) {
            FrozenMapping f; f.present=m.present; f.shared=m.shared; f.file=m.file;
            f.fileOffset=m.fileOffset; f.fileSize=m.fileSize; f.fileAccess=m.fileAccess;
            if(!m.region->Capture(f.region)) return -5;
            const auto image=Resolve(f);
            if(!m.region->Install(image)) return -13;
            m.fileSize=m.file->fileSize;
        }
        return 0;
    }
public:
    void ModuleHandler(void* handler,void* cookie) { moduleHandler_=handler; moduleCookie_=cookie; }
    bool ConfigureModule(NativeRegion& region,const ModuleLayout& module) {
        std::vector<std::pair<std::uint64_t,std::uint64_t>> ranges;
        const auto bias=reinterpret_cast<std::uintptr_t>(region.Base())-module.low;
        for(const auto& segment:module.segments) if(segment.flags&1) ranges.push_back({bias+segment.address,bias+segment.address+segment.size});
        return region.RegisterModule(ranges,static_cast<std::size_t>(module.high-module.low),moduleHandler_,moduleCookie_);
    }
    bool ModuleCode(std::uint64_t address) const {
        for(const auto& m:mappings_) if(m.module) {
            const auto base=reinterpret_cast<std::uintptr_t>(m.region->Base());
            if(address>=base && address-base<m.module->high-m.module->low && m.present[(address-base)/4096] && m.region->Executable(static_cast<std::size_t>(address-base))) return true;
        }
        return false;
    }
    bool ModuleSite(std::uint64_t address) const {
        if(!ModuleCode(address)) return false;
        for(const auto& m:mappings_) if(m.module) {
            const auto bias=reinterpret_cast<std::uintptr_t>(m.region->Base())-m.module->low;
            if(address>=bias && std::find(m.module->image.sites.begin(),m.module->image.sites.end(),address-bias)!=m.module->image.sites.end()) return true;
        }
        return false;
    }
    bool ModuleFs(std::uint64_t address,SoftwareFsInstruction& instruction) const {
        if(!ModuleCode(address)) return false;
        for(const auto& m:mappings_) if(m.module) {
            const auto bias=reinterpret_cast<std::uintptr_t>(m.region->Base())-m.module->low;
            for(const auto& site:m.module->fsInstructions) if(address==bias+site.address) {instruction=site.instruction;return true;}
        }
        return false;
    }
    bool HasModules() const { for(const auto& m:mappings_) if(m.module) return true; return false; }
    void GuestExecutePages(std::vector<std::pair<std::uintptr_t,std::size_t>>& pages) const {
        for(const auto& m:mappings_)if(m.module){
            const auto base=reinterpret_cast<std::uintptr_t>(m.region->Base()),bias=base-m.module->low;
            for(const auto& s:m.module->segments)if(s.flags&1)for(auto p=(s.address&~std::uint64_t(4095));p<s.address+s.size;p+=4096){
                const auto index=static_cast<std::size_t>((p-m.module->low)/4096);
                if(index<m.region->ProcAccess().size()&&m.region->ProcAccess()[index]==NativeRegion::Access::ExecuteRead)pages.push_back({static_cast<std::uintptr_t>(bias+p),4096});
            }
        }
    }
    std::int64_t MapExecutableModule(const ModuleLayout& image,ModuleMapInfo& info) override try {
        if(!RuntimeUsesNativeFs() && !image.image.fsProfiled) return -95;
        if(!moduleHandler_ || image.high<=image.low || image.high-image.low>60*1024*1024 || !image.dynamic || (!image.interpreter.empty() && image.interpreter!=MuslInterpreter)) return -95;
        const auto span=image.high-image.low,total=span+65536;
        if(total>64*1024*1024-allocated_ || mappings_.size()>=256) return -12;
        auto layout=std::make_shared<ModuleLayout>(image); Mapping m; m.module=layout; m.region=std::make_unique<NativeRegion>();
        if(!m.region->Allocate(static_cast<std::size_t>(total),image.type==2?static_cast<std::uintptr_t>(image.low):0)) return -12;
        const auto base=reinterpret_cast<std::uintptr_t>(m.region->Base()),bias=base-image.low;
        m.present.assign(static_cast<std::size_t>(total/4096),0);
        if(!m.region->Protect(0,static_cast<std::size_t>(total),NativeRegion::Access::None)) return -13;
        for(const auto& s:image.segments) {
            const auto start=(s.address&~std::uint64_t(4095))-image.low,end=(s.address+s.size+4095)&~std::uint64_t(4095);
            const auto size=end-image.low-start;
            if(!m.region->Protect(static_cast<std::size_t>(start),static_cast<std::size_t>(size),NativeRegion::Access::ReadWrite) ||
                !m.region->Write(static_cast<std::size_t>(s.address-image.low),image.image.bytes.data()+s.offset,static_cast<std::size_t>(s.fileSize))) return -13;
            std::fill(m.present.begin()+static_cast<std::size_t>(start/4096),m.present.begin()+static_cast<std::size_t>((start+size)/4096),static_cast<unsigned char>(1));
        }
        for(auto encoded:image.image.sites) {
            const auto site=SiteAddress(encoded);const unsigned char trap[]={15,11};
            if(encoded&FsSiteTag) {
                unsigned char bytes[15]{};std::size_t available=0;
                for(const auto& segment:image.segments) if((segment.flags&1) && site>=segment.address && site-segment.address<segment.fileSize) available=static_cast<std::size_t>((std::min)(std::uint64_t(15),segment.fileSize-(site-segment.address)));
                SoftwareFsInstruction instruction;
                if(!available || !m.region->Read(static_cast<std::size_t>(site-image.low),bytes,available) || !DecodeSoftwareFs(bytes,available,instruction)) return -95;
                layout->fsInstructions.push_back({site,instruction});
                if(RuntimeUsesNativeFs()) continue;
            }
            if(!m.region->Write(static_cast<std::size_t>(site-image.low),trap,2)) return -8;
        }
        for(const auto& s:image.segments) {
            const auto start=(s.address&~std::uint64_t(4095))-image.low,end=(s.address+s.size+4095)&~std::uint64_t(4095);
            const auto access=(s.flags&1)?NativeRegion::Access::ExecuteRead:((s.flags&2)?NativeRegion::Access::ReadWrite:NativeRegion::Access::Read);
            if(!m.region->Protect(static_cast<std::size_t>(start),static_cast<std::size_t>(end-image.low-start),access)) return -13;
        }
        if(!ConfigureModule(*m.region,*layout)) return -13;
        layout->image.bytes.clear(); layout->image.bytes.shrink_to_fit();
        info={bias,base,span,bias+image.dynamic,bias+image.phdr,image.phnum,image.tlsSize?bias+image.tls:0,image.tlsSize,image.tlsLength,image.tlsAlign,image.relroStart,image.relroEnd};
        mappings_.push_back(std::move(m)); allocated_+=static_cast<std::size_t>(total); return 0;
    } catch(const std::bad_alloc&) { return -12; }
    std::int64_t FlushFileMappings() override { return NativeSharedMapping::FlushFiles(); }
    std::int64_t RefreshFileMappings() override try {
        const auto error=NativeSharedMapping::ReloadFiles(); return error ? error : UpdateFileViews();
    } catch(const std::bad_alloc&) { return -12; }
    bool HasFileMappings() const override {
        for(const auto& m:mappings_) if(m.file || m.region->IsSharedView()) return true;
        return false;
    }
    bool FileBusAddress(std::uint64_t address) const override {
        for(const auto& m:mappings_) if(m.file) {
            const auto base=reinterpret_cast<std::uintptr_t>(m.region->Base());
            if(address<base || address-base>=m.region->Size()) continue;
            const auto page=static_cast<std::size_t>((address-base)/4096);
            return m.present[page] && m.fileAccess[page]!=NativeRegion::Access::None && m.fileOffset+page*4096>=((m.file->fileSize+4095)&~std::uint64_t(4095));
        }
        return false;
    }
    std::int64_t MapFile(std::uint64_t address,std::uint64_t length,unsigned protection,bool shared,std::uint64_t offset,const std::shared_ptr<UserMappedFile>& file,bool mayWrite,bool exact=false) override try {
        std::uint64_t rounded; NativeRegion::Access access;
        if(!file || offset%4096 || !Length(exact ? address : 0,length,rounded) || protection&~7u) return -22;
        if(!Access(protection,access)) return -95;
        if(shared && (protection&2) && !mayWrite) return -13;
        if(offset>NativeSection::Limit || rounded>NativeSection::Limit-offset) return -27;
        if(exact && (!address || address%65536!=(shared ? offset%65536 : 0))) return -95;
        if(rounded>64*1024*1024-allocated_ || mappings_.size()>=256) return -12;
        const auto flushed=FlushFileMappings(); if(flushed) return flushed;
        auto& registry=NativeSharedMapping::Files();
        std::shared_ptr<NativeSharedMapping> backing;
        for(auto& item:registry) if(auto live=item.lock()) if(live->file->device==file->device && live->file->inode==file->inode) { backing=live; break; }
        if(!backing) {
            if(registry.size()>=256) return -23;
            backing=std::make_shared<NativeSharedMapping>(0); backing->file=file; backing->section=std::make_shared<NativeSection>();
            const auto loaded=backing->Reload(); if(loaded) return loaded;
            registry.push_back(backing);
        } else {
            if(file->writable && !backing->file->writable) backing->file=file;
            const auto loaded=backing->Reload(); if(loaded) return loaded;
        }
        if(shared) {
            std::size_t committed=0;
            for(auto& item:registry) if(auto live=item.lock()) committed+=live->section->Committed();
            const auto end=static_cast<std::size_t>(offset+rounded);
            if(end>backing->section->Committed() && end-backing->section->Committed()>NativeSection::Limit-committed) return -12;
            if(!backing->section->Commit(end)) return -12;
        }
        Mapping m; m.file=backing; m.shared=shared ? backing : nullptr; m.fileOffset=offset; m.fileSize=backing->fileSize;
        m.fileAccess.assign(static_cast<std::size_t>(rounded/4096),access); m.mayWrite=mayWrite;
        m.present.assign(m.fileAccess.size(),1); m.region=std::make_unique<NativeRegion>();
        if(shared ? !m.region->MapShared(backing->section,static_cast<std::size_t>(offset),static_cast<std::size_t>(rounded),exact ? static_cast<std::uintptr_t>(address) : 0) :
            !m.region->Allocate(static_cast<std::size_t>(rounded),exact ? static_cast<std::uintptr_t>(address) : 0)) return m.region->LastError()==487 ? -17 : -12;
        FrozenMapping f; f.file=m.file; f.shared=m.shared; f.fileOffset=offset; f.fileSize=backing->fileSize; f.fileAccess=m.fileAccess; f.present=m.present;
        f.region.address=reinterpret_cast<std::uintptr_t>(m.region->Base()); f.region.bytes.resize(static_cast<std::size_t>(rounded)); f.region.access=m.fileAccess;
        if(!shared && offset<backing->fileSize) std::memcpy(f.region.bytes.data(),static_cast<unsigned char*>(backing->section->Data())+offset,static_cast<std::size_t>((std::min)(rounded,backing->fileSize-offset)));
        if(!m.region->Install(Resolve(f))) return -13;
        const auto result=static_cast<std::int64_t>(reinterpret_cast<std::uintptr_t>(m.region->Base()));
        mappings_.push_back(std::move(m)); allocated_+=static_cast<std::size_t>(rounded); return result;
    } catch(const std::bad_alloc&) { return -12; }
    std::int64_t SyncMapped(std::uint64_t address,std::uint64_t length,unsigned flags) override {
        if(address%4096 || flags&~7u || (flags&5)==5 || length>UINT64_MAX-address || length>UINT64_MAX-4095) return -22;
        if(!length) return 0;
        const auto rounded=(length+4095)&~std::uint64_t(4095);
        if(rounded>UINT64_MAX-address) return -22;
        const auto end=address+rounded;
        for(auto page=address;page<end;page+=4096) {
            bool found=false;
            for(const auto& m:mappings_) { std::size_t offset=0; if(Range(m,page,4096,offset)) { found=true; break; } }
            if(!found) return -12;
        }
        const auto error=FlushFileMappings(); if(error) return error;
        for(const auto& m:mappings_) if(m.file && m.shared) {
            const auto base=reinterpret_cast<std::uintptr_t>(m.region->Base());
            if(base<end && address<base+m.region->Size()) { const auto e=m.file->file->Flush(); if(e) return e; }
        }
        return RefreshFileMappings();
    }
public:
    std::int64_t PublishShared() {
        for (auto& mapping:mappings_) if(mapping.shared && Present(mapping)) {
            NativeRegion::Image snapshot;
            if(!mapping.region->Capture(snapshot)) return -5;
            Publish(mapping,snapshot);
        }
        return 0;
    }
    std::int64_t Capture(Image& output) {
        try {
            const auto flushed=FlushFileMappings(); if(flushed) return flushed;
            const auto refreshed=UpdateFileViews(); if(refreshed) return refreshed;
            Image next;
            next.mappings.reserve(mappings_.size());
            for (auto& mapping : mappings_) {
                if (!Present(mapping)) continue;
                FrozenMapping frozen;
                frozen.present = mapping.present; frozen.module=mapping.module;
                if (!mapping.region->Capture(frozen.region)) {
                    if (!mapping.region->Base()) Reset();
                    return -5;
                }
                Publish(mapping,frozen.region); frozen.shared=mapping.shared;
                frozen.file=mapping.file; frozen.fileOffset=mapping.fileOffset; frozen.fileSize=mapping.fileSize;
                frozen.fileAccess=mapping.fileAccess; frozen.mayWrite=mapping.mayWrite;
                // Logical munmap holes have no process contents to inherit.
                for (std::size_t page = 0; page < frozen.present.size(); ++page) if (!frozen.present[page] && !(frozen.module && page*4096>=frozen.module->high-frozen.module->low))
                    std::fill(frozen.region.bytes.begin() + page * 4096, frozen.region.bytes.begin() + (page + 1) * 4096, static_cast<unsigned char>(0));
                next.mappings.push_back(std::move(frozen));
            }
            output = std::move(next); return 0;
        } catch (const std::bad_alloc&) { return -12; }
    }
    void Reset() { mappings_.clear(); allocated_ = 0; retained_ = false; }
    void ReleaseUnused(const Image* const* banks, std::size_t count) {
        for (auto it=mappings_.begin();it!=mappings_.end();) {
            bool used=Present(*it);
            const auto address=reinterpret_cast<std::uintptr_t>(it->region->Base());
            for (std::size_t i=0;i<count && !used;++i) for (const auto& frozen : banks[i]->mappings)
                if (frozen.region.address==address) { used=true; break; }
            if (!used) { allocated_-=it->region->Size(); it=mappings_.erase(it); } else ++it;
        }
    }
    // Activate differing mapping sets while retaining every backing reservation.
    // Images must refer to whole original reservations; overlapping geometries
    // are rejected. The shared pool has the existing 64 MiB / 256 extent limit.
    std::int64_t SwitchBank(const Image& image) {
        std::size_t total;
        const auto valid = Validate(image,total);
        if (valid) return valid;
        const auto originalCount = mappings_.size(), originalBytes = allocated_;
        try {
            Image previous;
            const auto captured = Capture(previous);
            if (captured) return captured;
            auto contents=Resolve(image);
            std::array<std::size_t,256> bindings{};
            std::vector<std::vector<unsigned char>> presence;
            mappings_.reserve(256);
            auto discardNew = [&]() { mappings_.resize(originalCount); allocated_ = originalBytes; };
            for (std::size_t i=0;i<image.mappings.size();++i) {
                const auto& frozen = image.mappings[i];
                auto index = mappings_.size();
                for (std::size_t j=0;j<mappings_.size();++j) {
                    const auto base = reinterpret_cast<std::uintptr_t>(mappings_[j].region->Base());
                    const auto size = mappings_[j].region->Size();
                    if (base == frozen.region.address && size == frozen.region.bytes.size()) { index=j; break; }
                    if (base < frozen.region.address+frozen.region.bytes.size() && frozen.region.address < base+size) {
                        discardNew(); return -95;
                    }
                }
                if (index == mappings_.size()) {
                    if (index >= 256 || frozen.region.bytes.size() > 64*1024*1024-allocated_) { discardNew(); return -12; }
                    Mapping next;
                    next.present.assign(frozen.present.size(),0);
                    next.region = std::make_unique<NativeRegion>();
                    const auto& f=image.mappings[i];
                    const bool ready=f.file && f.shared ? next.region->MapShared(f.file->section,static_cast<std::size_t>(f.fileOffset),f.region.bytes.size(),f.region.address) && next.region->Install(contents[i]) : next.region->Restore(contents[i]);
                    if (!ready || (f.module && !ConfigureModule(*next.region,*f.module))) {
                        const auto error = next.region->LastError() == 487 ? -17 : -12;
                        discardNew(); return error;
                    }
                    if (!next.region->Protect(0,next.region->Size(),NativeRegion::Access::None)) { discardNew(); return -13; }
                    allocated_ += next.region->Size(); mappings_.push_back(std::move(next));
                }
                bindings[i]=index;
            }
            presence.reserve(mappings_.size());
            for (const auto& mapping : mappings_) presence.emplace_back(mapping.present.size(),static_cast<unsigned char>(0));
            for (std::size_t i=0;i<image.mappings.size();++i) presence[bindings[i]]=image.mappings[i].present;
            bool installed = true;
            for (auto& mapping : mappings_)
                if (!mapping.region->Protect(0,mapping.region->Size(),NativeRegion::Access::None)) { installed=false; break; }
            if (installed) for (std::size_t i=0;i<image.mappings.size();++i)
                if (!mappings_[bindings[i]].region->Install(contents[i])) { installed=false; break; }
            if (!installed) {
                bool rollback=true;
                for (auto& mapping : mappings_) {
                    const FrozenMapping* old=nullptr;
                    for (const auto& frozen : previous.mappings)
                        if (frozen.region.address == reinterpret_cast<std::uintptr_t>(mapping.region->Base())) { old=&frozen; break; }
                    if (old ? !mapping.region->Install(old->region) :
                        !mapping.region->Protect(0,mapping.region->Size(),NativeRegion::Access::None)) rollback=false;
                }
                if (!rollback) { Reset(); return -5; }
                discardNew(); return -13;
            }
            for (std::size_t i=0;i<mappings_.size();++i) { mappings_[i].present.swap(presence[i]); mappings_[i].shared.reset(); mappings_[i].file.reset(); mappings_[i].fileAccess.clear(); }
            for (std::size_t i=0;i<image.mappings.size();++i) SetFile(mappings_[bindings[i]],image.mappings[i]);
            retained_=true; return 0;
        } catch (const std::bad_alloc&) {
            // All allocating operations precede mutation of existing mappings.
            mappings_.resize(originalCount); allocated_=originalBytes; return -12;
        }
    }
    // Stable-reservation switch for banks with the same allocation extents.
    std::int64_t Apply(const Image& image) {
        if (retained_) return SwitchBank(image);
        std::size_t total;
        const auto valid = Validate(image, total);
        if (valid) return valid;
        if (image.mappings.size() != mappings_.size()) return -95;
        std::array<Mapping*, 256> bindings{};
        for (std::size_t i = 0; i < image.mappings.size(); ++i) {
            const auto& region = image.mappings[i].region;
            for (auto& mapping : mappings_) if (reinterpret_cast<std::uintptr_t>(mapping.region->Base()) == region.address &&
                mapping.region->Size() == region.bytes.size()) { bindings[i] = &mapping; break; }
            if (!bindings[i]) return -95;
        }
        try {
            std::vector<std::vector<unsigned char>> presence;
            presence.reserve(image.mappings.size());
            for (const auto& mapping : image.mappings) presence.push_back(mapping.present);
            Image previous;
            const auto captured = Capture(previous);
            if (captured) return captured;
            auto contents=Resolve(image);
            for (std::size_t i = 0; i < image.mappings.size(); ++i) if (!bindings[i]->region->Install(contents[i])) {
                bool rollback = true;
                for (std::size_t j = 0; j < mappings_.size(); ++j)
                    if (!mappings_[j].region->Install(previous.mappings[j].region)) rollback = false;
                if (!rollback) { Reset(); return -5; }
                return -13;
            }
            for (std::size_t i = 0; i < image.mappings.size(); ++i) { bindings[i]->present.swap(presence[i]); SetFile(*bindings[i],image.mappings[i]); }
            return 0;
        } catch (const std::bad_alloc&) { return -12; }
    }
    std::int64_t Restore(const Image& image) {
        if (!mappings_.empty()) return -16;
        std::size_t total;
        const auto valid = Validate(image, total);
        if (valid) return valid;
        try {
            std::vector<Mapping> next;
            next.reserve(image.mappings.size());
            for (const auto& frozen : image.mappings) {
                Mapping mapping;
                mapping.present = frozen.present; mapping.shared=frozen.shared;
                mapping.region = std::make_unique<NativeRegion>();
                const auto content=Resolve(frozen);
                if(frozen.file && frozen.shared) {
                    if(!mapping.region->MapShared(frozen.file->section,static_cast<std::size_t>(frozen.fileOffset),frozen.region.bytes.size(),frozen.region.address) || !mapping.region->Install(content)) return -12;
                } else if (!mapping.region->Restore(content)) return mapping.region->LastError() == 487 ? -17 : -12;
                if(frozen.module && !ConfigureModule(*mapping.region,*frozen.module)) return -13; SetFile(mapping,frozen);
                next.push_back(std::move(mapping));
            }
            mappings_.swap(next); allocated_ = total; return 0;
        } catch (const std::bad_alloc&) { return -12; }
    }
    bool CopyIn(void* output, std::uint64_t address, std::size_t size) const override {
        for (const auto& m : mappings_) {
            std::size_t offset;
            if (Range(m, address, size, offset)) return m.region->Read(offset, output, size);
        }
        return false;
    }
    bool CopyOut(std::uint64_t address, const void* input, std::size_t size) override {
        for (const auto& m : mappings_) {
            std::size_t offset;
            if (Range(m, address, size, offset)) return m.region->Write(offset, input, size);
        }
        return false;
    }
    std::int64_t MapAnonymous(std::uint64_t address,std::uint64_t length,unsigned protection,bool exact=false) override { return Map(address,length,protection,exact,false); }
    std::int64_t MapSharedAnonymous(std::uint64_t address,std::uint64_t length,unsigned protection,bool exact=false) override { return Map(address,length,protection,exact,true); }
    std::int64_t Map(std::uint64_t address,std::uint64_t length,unsigned protection,bool exact,bool shared) {
        std::uint64_t rounded;
        NativeRegion::Access access;
        if (!Length(exact ? address : 0, length, rounded) || protection & ~7u) return -22;
        if (!Access(protection, access)) return -95;
        if (exact && (!address || address % 65536)) return -95; // Windows reservation granularity
        auto backing=shared ? std::make_shared<NativeSharedMapping>(static_cast<std::size_t>(rounded)) : nullptr;
        if (retained_) for (auto& mapping : mappings_) {
            const auto base = reinterpret_cast<std::uintptr_t>(mapping.region->Base());
            if (mapping.module || mapping.region->IsSharedView() || Present(mapping) || mapping.region->Size()!=rounded || (exact && base!=address)) continue;
            NativeRegion::Image zero;
            zero.address=base; zero.bytes.resize(static_cast<std::size_t>(rounded));
            zero.access.assign(static_cast<std::size_t>(rounded/4096),access);
            if (!mapping.region->Apply(zero)) {
                if (!mapping.region->Base()) { Reset(); return -5; }
                return -13;
            }
            mapping.file.reset(); mapping.fileAccess.clear(); mapping.fileOffset=mapping.fileSize=0;
            mapping.shared=std::move(backing);
            std::fill(mapping.present.begin(),mapping.present.end(),static_cast<unsigned char>(1));
            return static_cast<std::int64_t>(base);
        }
        if (rounded > 64 * 1024 * 1024 - allocated_ || mappings_.size() >= 256) return -12;
        Mapping m; m.shared=std::move(backing);
        m.region = std::make_unique<NativeRegion>();
        m.present.assign(static_cast<std::size_t>(rounded / 4096), 1);
        if (!m.region->Allocate(static_cast<std::size_t>(rounded), exact ? static_cast<std::uintptr_t>(address) : 0))
            return exact && m.region->LastError() == 487 ? -17 : -12;
        if (!m.region->Protect(0, static_cast<std::size_t>(rounded), access)) return -13;
        const auto base = reinterpret_cast<std::uintptr_t>(m.region->Base());
        mappings_.push_back(std::move(m));
        allocated_ += static_cast<std::size_t>(rounded);
        return static_cast<std::int64_t>(base);
    }
    std::int64_t Protect(std::uint64_t address, std::uint64_t length, unsigned protection) override {
        std::uint64_t rounded;
        NativeRegion::Access access;
        if (address % 4096 || protection & ~7u) return -22;
        if (!length) return 0;
        if (!Length(address, length, rounded)) return -22;
        if (!Access(protection, access)) return -95;
        for (auto& m : mappings_) {
            std::size_t offset;
            if (Range(m, address, static_cast<std::size_t>(rounded), offset)) {
                if(m.file) {
                    if((protection&2) && !m.mayWrite) return -13;
                    std::fill(m.fileAccess.begin()+offset/4096,m.fileAccess.begin()+(offset+rounded)/4096,access);
                    return UpdateFileViews();
                }
                return m.region->Protect(offset,static_cast<std::size_t>(rounded),access) ? 0 : -13;
            }
        }
        return -12;
    }
    std::int64_t Unmap(std::uint64_t address, std::uint64_t length) override {
        std::uint64_t rounded;
        if (!Length(address, length, rounded)) return -22;
        const auto end = address + rounded;
        for (auto it = mappings_.begin(); it != mappings_.end();) {
            const auto base = reinterpret_cast<std::uintptr_t>(it->region->Base());
            const auto first = (std::max)(address, std::uint64_t(base));
            const auto guestSize=it->module?it->module->high-it->module->low:it->region->Size();
            const auto last = (std::min)(end, std::uint64_t(base + guestSize));
            if (first < last) {
                if (it->shared) {
                    NativeRegion::Image snapshot;
                    if (!it->region->Capture(snapshot)) return -5;
                    Publish(*it,snapshot);
                }
                const auto offset = static_cast<std::size_t>(first - base);
                if (!it->region->Protect(offset, static_cast<std::size_t>(last - first), NativeRegion::Access::None)) return -13;
                std::fill(it->present.begin() + offset / 4096, it->present.begin() + (last - base) / 4096, static_cast<unsigned char>(0));
            }
            if (!retained_ && !Present(*it)) {
                allocated_ -= it->region->Size();
                it = mappings_.erase(it);
            } else ++it;
        }
        return 0;
    }
};
} }
