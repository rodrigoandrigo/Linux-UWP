/* SPDX-License-Identifier: MIT */
#pragma once
#include <cstdint>
// Fixed-width Linux x86-64 DRM UAPI layout, checked against libdrm by the guest.
namespace moco { namespace uwp { namespace kernel { namespace drm {
struct Version {std::int32_t major,minor,patch,pad;std::uint64_t nameLength,name,dateLength,date,descriptionLength,description;};
struct Cap {std::uint64_t capability,value;};
struct Mode {std::uint32_t clock;std::uint16_t hdisplay,hsyncStart,hsyncEnd,htotal,hskew,vdisplay,vsyncStart,vsyncEnd,vtotal,vscan;std::uint32_t refresh,flags,type;char name[32];};
struct Resources {std::uint64_t fbs,crtcs,connectors,encoders;std::uint32_t countFbs,countCrtcs,countConnectors,countEncoders,minWidth,maxWidth,minHeight,maxHeight;};
struct Connector {std::uint64_t encoders,modes,properties,values;std::uint32_t countModes,countProperties,countEncoders,encoder,id,type,typeId,connection,mmWidth,mmHeight,subpixel,pad;};
struct Encoder {std::uint32_t id,type,crtc,possibleCrtcs,possibleClones;};
struct Crtc {std::uint64_t connectors;std::uint32_t countConnectors,id,fb,x,y,gammaSize,modeValid;Mode mode;};
struct Fb {std::uint32_t id,width,height,pitch,bpp,depth,handle;};
struct Fb2 {std::uint32_t id,width,height,format,flags,handles[4],pitches[4],offsets[4];std::uint64_t modifiers[4];};
struct Dumb {std::uint32_t height,width,bpp,flags,handle,pitch;std::uint64_t size;};
struct Map {std::uint32_t handle,pad;std::uint64_t offset;};
struct GemClose {std::uint32_t handle,pad;};
struct Flip {std::uint32_t crtc,fb,flags,reserved;std::uint64_t user;};
struct Event {std::uint32_t type,length;std::uint64_t user;std::uint32_t seconds,microseconds,sequence,crtc;};
struct Dirty {std::uint32_t fb,flags,color,count;std::uint64_t clips;};
static_assert(sizeof(Version)==64 && sizeof(Mode)==68 && sizeof(Resources)==64 && sizeof(Connector)==80 && sizeof(Crtc)==104 && sizeof(Fb2)==104 && sizeof(Dumb)==32 && sizeof(Event)==32,"DRM LP64 UAPI");
constexpr std::uint32_t Io(unsigned direction,unsigned number,unsigned size){return (direction<<30)|(size<<16)|(0x64u<<8)|number;}
constexpr std::uint32_t Xrgb8888=0x34325258;
} } } }
