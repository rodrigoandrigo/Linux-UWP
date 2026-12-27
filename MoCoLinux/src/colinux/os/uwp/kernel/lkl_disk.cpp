/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "lkl_disk.h"
#include "../user/native_host.h"
#include <windows.h>
#include <fileapifromapp.h>
#include <algorithm>
#include <array>
#include <cstring>
namespace {
struct DiskSlot {moco::uwp::BlockImage image;bool readOnly=false;};
DiskSlot disks[2];
auto& disk=disks[0].image;
std::string dataFilesystem;
const char* DetectDataFilesystem(moco::uwp::BlockImage& image) {
    std::array<unsigned char,512> boot{};if(!image.Read(0,boot.data(),boot.size()) || boot[510]!=0x55 || boot[511]!=0xaa)return "";
    auto le16=[&](unsigned at){return unsigned(boot[at])|(unsigned(boot[at+1])<<8);};
    auto le32=[&](unsigned at){return std::uint64_t(le16(at))|(std::uint64_t(le16(at+2))<<16);};
    const auto sector=le16(11),cluster=unsigned(boot[13]);
    if(sector<512 || sector>4096 || (sector&(sector-1)) || !cluster || (cluster&(cluster-1)))return "";
    if(!std::memcmp(boot.data()+3,"NTFS    ",8)) {
        const auto sectors=le32(40)|(le32(44)<<32);
        return sectors && sectors<=image.Size()/sector?"ntfs3":"";
    }
    const auto reserved=le16(14),fats=unsigned(boot[16]);const auto total=le16(19)?le16(19):le32(32),fat=le16(22)?le16(22):le32(36);
    const auto metadata=std::uint64_t(reserved)+fats*fat+(std::uint64_t(le16(17))*32+sector-1)/sector;
    if(!reserved || !fats || fats>4 || !fat || total<=metadata || total>image.Size()/sector)return "";
    const auto clusters=(total-metadata)/cluster;
    if(clusters<1 || clusters>=0x0ffffff5)return "";
    if(clusters>=65525 && (le16(22) || le16(17) || le32(44)<2))return "";
    return "vfat";
}
}
namespace moco { namespace uwp { namespace kernel {
bool OpenKernelDisk(const wchar_t* path) { return path && disk.Open(path, true); }
bool OpenKernelDataDisk(const DataVolume& volume) {
    if(volume.filesystem!="auto" && volume.filesystem!="vfat" && volume.filesystem!="msdos" && volume.filesystem!="ntfs3" && volume.filesystem!="minix")return false;
    if(volume.path.empty() || !disks[1].image.Open(volume.path,!volume.readOnly))return false;
    std::array<unsigned char,512> super{};const bool minix=volume.filesystem=="minix"&&disks[1].image.Read(1024,super.data(),super.size())&&super[24]==0x5a&&super[25]==0x4d;
    const auto detected=minix?std::string("minix"):std::string(DetectDataFilesystem(disks[1].image));
    if(detected.empty() || (volume.filesystem!="auto" && volume.filesystem!=detected && !(volume.filesystem=="msdos" && detected=="vfat"))) {disks[1].image.Close();return false;}
    disks[1].readOnly=volume.readOnly;dataFilesystem=volume.filesystem=="msdos"?"msdos":detected;return true;
}
bool KernelDataDiskPresent(){return disks[1].image.Size()!=0;}
const char* KernelDataFilesystem(){return dataFilesystem.c_str();}
bool KernelDataReadOnly(){return disks[1].readOnly;}
std::uint64_t KernelDiskCapacity(unsigned index){return index<2?disks[index].image.Size():0;}
bool KernelDiskPresent() {return disk.Size()!=0;}
bool FlushKernelDisk() { return (!disk.Size() || disk.Flush()) && (!KernelDataDiskPresent() || disks[1].image.Flush()); }
bool CopyKernelDiskCheckpoint(const wchar_t* target) {
    const auto size=disk.Size();if(!size || !target) return false;
    HANDLE file=CreateFileFromAppW(target,GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(file==INVALID_HANDLE_VALUE) return false;
    unsigned char bytes[65536];bool ok=true;
    for(std::uint64_t offset=0;ok && offset<size;) {
        const auto count=static_cast<DWORD>((std::min)(std::uint64_t(sizeof(bytes)),size-offset));DWORD written=0;
        ok=disk.Read(offset,bytes,count) && WriteFile(file,bytes,count,&written,nullptr) && written==count;offset+=count;
    }
    if(ok) ok=FlushFileBuffers(file)!=FALSE;CloseHandle(file);return ok;
}
void CloseKernelDisk() { disk.Close();disks[1].image.Close();dataFilesystem.clear(); }
} } }
// Explicit, LP64/LLP64-independent ABI. Names match the prefixed GNU object.
extern "C" unsigned long long moco_kernel_moco_uwp_disk_capacity(unsigned index) { return index<2?disks[index].image.Size():0; }
extern "C" int moco_kernel_moco_uwp_disk_readonly(unsigned index) {return index<2 && disks[index].readOnly;}
extern "C" int moco_kernel_moco_uwp_disk_transfer(unsigned index,unsigned long long offset, void* buffer, unsigned bytes, int write)
{
    if(index>=2)return -5;
    return (write ? disks[index].image.Write(offset, buffer, bytes) : disks[index].image.Read(offset, buffer, bytes)) ? 0 : -5;
}
extern "C" int moco_kernel_moco_uwp_disk_flush(unsigned index) { return index<2 && disks[index].image.Flush() ? 0 : -5; }
