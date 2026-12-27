/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include "native_proc_types.h"
#include "native_region.h"
#include "user_address_space.h"
#include <cstring>
namespace moco { namespace uwp {
struct NativeProcSource {std::uint64_t low=0,high=0,fileEnd=0,offset=0;std::shared_ptr<UserMappedFile> file;};
using NativeProcSources=std::vector<NativeProcSource>;
inline void ProcElfSources(const std::shared_ptr<UserMappedFile>& file,std::uint64_t bias,std::uint64_t phdr,NativeProcSources& out){
    if(!file)return;unsigned char h[64]{};if(file->Read(0,h,sizeof h)!=sizeof h||std::memcmp(h,"\177ELF\2\1",6))return;
    std::uint64_t at=0;std::uint16_t size=0,count=0;std::memcpy(&at,h+32,8);std::memcpy(&size,h+54,2);std::memcpy(&count,h+56,2);if(size!=56||count>128)return;
    struct Segment {std::uint32_t type,flags;std::uint64_t offset,address,physical,filesz,memsz,align;};
    std::vector<Segment> segments(count);if(file->Read(at,segments.data(),segments.size()*sizeof(Segment))!=static_cast<std::int64_t>(segments.size()*sizeof(Segment)))return;
    if(phdr){std::uint64_t raw=0;for(const auto& s:segments)if(s.type==6)raw=s.address;if(!raw)for(const auto& s:segments)if(s.type==1&&at>=s.offset&&at-s.offset<s.filesz)raw=s.address+at-s.offset;if(raw&&phdr>=raw)bias=phdr-raw;}
    for(const auto& s:segments)if(s.type==1&&s.memsz){const auto low=(s.address+bias)&~std::uint64_t(4095);out.push_back({low,(s.address+bias+s.memsz+4095)&~std::uint64_t(4095),(s.address+bias+s.filesz+4095)&~std::uint64_t(4095),s.offset&~std::uint64_t(4095),file});}
}
inline unsigned ProcProtection(NativeRegion::Access access){return access==NativeRegion::Access::ExecuteRead?5:access==NativeRegion::Access::ReadWrite?3:access==NativeRegion::Access::Read?1:0;}
inline void ProcAppendPage(NativeProcMaps& out,NativeProcMap row){
    if(!out.empty()){auto& back=out.back();if(back.high==row.low&&back.protection==row.protection&&back.shared==row.shared&&back.device==row.device&&back.inode==row.inode&&back.path==row.path&&(!row.inode||back.offset+back.high-back.low==row.offset)){back.high=row.high;return;}}
    out.push_back(std::move(row));
}
inline void ProcImageMaps(std::uint64_t base,const std::vector<NativeRegion::Access>& access,const NativeProcSources& sources,const char* anonymous,NativeProcMaps& out){
    std::vector<std::string> paths;for(const auto& s:sources)paths.push_back(s.file->ProcPath());
    for(std::size_t page=0;page<access.size();++page){NativeProcMap row;row.low=base+page*4096;row.high=row.low+4096;row.protection=ProcProtection(access[page]);row.path=anonymous;
        for(std::size_t i=0;i<sources.size();++i){const auto& s=sources[i];if(row.low>=s.low&&row.low<s.high){row.path.clear();if(row.low<s.fileEnd){row.path=paths[i];row.device=s.file->device;row.inode=s.file->inode;row.offset=s.offset+row.low-s.low;}break;}}
        // Named anonymous reservations have no file offset.
        if(!row.inode)row.offset=0;ProcAppendPage(out,std::move(row));
    }
}
inline void ProcMappingMaps(std::uint64_t base,const std::vector<NativeRegion::Access>& access,const std::vector<unsigned char>& present,bool shared,const std::shared_ptr<UserMappedFile>& file,std::uint64_t offset,const std::shared_ptr<const ModuleLayout>& module,NativeProcMaps& out){
    const auto path=file?file->ProcPath():module&&module->fileAnchor?module->fileAnchor->ProcPath():std::string();
    for(std::size_t page=0;page<access.size();++page){if(!present[page]&&!(module&&access[page]!=NativeRegion::Access::None))continue;
        NativeProcMap row;row.low=base+page*4096;row.high=row.low+4096;row.protection=ProcProtection(access[page]);row.shared=shared;
        if(file){row.path=path;row.offset=offset+page*4096;row.device=file->device;row.inode=file->inode;}
        else if(module){const auto address=module->low+page*4096;bool segment=false;for(const auto& s:module->segments){const auto low=s.address&~std::uint64_t(4095);if(address>=low&&address<((s.address+s.size+4095)&~std::uint64_t(4095))){segment=true;if(module->fileAnchor&&address<((s.address+s.fileSize+4095)&~std::uint64_t(4095))){row.path=path;row.device=module->fileAnchor->device;row.inode=module->fileAnchor->inode;row.offset=(s.offset&~std::uint64_t(4095))+address-low;}break;}}if(!segment)row.path="[moco-module-thunk]";}
        ProcAppendPage(out,std::move(row));
    }
}
} }
