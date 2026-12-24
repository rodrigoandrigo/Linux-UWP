/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "../user/software_fs.h"
#include "../user/user_mmu.h"
#include <cstdio>
#include <cstdlib>
#include <vector>
#include <array>
#define CHECK(x) do {if(!(x)) {std::fprintf(stderr,"FAIL software FS line=%d: %s\n",__LINE__,#x);std::exit(1);}} while(0)
extern "C" std::uint64_t MocoSoftwareFsReference(std::uint64_t,std::uint64_t,std::uint64_t*,unsigned);
void TestSoftwareFs() {
    using namespace moco::uwp;
    UserMmu memory;const auto base=memory.MapAnonymous(0x24000000,8192,3,true);CHECK(base==0x24000000);
    std::uint64_t fs=static_cast<std::uint64_t>(base)+4096,fault=0;CONTEXT c{};
    auto run=[&](const std::vector<unsigned char>& bytes) {SoftwareFsInstruction d;CHECK(DecodeSoftwareFs(bytes.data(),bytes.size(),d));CHECK(d.length==bytes.size());CHECK(ExecuteSoftwareFs(d,c,fs,memory,fault));};
    std::uint64_t value=0x123456789abcdef0ULL,actual=0;
    CHECK(memory.CopyOut(fs,&value,8));c.Rip=0x10000;run({0x64,0x48,0x8b,0x04,0x25,0,0,0,0});CHECK(c.Rax==value && c.Rip==0x10009);
    c.R9=71;run({0x64,0x4c,0x89,0x0c,0x25,0xf8,0xff,0xff,0xff});CHECK(memory.CopyIn(&actual,fs-8,8) && actual==71);
    c.Rax=32;c.Rcx=4;CHECK(memory.CopyOut(fs+32,&value,8));run({0x64,0x48,0x8b,0x54,0x88,0xf0});CHECK(c.Rdx==value);
    c.Rax=0x100000020ULL;run({0x67,0x64,0x48,0x8b,0x08});CHECK(c.Rcx==value);
    c.Rip=0x10000;CHECK(memory.CopyOut(fs+0x10008,&value,8)==false);
    c.Rip=16;CHECK(memory.CopyOut(fs+24,&value,8));run({0x64,0x48,0x8b,0x05,0,0,0,0});CHECK(c.Rax==value);
    c.Rip=0x100000010ULL;CHECK(memory.CopyOut(fs+25,&value,8));run({0x67,0x64,0x48,0x8b,0x05,0,0,0,0});CHECK(c.Rax==value);
    value=0x5a;CHECK(memory.CopyOut(fs,&value,1));c.Rax=0xdeadbeef00112233ULL;run({0x64,0x8a,0x24,0x25,0,0,0,0});CHECK(c.Rax==0xdeadbeef00115a33ULL);
    run({0x64,0x48,0xc7,0x04,0x25,0xe0,0xff,0xff,0xff,0xff,0xff,0xff,0xff});CHECK(memory.CopyIn(&actual,fs-32,8) && actual==UINT64_MAX);
    for(unsigned widthIndex=0;widthIndex<4;++widthIndex) {
        const unsigned width=1u<<widthIndex;const auto mask=width==8?UINT64_MAX:(1ULL<<(width*8))-1,sign=1ULL<<(width*8-1);
        const std::array<std::uint64_t,6> values={{0,1,mask,sign,sign-1,17}};
        for(unsigned add=0;add<2;++add) for(const auto left:values) for(const auto right:values) {
            std::vector<unsigned char> bytes={0x64};if(width==2) bytes.push_back(0x66);if(width==8) bytes.push_back(0x48);
            bytes.push_back(static_cast<unsigned char>(width==1?(add?0x02:0x2a):(add?0x03:0x2b)));
            bytes.insert(bytes.end(),{0x04,0x25,0,0,0,0});
            CHECK(memory.CopyOut(fs,&right,width));c.Rax=left;c.EFlags=0x202;c.Rip=0x10000;
            run(bytes);std::uint64_t native=0;const auto flags=MocoSoftwareFsReference(left,right,&native,widthIndex*2+add);
            CHECK((c.Rax&mask)==(native&mask));CHECK((c.EFlags&0x8d5)==(flags&0x8d5));
        }
    }
    c.Rax=0x24001000;run({0xf3,0x48,0x0f,0xae,0xd0});CHECK(fs==c.Rax);c.Rax=0;run({0xf3,0x48,0x0f,0xae,0xc0});CHECK(c.Rax==fs);
    {
        const unsigned char writeBase[]={0xf3,0x48,0x0f,0xae,0xd0};SoftwareFsInstruction write;
        CHECK(DecodeSoftwareFs(writeBase,sizeof(writeBase),write));const auto oldFs=fs,oldRip=c.Rip;
        c.Rax=0x800000000000ULL;CHECK(!ExecuteSoftwareFs(write,c,fs,memory,fault) && fs==oldFs && c.Rip==oldRip);
    }
    SoftwareFsInstruction d;const unsigned char load[]={0x64,0x48,0x8b,0x04,0x25,0,0,0,0};CHECK(DecodeSoftwareFs(load,sizeof(load),d));
    c.Rip=0x10000;c.Rax=91;fs=0;CHECK(!ExecuteSoftwareFs(d,c,fs,memory,fault) && fault==0 && c.Rax==91 && c.Rip==0x10000);
    const unsigned char unsupported[]={0x64,0xf3,0x0f,0x6f,0};CHECK(!DecodeSoftwareFs(unsupported,sizeof(unsupported),d));
    const unsigned char rexBeforeLegacy[]={0x48,0x64,0x8b,0x04,0x25,0,0,0,0};CHECK(!DecodeSoftwareFs(rexBeforeLegacy,sizeof(rexBeforeLegacy),d));
    CHECK(!DecodeSoftwareFs(load,3,d));
    std::puts("PASS: M8 software FS decoder, SIB/RIP/addr32, signed TLS offsets, register widths, invalid access and 288 native ALU/flags comparisons");
}
