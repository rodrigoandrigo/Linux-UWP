/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
namespace moco { namespace uwp {
constexpr std::size_t NativeSignalDepth=16,NativeSignalFrameBytes=2048;
constexpr std::uint64_t NativeMinSignalStack=16384;
struct NativeSignalStack {std::uint64_t address=0;std::uint32_t flags=2,padding=0;std::uint64_t size=0;};
struct NativeSignalContext {
    std::uint64_t flags=0,link=0;
    NativeSignalStack stack;
    std::array<std::uint64_t,23> registers{};
    std::uint64_t fpregs=0;
    std::array<std::uint64_t,8> reserved{};
    std::array<std::uint64_t,16> mask{};
    std::array<unsigned char,512> fpMemory{};
};
static_assert(sizeof(NativeSignalStack)==24&&offsetof(NativeSignalContext,registers)==40&&offsetof(NativeSignalContext,mask)==296&&sizeof(NativeSignalContext)==936,"Linux x86-64 signal ABI");
constexpr std::size_t NativeSigContextOffset=8,NativeSigInfoOffset=944,NativeSigFpOffset=1096;
struct NativeSignalInfo {
    std::uint32_t pid=0,uid=0;
    std::int32_t code=0,status=0;
    std::uint64_t value=0,address=0;
    bool raw=false;
    std::array<unsigned char,128> bytes{};
    std::array<unsigned char,128> Abi(unsigned signal)const {
        auto out=raw?bytes:std::array<unsigned char,128>{};std::memcpy(out.data(),&signal,4);
        if(!raw){std::memcpy(out.data()+8,&code,4);
            if(code>0&&(signal==4||signal==5||signal==7||signal==8||signal==11)){std::memcpy(out.data()+16,&address,8);}
            else {std::memcpy(out.data()+16,&pid,4);std::memcpy(out.data()+20,&uid,4);if(signal==17&&code>0)std::memcpy(out.data()+24,&status,4);else std::memcpy(out.data()+24,&value,8);}}
        return out;
    }
    static NativeSignalInfo Decode(const std::array<unsigned char,128>& data){NativeSignalInfo info;info.raw=true;info.bytes=data;std::memcpy(&info.pid,data.data()+16,4);std::memcpy(&info.uid,data.data()+20,4);std::memcpy(&info.code,data.data()+8,4);std::memcpy(&info.status,data.data()+24,4);std::memcpy(&info.value,data.data()+24,8);std::memcpy(&info.address,data.data()+16,8);return info;}
};
struct NativeSignalEvent {unsigned signal=0;NativeSignalInfo info;};
} }
