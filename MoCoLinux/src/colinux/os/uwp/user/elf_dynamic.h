/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include <cstdint>
#include <vector>
#include <string>
#include <functional>
#include <memory>
#include "software_fs.h"
namespace moco { namespace uwp {
class UserMappedFile;
struct ProfiledElf {
    bool fsProfiled=true; // Explicitly constructed trusted images; file decoder sets the on-disk version.
    std::vector<unsigned char> bytes;
    std::vector<std::uint64_t> sites;
    std::uint64_t auxEntry=0,auxPhdr=0;
    std::uint64_t auxBase=0;
    std::uint16_t auxPhnum=0;
};
// Eager source-port ABI. This host-provided interpreter is not the musl/glibc
// interpreter. Every object, including objects without syscalls, needs a profile.
constexpr const char* ProfiledInterpreter="/lib/ld-moco-x86_64.so.1";
constexpr const char* MuslInterpreter="/lib/ld-musl-x86_64.so.1";
constexpr std::uint64_t MapProfiledModuleCall=0x4d4f4301;
struct ModuleSegment { std::uint64_t address,size,offset,fileSize; unsigned flags; };
struct ModuleLayout {
    ProfiledElf image;
    std::vector<SoftwareFsSite> fsInstructions;
    std::shared_ptr<UserMappedFile> fileAnchor;
    std::vector<ModuleSegment> segments;
    std::string interpreter;
    std::uint64_t low=0,high=0,entry=0,phdr=0,dynamic=0;
    std::uint64_t tls=0,tlsSize=0,tlsLength=0,tlsAlign=0,relroStart=0,relroEnd=0;
    std::uint16_t type=0,phnum=0;
};
struct ModuleMapInfo {
    std::uint64_t base,map,length,dynamic,phdr,phnum,tls,tlsSize,tlsLength,tlsAlign,relroStart,relroEnd;
};
static_assert(sizeof(ModuleMapInfo)==96,"Musl mapping ABI V1");
std::int64_t InspectProfiledModule(const ProfiledElf&,ModuleLayout&);
std::int64_t PrepareMuslImage(const ProfiledElf&,const ProfiledElf&,ProfiledElf&);
std::int64_t ValidateProfiledModule(const ProfiledElf& image,bool loader=false);
std::int64_t LinkProfiledModules(const ProfiledElf& main,const std::string& path,
    const std::function<std::int64_t(const std::string&,ProfiledElf&)>& read,
    ProfiledElf& output);
} }
