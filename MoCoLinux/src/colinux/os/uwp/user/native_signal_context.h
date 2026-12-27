/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include "native_signal_abi.h"
#include <windows.h>
namespace moco { namespace uwp {
inline void NativeSaveSignalContext(const CONTEXT& c,NativeSignalContext& u){
    u.registers={{c.R8,c.R9,c.R10,c.R11,c.R12,c.R13,c.R14,c.R15,c.Rdi,c.Rsi,c.Rbp,c.Rbx,c.Rdx,c.Rax,c.Rcx,c.Rsp,c.Rip,c.EFlags,c.SegCs,0,0,0,0}};
    static_assert(sizeof(c.FltSave)==512,"FXSAVE signal state");std::memcpy(u.fpMemory.data(),&c.FltSave,512);
}
inline void NativeLoadSignalContext(CONTEXT& c,const NativeSignalContext& u){
    const auto& r=u.registers;c.R8=r[0];c.R9=r[1];c.R10=r[2];c.R11=r[3];c.R12=r[4];c.R13=r[5];c.R14=r[6];c.R15=r[7];c.Rdi=r[8];c.Rsi=r[9];c.Rbp=r[10];c.Rbx=r[11];c.Rdx=r[12];c.Rax=r[13];c.Rcx=r[14];c.Rsp=r[15];c.Rip=r[16];
    constexpr DWORD userFlags=0x00250dd5;c.EFlags=(c.EFlags&~userFlags)|(static_cast<DWORD>(r[17])&userFlags);
}
} }
