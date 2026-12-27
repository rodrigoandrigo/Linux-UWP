/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
namespace moco { namespace uwp {
struct ExternalItem {std::uint64_t id=0,size=0;std::string name;bool directory=false;std::int64_t modified=0;bool symlink=false;unsigned uid=0,gid=0;};
struct ExternalStats {std::uint64_t calls=0,bytes=0,errors=0,written=0,flushes=0,mutations=0;std::int32_t lastHresult=0;unsigned roots=0;bool fixture=false;};
// Only the filesystem worker calls operations. Status snapshots are thread safe.
// References are brokered StorageItems/streams, never host paths from the guest.
class ExternalStorage {
public:
    virtual ~ExternalStorage()=default;
    virtual std::int64_t Initialize()=0;
    virtual void Suspend(bool)=0;
    virtual void Finish()=0;
    virtual bool Writable()const=0;
    virtual std::int64_t List(std::uint64_t,std::vector<ExternalItem>&)=0;
    virtual std::int64_t Lookup(std::uint64_t,const std::string&,ExternalItem&)=0;
    virtual std::int64_t Attr(std::uint64_t,ExternalItem&)=0;
    virtual std::int64_t ReadLink(std::uint64_t,std::string&) {return -22;}
    virtual void Forget(std::uint64_t,std::uint64_t) {}
    virtual std::int64_t Open(std::uint64_t,std::uint64_t&,unsigned flags=0)=0;
    virtual std::int64_t Read(std::uint64_t,std::uint64_t,std::uint32_t,std::vector<unsigned char>&)=0;
    virtual std::int64_t Write(std::uint64_t,std::uint64_t,const unsigned char*,std::uint32_t)=0;
    virtual std::int64_t Resize(std::uint64_t,std::uint64_t,std::uint64_t)=0;
    virtual std::int64_t Create(std::uint64_t,const std::string&,bool,ExternalItem&)=0;
    virtual std::int64_t Remove(std::uint64_t,const std::string&,bool)=0;
    virtual std::int64_t Rename(std::uint64_t,const std::string&,std::uint64_t,const std::string&,bool)=0;
    virtual std::int64_t Flush(std::uint64_t)=0;
    virtual std::int64_t FlushAll()=0;
    virtual void Close(std::uint64_t)=0;
    virtual ExternalStats Stats()const=0;
};
std::shared_ptr<ExternalStorage> CreateRemovableStorage();
#ifdef MOCO_LKL_CONSOLE_PROBE
std::shared_ptr<ExternalStorage> CreateExternalStorageFixture(const std::wstring&,bool writable=false);
#endif
} }
