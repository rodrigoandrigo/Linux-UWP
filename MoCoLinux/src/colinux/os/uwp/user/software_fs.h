/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include <windows.h>
#include <cstdint>
#include <cstddef>
#include <cstring>

namespace moco { namespace uwp {
// Tagged entries extend the existing exact-instruction profile. Old readers
// reject the profile version rather than interpreting FS entries as syscalls.
constexpr std::uint64_t FsSiteTag=0x8000000000000000ULL;
inline std::uint64_t SiteAddress(std::uint64_t site) {return site&~FsSiteTag;}
struct SoftwareFsInstruction {
    enum Operation {Move,Add,Or,And,Sub,Xor,Compare,Test,ReadBase,WriteBase} operation=Move;
    unsigned length=0,width=0,reg=0,base=16,index=16,scale=0;
    bool memoryDestination=false,immediate=false,highByte=false,address32=false,ripRelative=false;
    std::int64_t displacement=0;std::uint64_t value=0;
};
struct SoftwareFsSite {std::uint64_t address=0;SoftwareFsInstruction instruction;};
inline bool DecodeSoftwareFs(const unsigned char* bytes,std::size_t available,SoftwareFsInstruction& output) {
    SoftwareFsInstruction d;std::size_t p=0;unsigned rex=0;bool fs=false,word=false,repeat=false,locked=false;
    auto take=[&](std::uint64_t& value,unsigned n)->bool {if(n>available-p || p+n>15) return false;value=0;std::memcpy(&value,bytes+p,n);p+=n;return true;};
    while(p<available && p<15) {
        const auto b=bytes[p];
        if(rex && (b==0x64 || b==0x66 || b==0x67 || b==0xf3 || b==0xf0)) return false;
        if(b==0x64) fs=true;else if(b==0x66) word=true;else if(b==0x67) d.address32=true;
        else if(b==0xf3) repeat=true;else if(b==0xf0) locked=true;
        else if(b>=0x40 && b<=0x4f) rex=b;else break;++p;
    }
    std::uint64_t op=0,m=0;if(!take(op,1)) return false;
    if(op==15 && repeat && !fs && !word && !locked && !d.address32) {
        if(!take(op,1) || op!=0xae || !take(m,1) || (m>>6)!=3 || (((m>>3)&7)!=0 && ((m>>3)&7)!=2)) return false;
        d.operation=((m>>3)&7)==0?SoftwareFsInstruction::ReadBase:SoftwareFsInstruction::WriteBase;
        d.reg=unsigned(m&7)+((rex&1)?8:0);d.width=(rex&8)?8:4;d.length=unsigned(p);output=d;return true;
    }
    if(!fs || repeat || !take(m,1) || (m>>6)==3) return false;
    const unsigned mod=unsigned(m>>6),rm=unsigned(m&7),group=unsigned((m>>3)&7);
    d.reg=group+((rex&4)?8:0);d.width=(rex&8)?8:word?2:4;
    unsigned immediateBytes=0;
    if(op==0x88 || op==0x8a || op==0xc6 || op==0x80) d.width=1;
    if((op<0x40 && !(op&1)) || op==0x84) d.width=1;
    if(op==0x88 || op==0x89 || op==0x8a || op==0x8b) {d.operation=SoftwareFsInstruction::Move;d.memoryDestination=op==0x88 || op==0x89;}
    else if(op==0xc6 || op==0xc7) {if(group) return false;d.operation=SoftwareFsInstruction::Move;d.memoryDestination=true;d.immediate=true;immediateBytes=d.width==8?4:d.width;}
    else if(op==0x80 || op==0x81 || op==0x83) {
        d.memoryDestination=true;d.immediate=true;immediateBytes=(op==0x80 || op==0x83)?1:d.width==8?4:d.width;
        switch(group) {case 0:d.operation=SoftwareFsInstruction::Add;break;case 1:d.operation=SoftwareFsInstruction::Or;break;case 4:d.operation=SoftwareFsInstruction::And;break;case 5:d.operation=SoftwareFsInstruction::Sub;break;case 6:d.operation=SoftwareFsInstruction::Xor;break;case 7:d.operation=SoftwareFsInstruction::Compare;break;default:return false;}
    } else {
        d.memoryDestination=(op&2)==0;
        const auto arithmetic=(op<0x40 || op==0x84)?(op|1):op;
        switch(arithmetic&~2ULL) {case 0x01:d.operation=SoftwareFsInstruction::Add;break;case 0x09:d.operation=SoftwareFsInstruction::Or;break;case 0x21:d.operation=SoftwareFsInstruction::And;break;case 0x29:d.operation=SoftwareFsInstruction::Sub;break;case 0x31:d.operation=SoftwareFsInstruction::Xor;break;case 0x39:d.operation=SoftwareFsInstruction::Compare;break;case 0x85:d.operation=SoftwareFsInstruction::Test;d.memoryDestination=true;break;default:return false;}
    }
    if(locked && (!d.memoryDestination || d.operation==SoftwareFsInstruction::Move || d.operation==SoftwareFsInstruction::Compare || d.operation==SoftwareFsInstruction::Test)) return false;
    if(d.width==1 && !rex && !d.immediate && d.reg>=4) {d.reg-=4;d.highByte=true;}
    unsigned displacementBytes=mod==1?1:mod==2?4:0;
    if(rm==4) {
        std::uint64_t sib;if(!take(sib,1)) return false;
        d.scale=unsigned(sib>>6);const auto index=unsigned((sib>>3)&7),base=unsigned(sib&7);
        if(index!=4 || (rex&2)) d.index=index+((rex&2)?8:0);
        if(mod==0 && base==5) displacementBytes=4;else d.base=base+((rex&1)?8:0);
    } else if(mod==0 && rm==5) {displacementBytes=4;d.ripRelative=true;}
    else d.base=rm+((rex&1)?8:0);
    std::uint64_t disp=0;if(displacementBytes && !take(disp,displacementBytes)) return false;
    d.displacement=displacementBytes==1?static_cast<std::int8_t>(disp):static_cast<std::int32_t>(disp);
    if(immediateBytes) {
        if(!take(d.value,immediateBytes)) return false;
        if(op==0x83) d.value=static_cast<std::uint64_t>(static_cast<std::int8_t>(d.value));
        else if(d.width==8 && immediateBytes==4) d.value=static_cast<std::uint64_t>(static_cast<std::int32_t>(d.value));
    }
    d.length=unsigned(p);output=d;return p>=2 && p<=15;
}
inline DWORD64& FsRegister(CONTEXT& c,unsigned n) {
    switch(n) {case 0:return c.Rax;case 1:return c.Rcx;case 2:return c.Rdx;case 3:return c.Rbx;case 4:return c.Rsp;case 5:return c.Rbp;case 6:return c.Rsi;case 7:return c.Rdi;case 8:return c.R8;case 9:return c.R9;case 10:return c.R10;case 11:return c.R11;case 12:return c.R12;case 13:return c.R13;case 14:return c.R14;default:return c.R15;}
}
// Runs on the existing single cooperative guest worker. No task can interleave
// an emulated read/modify/write; normal atomics and futex remain native/existing.
template<class Memory> inline bool ExecuteSoftwareFs(const SoftwareFsInstruction& d,CONTEXT& c,std::uint64_t& fs,Memory& memory,std::uint64_t& fault) {
    const auto mask=d.width==8?UINT64_MAX:((1ULL<<(d.width*8))-1);
    auto& reg=FsRegister(c,d.reg);const unsigned shift=d.highByte?8:0;
    const auto registerValue=(reg>>shift)&mask;
    auto setReg=[&](std::uint64_t v) {v&=mask;if(d.width>=4) reg=v;else reg=(reg&~(mask<<shift))|(v<<shift);};
    if(d.operation==SoftwareFsInstruction::ReadBase) {setReg(fs);c.Rip+=d.length;return true;}
    if(d.operation==SoftwareFsInstruction::WriteBase) {
        const auto upper=registerValue>>47;
        if(upper!=0 && upper!=0x1ffff) {fault=registerValue;return false;}
        fs=registerValue;c.Rip+=d.length;return true;
    }
    std::uint64_t address=static_cast<std::uint64_t>(d.displacement);
    if(d.base<16) address+=FsRegister(c,d.base);if(d.index<16) address+=FsRegister(c,d.index)<<d.scale;
    if(d.ripRelative) address+=c.Rip+d.length;if(d.address32) address=static_cast<std::uint32_t>(address);
    address+=fs;fault=address;
    std::uint64_t data=0;
    if((!d.memoryDestination || d.operation!=SoftwareFsInstruction::Move) && !memory.CopyIn(&data,address,d.width)) return false;
    auto left=d.memoryDestination?data:registerValue,right=d.immediate?d.value:d.memoryDestination?registerValue:data;
    left&=mask;right&=mask;std::uint64_t value=right;
    switch(d.operation) {case SoftwareFsInstruction::Add:value=left+right;break;case SoftwareFsInstruction::Sub:case SoftwareFsInstruction::Compare:value=left-right;break;case SoftwareFsInstruction::Or:value=left|right;break;case SoftwareFsInstruction::And:case SoftwareFsInstruction::Test:value=left&right;break;case SoftwareFsInstruction::Xor:value=left^right;break;default:break;}
    value&=mask;
    if(d.operation!=SoftwareFsInstruction::Compare && d.operation!=SoftwareFsInstruction::Test) {
        if(d.memoryDestination) {if(!memory.CopyOut(address,&value,d.width)) return false;}else setReg(value);
    }
    if(d.operation!=SoftwareFsInstruction::Move) {
        const auto sign=1ULL<<(d.width*8-1);unsigned flags=0,parity=0;
        for(unsigned i=0;i<8;++i) parity^=unsigned((value>>i)&1);
        if(!parity) flags|=4;if(!value) flags|=64;if(value&sign) flags|=128;
        if(d.operation==SoftwareFsInstruction::Add) {if(left>mask-right) flags|=1;if((~(left^right)&(left^value)&sign)!=0) flags|=2048;if((left^right^value)&16) flags|=16;}
        if(d.operation==SoftwareFsInstruction::Sub || d.operation==SoftwareFsInstruction::Compare) {if(left<right) flags|=1;if(((left^right)&(left^value)&sign)!=0) flags|=2048;if((left^right^value)&16) flags|=16;}
        c.EFlags=(c.EFlags&~0x8d5u)|flags;
    }
    c.Rip+=d.length;return true;
}
} }
