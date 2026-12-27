/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "host_drm.h"
#include "drm_abi.h"
#include "../user/user_devices.h"
#include "../user/diagnostic_log.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <deque>
#include <map>
namespace moco { namespace uwp { namespace kernel {
namespace {
constexpr std::uint32_t CrtcId=41,ConnectorId=42,EncoderId=43;
constexpr std::uint64_t SceneOwner=0x4b4d530000000001ULL,Limit=64*1024*1024;
struct Budget {std::uint64_t bytes=0,next=1;};
struct Buffer final:UserMappedFile {
    std::shared_ptr<Budget> budget;std::vector<unsigned char> bytes;std::uint32_t width,height,pitch;
    Buffer(std::shared_ptr<Budget> b,std::uint32_t w,std::uint32_t h,std::uint32_t p,std::size_t size):budget(std::move(b)),bytes(size),width(w),height(h),pitch(p){device=0x4d4f434f;inode=budget->next++;writable=true;budget->bytes+=size;}
    ~Buffer(){budget->bytes-=bytes.size();}
    std::int64_t Size(std::uint64_t& size)override{size=bytes.size();return 0;}
    std::int64_t Read(std::uint64_t at,void* out,std::size_t size)override{if(at>bytes.size())return 0;size=(std::min)(size,bytes.size()-static_cast<std::size_t>(at));if(size)std::memcpy(out,bytes.data()+at,size);return size;}
    std::int64_t Write(std::uint64_t at,const void* data,std::size_t size)override{if(at>bytes.size() || size>bytes.size()-at)return -22;if(size)std::memcpy(bytes.data()+at,data,size);return size;}
    std::int64_t Flush()override{return 0;}
};
drm::Mode DisplayMode(){drm::Mode mode{};mode.clock=74250;mode.hdisplay=capabilities::Width;mode.hsyncStart=1390;mode.hsyncEnd=1430;mode.htotal=1650;mode.vdisplay=capabilities::Height;mode.vsyncStart=725;mode.vsyncEnd=730;mode.vtotal=750;mode.refresh=capabilities::Refresh;mode.flags=5;mode.type=0x48;std::memcpy(mode.name,"1280x720",9);return mode;}
template<class T> bool Load(UserAddressSpace& memory,std::uint64_t address,T& value,bool output=true){return memory.CopyIn(&value,address,sizeof value) && (!output || memory.CopyOut(address,&value,sizeof value));}
template<class T> std::int64_t Store(UserAddressSpace& memory,std::uint64_t address,const T& value){return memory.CopyOut(address,&value,sizeof value)?0:-14;}
bool Array(UserAddressSpace& memory,std::uint64_t address,std::uint32_t capacity,const void* data,std::size_t count,std::size_t width){const auto size=(std::min)(std::size_t(capacity),count)*width;return !size || memory.CopyOut(address,data,size);}
}
class DrmDevice {
public:
    struct Framebuffer {std::uint64_t owner;std::shared_ptr<Buffer> buffer;};
    explicit DrmDevice(UserDevices& source):devices(source){}
    UserDevices& devices;std::shared_ptr<Budget> budget=std::make_shared<Budget>();
    std::uint64_t master=0,nextFile=1,serial=0;std::uint32_t nextFb=100,active=0,sequence=0;
    std::uint32_t nextBlob=200;std::map<std::uint32_t,drm::Mode> blobs;
    std::array<std::uint64_t,13> state{};
    std::map<std::uint32_t,Framebuffer> frames;
    std::map<std::uint32_t,std::weak_ptr<Buffer>> names;std::uint32_t nextName=1;
    std::int64_t Present(std::uint32_t fb){
        const auto found=frames.find(fb);if(found==frames.end())return -2;const auto& b=*found->second.buffer;
        if(b.width!=UserDevices::Width || b.height!=UserDevices::Height)return -22;
        auto pixels=std::make_shared<std::vector<std::uint32_t>>(std::size_t(b.width)*b.height);
        for(unsigned y=0;y<b.height;++y)for(unsigned x=0;x<b.width;++x){std::uint32_t pixel;std::memcpy(&pixel,b.bytes.data()+std::size_t(y)*b.pitch+x*4,4);(*pixels)[std::size_t(y)*b.width+x]=pixel|0xff000000;}
        bool submitted=false;
        if(devices.Graphics().Available()){
            GpuScene scene;scene.owner=SceneOwner;scene.serial=++serial;GpuSurfaceUpdate surface;
            surface.info.id=1;surface.info.revision=serial;surface.info.width=b.width;surface.info.height=b.height;surface.info.pitch=b.width*4;surface.info.flags=MOCO_GPU_OPAQUE;surface.pixels=pixels;scene.surfaces.push_back(surface);
            moco_gpu_draw draw{};draw.surface=1;draw.transform[0]=draw.transform[3]=1;draw.source[2]=static_cast<float>(b.width);draw.source[3]=static_cast<float>(b.height);draw.clip[2]=b.width;draw.clip[3]=b.height;draw.opacity=1;scene.draws.push_back(draw);submitted=devices.SubmitScene(scene);
        }else submitted=devices.WritePixels(0,0,b.width,b.height,pixels->data(),pixels->size()*4,b.width*4,SceneOwner);
        if(!submitted)return -5;active=fb;++sequence;diagnostics::Emit("drm","M18 KMS scanout submitted; sequence="+std::to_string(sequence));return 0;
    }
    void Disable(){devices.ReleaseScene(SceneOwner);active=0;}
};
struct DrmFile::Impl {
    std::shared_ptr<DrmDevice> device;std::uint64_t id;std::uint32_t nextHandle=1;
    bool atomic=false;
    std::map<std::uint32_t,std::shared_ptr<Buffer>> handles;std::deque<drm::Event> events;
    explicit Impl(std::shared_ptr<DrmDevice> d):device(std::move(d)),id(device->nextFile++){if(!device->master)device->master=id;}
};
DrmFile::DrmFile(std::unique_ptr<Impl> impl):impl_(std::move(impl)){}
std::shared_ptr<DrmFile> DrmFile::Open(UserDevices& devices){if(!devices.drm)devices.drm=std::make_shared<DrmDevice>(devices);return std::shared_ptr<DrmFile>(new DrmFile(std::make_unique<Impl>(devices.drm)));}
DrmFile::~DrmFile(){auto& p=*impl_;auto& d=*p.device;for(auto i=d.frames.begin();i!=d.frames.end();)if(i->second.owner==p.id){if(d.active==i->first)d.Disable();i=d.frames.erase(i);}else ++i;if(d.master==p.id)d.master=0;}
std::shared_ptr<UserMappedFile> DrmFile::Mapping(std::uint64_t token,std::uint64_t length){for(const auto& item:impl_->handles)if((item.second->inode<<12)==token && length && length<=item.second->bytes.size())return item.second;return {};}
std::uint32_t DrmFile::Poll(std::uint32_t events)const{return impl_->events.empty()?0:events&1;}
std::int64_t DrmFile::Read(std::uint64_t address,std::size_t count,UserAddressSpace& memory){if(count<sizeof(drm::Event))return -22;auto& events=impl_->events;if(events.empty())return -11;std::vector<drm::Event> output;const auto size=(std::min)(events.size(),count/sizeof(drm::Event));for(std::size_t i=0;i<size;++i)output.push_back(events[i]);if(!memory.CopyOut(address,output.data(),output.size()*sizeof(drm::Event)))return -14;events.erase(events.begin(),events.begin()+size);return size*sizeof(drm::Event);}
std::int64_t DrmFile::Control(std::uint32_t command,std::uint64_t address,UserAddressSpace& memory){
    auto& p=*impl_;auto& d=*p.device;using namespace drm;
    // Fixed primary plane properties: connector CRTC, CRTC ACTIVE/MODE,
    // plane FB/CRTC and unscaled 1280x720 source/destination geometry.
    const char* propertyNames[]={"CRTC_ID","ACTIVE","MODE_ID","FB_ID","CRTC_ID","CRTC_X","CRTC_Y","CRTC_W","CRTC_H","SRC_X","SRC_Y","SRC_W","SRC_H"};
    auto properties=[&](std::uint32_t object){std::vector<std::uint32_t> ids;if(object==ConnectorId)ids={1};else if(object==CrtcId)ids={2,3};else if(object==44)ids={4,5,6,7,8,9,10,11,12,13};return ids;};
    if(command==Io(3,0xb5,16)){struct R{std::uint64_t ptr;std::uint32_t count,pad;}v{};if(!Load(memory,address,v))return -14;const std::uint32_t id=44;if(!Array(memory,v.ptr,v.count,&id,1,4))return -14;v.count=1;return Store(memory,address,v);}
    if(command==Io(3,0xb6,32)){struct R{std::uint32_t id,crtc,fb,possible,gamma,count;std::uint64_t formats;}v{};if(!Load(memory,address,v))return -14;if(v.id!=44)return -2;const std::uint32_t format=Xrgb8888;if(!Array(memory,v.formats,v.count,&format,1,4))return -14;v.count=1;v.possible=1;v.gamma=0;v.crtc=d.active?CrtcId:0;v.fb=d.active;return Store(memory,address,v);}
    if(command==Io(3,0xb9,32)){struct R{std::uint64_t props,values;std::uint32_t count,id,type,pad;}v{};if(!Load(memory,address,v))return -14;auto ids=properties(v.id);const auto expected=v.id==CrtcId?0xccccccccu:v.id==ConnectorId?0xc0c0c0c0u:0xeeeeeeeeu;if(ids.empty() || v.type!=expected)return -2;std::vector<std::uint64_t> values;for(auto id:ids)values.push_back(d.state[id-1]);if(!Array(memory,v.props,v.count,ids.data(),ids.size(),4)||!Array(memory,v.values,v.count,values.data(),values.size(),8))return -14;v.count=static_cast<std::uint32_t>(ids.size());return Store(memory,address,v);}
    if(command==Io(3,0xaa,64)){struct R{std::uint64_t values,enums;std::uint32_t id,flags;char name[32];std::uint32_t count,enumsCount;}v{};if(!Load(memory,address,v))return -14;if(!v.id || v.id>13)return -2;const std::uint64_t range[]={0,0xffffffffULL};const bool object=v.id==1||v.id==4||v.id==5;v.flags=0x80000000u|(v.id==3?16u:object?64u:2u);if(!object && v.id!=3 && !Array(memory,v.values,v.count,range,2,8))return -14;v.count=object||v.id==3?0:2;v.enumsCount=0;std::memset(v.name,0,32);std::memcpy(v.name,propertyNames[v.id-1],std::strlen(propertyNames[v.id-1]));return Store(memory,address,v);}
    if(command==Io(3,0xbd,16)){struct R{std::uint64_t data;std::uint32_t length,id;}v{};if(!Load(memory,address,v))return -14;if(v.length!=sizeof(Mode))return -22;Mode mode{};if(!memory.CopyIn(&mode,v.data,sizeof mode))return -14;const auto supported=DisplayMode();if(std::memcmp(&mode,&supported,sizeof mode))return -22;if(d.blobs.size()>=64)return -28;v.id=d.nextBlob;const auto e=Store(memory,address,v);if(e)return e;d.blobs.emplace(d.nextBlob++,mode);return 0;}
    if(command==Io(3,0xbe,4)){std::uint32_t id;if(!memory.CopyIn(&id,address,4))return -14;return d.blobs.erase(id)?0:-2;}
    if(command==Io(3,0xac,16)){struct R{std::uint32_t id,length;std::uint64_t data;}v{};if(!Load(memory,address,v))return -14;const auto found=d.blobs.find(v.id);if(found==d.blobs.end())return -2;if(v.length>=sizeof(Mode)&&!memory.CopyOut(v.data,&found->second,sizeof(Mode)))return -14;v.length=sizeof(Mode);return Store(memory,address,v);}
    if(command==Io(3,0xbc,56)){
        struct R{std::uint32_t flags,count;std::uint64_t objects,counts,props,values,reserved,user;}v{};if(!Load(memory,address,v,false))return -14;
        if(!p.atomic || d.master!=p.id)return -13;if(v.reserved || v.count>3 || (v.flags&~0x701u) || (v.flags&0x200) || ((v.flags&0x100)&&(v.flags&1)))return -22;
        auto next=d.state;std::array<bool,13> seen{};std::array<bool,3> objects{};std::size_t offset=0;
        for(unsigned i=0;i<v.count;++i){std::uint32_t id,n;if(!memory.CopyIn(&id,v.objects+4ULL*i,4)||!memory.CopyIn(&n,v.counts+4ULL*i,4))return -14;auto ids=properties(id);if(ids.empty()||n>13)return -22;const unsigned oi=id==ConnectorId?0:id==CrtcId?1:2;if(objects[oi])return -22;objects[oi]=true;
            for(unsigned j=0;j<n;++j){std::uint32_t prop;std::uint64_t value;if(!memory.CopyIn(&prop,v.props+4ULL*offset,4)||!memory.CopyIn(&value,v.values+8ULL*offset,8))return -14;++offset;if(std::find(ids.begin(),ids.end(),prop)==ids.end()||seen[prop-1])return -22;seen[prop-1]=true;next[prop-1]=value;}}
        const bool enabled=next[1]!=0;if(next[1]>1)return -22;
        if(enabled){if(next[0]!=CrtcId||next[4]!=CrtcId||!next[2]||!next[3]||next[5]||next[6]||next[7]!=1280||next[8]!=720||next[9]||next[10]||next[11]!=(1280ULL<<16)||next[12]!=(720ULL<<16))return -22;
            const auto fb=d.frames.find(static_cast<std::uint32_t>(next[3]));if(next[3]>0xffffffffULL||fb==d.frames.end()||fb->second.owner!=p.id)return -2;if(fb->second.buffer->width!=1280||fb->second.buffer->height!=720)return -22;
            if(next[2]!=d.state[2] && (next[2]>0xffffffffULL||d.blobs.find(static_cast<std::uint32_t>(next[2]))==d.blobs.end()))return -2;
        }else if(next[0]||next[2]||next[3]||next[4])return -22;
        if(!(v.flags&0x400) && (next[0]!=d.state[0]||next[1]!=d.state[1]||next[2]!=d.state[2]))return -22;
        if((v.flags&1)&&(!enabled||p.events.size()>=64))return -16;
        if(v.flags&0x100)return 0;
        if(enabled){const auto error=d.Present(static_cast<std::uint32_t>(next[3]));if(error)return error;}else d.Disable();
        d.state=next;
        if(v.flags&1){const auto us=std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();p.events.push_back({2,sizeof(Event),v.user,static_cast<std::uint32_t>(us/1000000),static_cast<std::uint32_t>(us%1000000),d.sequence,CrtcId});}
        diagnostics::Emit("drm","atomic virtual commit applied");return 0;
    }
    // GEM names share the existing mapped storage across DRM opens on this device.
    if(command==Io(3,0x0a,8)){
        std::array<std::uint32_t,2> v{};if(!Load(memory,address,v))return -14;
        const auto found=p.handles.find(v[0]);if(found==p.handles.end())return -2;
        for(auto i=d.names.begin();i!=d.names.end();){auto b=i->second.lock();if(!b)i=d.names.erase(i);else{if(b==found->second){v[1]=i->first;return Store(memory,address,v);}++i;}}
        if(!d.nextName)return -28;v[1]=d.nextName;const auto error=Store(memory,address,v);if(error)return error;
        d.names.emplace(d.nextName++,found->second);return 0;
    }
    if(command==Io(3,0x0b,16)){
        struct Open {std::uint32_t name,handle;std::uint64_t size;} v{};if(!Load(memory,address,v))return -14;
        const auto found=d.names.find(v.name);if(found==d.names.end())return -2;auto buffer=found->second.lock();if(!buffer){d.names.erase(found);return -2;}
        for(const auto& item:p.handles)if(item.second==buffer){v.handle=item.first;v.size=buffer->bytes.size();return Store(memory,address,v);}
        if(p.handles.size()>=16 || !p.nextHandle)return -12;v.handle=p.nextHandle;v.size=buffer->bytes.size();const auto error=Store(memory,address,v);if(error)return error;
        p.handles.emplace(p.nextHandle++,std::move(buffer));return 0;
    }
    if(command==Io(0,0x1e,0)){if(d.master && d.master!=p.id)return -16;d.master=p.id;return 0;}
    if(command==Io(0,0x1f,0)){if(d.master!=p.id)return -13;d.master=0;return 0;}
    if(command==Io(3,0x07,16)){std::array<std::int32_t,4> v{};if(!Load(memory,address,v))return -14;
        if((v[0]!=-1 && v[0]!=1) || (v[1]!=-1 && (v[1]<0 || v[1]>4)) || (v[2]!=-1 && v[2]!=1) || (v[3]!=-1 && v[3]!=0))return -22;
        v={{1,4,1,0}};return Store(memory,address,v);}
    if(command==Io(3,0x01,16)){std::array<std::uint64_t,2> v{};if(!Load(memory,address,v))return -14;v[0]=0;return Store(memory,address,v);}
    if(command==Io(3,0,sizeof(Version))){Version v{};if(!Load(memory,address,v))return -14;const auto& name=capabilities::VideoDriver;const char date[]="20261225";const auto& description=capabilities::VideoDescription;
        if(!Array(memory,v.name,static_cast<std::uint32_t>((std::min)(v.nameLength,std::uint64_t(1024))),name,sizeof name-1,1) || !Array(memory,v.date,static_cast<std::uint32_t>((std::min)(v.dateLength,std::uint64_t(1024))),date,sizeof date-1,1) || !Array(memory,v.description,static_cast<std::uint32_t>((std::min)(v.descriptionLength,std::uint64_t(1024))),description,sizeof description-1,1))return -14;
        v.major=1;v.minor=0;v.patch=0;v.nameLength=sizeof name-1;v.dateLength=sizeof date-1;v.descriptionLength=sizeof description-1;return Store(memory,address,v);}
    if(command==Io(3,0x0c,sizeof(Cap))){Cap v{};if(!Load(memory,address,v))return -14;switch(v.capability){case 1:v.value=1;break;case 3:v.value=24;break;case 4:case 6:case 0x12:v.value=1;break;case 2:case 5:case 7:case 8:case 9:case 0x10:case 0x13:case 0x14:case 0x15:v.value=0;break;default:return -22;}return Store(memory,address,v);}
    if(command==Io(1,0x0d,sizeof(Cap))){Cap v{};if(!Load(memory,address,v,false))return -14;if((v.capability!=2 && v.capability!=3) || v.value>1)return -95;if(v.capability==3)p.atomic=v.value!=0;return 0;} // No atomic, universal planes, or leases advertised.
    if(command==Io(3,0xa0,sizeof(Resources))){Resources v{};if(!Load(memory,address,v))return -14;std::vector<std::uint32_t> frames;for(const auto& f:d.frames)if(f.second.owner==p.id)frames.push_back(f.first);
        if(!Array(memory,v.fbs,v.countFbs,frames.data(),frames.size(),4) || !Array(memory,v.crtcs,v.countCrtcs,&CrtcId,1,4) || !Array(memory,v.connectors,v.countConnectors,&ConnectorId,1,4) || !Array(memory,v.encoders,v.countEncoders,&EncoderId,1,4))return -14;
        v.countFbs=static_cast<std::uint32_t>(frames.size());v.countCrtcs=v.countConnectors=v.countEncoders=1;v.minWidth=v.maxWidth=1280;v.minHeight=v.maxHeight=720;return Store(memory,address,v);}
    if(command==Io(3,0xa7,sizeof(Connector))){Connector v{};if(!Load(memory,address,v))return -14;if(v.id!=ConnectorId)return -2;const auto mode=DisplayMode();
        if(!Array(memory,v.modes,v.countModes,&mode,1,sizeof mode) || !Array(memory,v.encoders,v.countEncoders,&EncoderId,1,4))return -14;
        v.countModes=v.countEncoders=1;v.countProperties=0;v.encoder=EncoderId;v.type=15;v.typeId=1;v.connection=1;v.mmWidth=0;v.mmHeight=0;v.subpixel=1;return Store(memory,address,v);}
    if(command==Io(3,0xa6,sizeof(Encoder))){Encoder v{};if(!Load(memory,address,v))return -14;if(v.id!=EncoderId)return -2;v.type=5;v.crtc=CrtcId;v.possibleCrtcs=1;v.possibleClones=0;return Store(memory,address,v);}
    if(command==Io(3,0xa1,sizeof(Crtc))){Crtc v{};if(!Load(memory,address,v))return -14;if(v.id!=CrtcId)return -2;v.fb=d.active;v.x=v.y=v.gammaSize=0;v.modeValid=d.active?1:0;v.mode=d.active?DisplayMode():drm::Mode{};return Store(memory,address,v);}
    if(command==Io(3,0xb2,sizeof(Dumb))){Dumb v{};if(!Load(memory,address,v))return -14;if(!v.width || !v.height || v.width>4096 || v.height>4096 || v.bpp!=32 || v.flags)return -22;
        const auto pitch=(std::uint64_t(v.width)*4+63)&~std::uint64_t(63),size=(pitch*v.height+4095)&~std::uint64_t(4095);if(size>Limit || size>Limit-d.budget->bytes || p.handles.size()>=16)return -12;
        const auto handle=p.nextHandle++;auto buffer=std::make_shared<Buffer>(d.budget,v.width,v.height,static_cast<std::uint32_t>(pitch),static_cast<std::size_t>(size));p.handles.emplace(handle,buffer);v.handle=handle;v.pitch=static_cast<std::uint32_t>(pitch);v.size=size;return Store(memory,address,v);}
    if(command==Io(3,0xb3,sizeof(Map))){Map v{};if(!Load(memory,address,v))return -14;const auto found=p.handles.find(v.handle);if(found==p.handles.end())return -2;v.offset=found->second->inode<<12;return Store(memory,address,v);}
    if(command==Io(3,0xb4,4) || command==Io(1,0x09,sizeof(GemClose))){GemClose v{};const auto size=command==Io(3,0xb4,4)?4u:8u;if(!memory.CopyIn(&v,address,size) || (size==4 && !memory.CopyOut(address,&v,4)))return -14;const auto found=p.handles.find(v.handle);if(found==p.handles.end())return -2;p.handles.erase(found);return 0;}
    if(command==Io(3,0xae,sizeof(Fb)) || command==Io(3,0xb8,sizeof(Fb2))){Fb first{};Fb2 second{};const bool legacy=command==Io(3,0xae,sizeof(Fb));
        if(legacy?!Load(memory,address,first):!Load(memory,address,second))return -14;
        const auto handle=legacy?first.handle:second.handles[0];const auto found=p.handles.find(handle);if(found==p.handles.end())return -2;const auto& b=*found->second;
        if(legacy?(first.bpp!=32 || first.depth!=24 || first.width!=b.width || first.height!=b.height || first.pitch!=b.pitch):(second.format!=Xrgb8888 || second.flags || second.width!=b.width || second.height!=b.height || second.pitches[0]!=b.pitch || second.offsets[0]))return -22;
        if(!legacy)for(unsigned i=0;i<4;++i)if(second.modifiers[i] || (i && (second.handles[i] || second.pitches[i] || second.offsets[i])))return -22;
        if(d.frames.size()>=64)return -28;const auto id=d.nextFb++;d.frames.emplace(id,DrmDevice::Framebuffer{p.id,found->second});if(legacy){first.id=id;return Store(memory,address,first);}second.id=id;return Store(memory,address,second);}
    if(command==Io(3,0xad,sizeof(Fb))){Fb v{};if(!Load(memory,address,v))return -14;const auto found=d.frames.find(v.id);if(found==d.frames.end() || found->second.owner!=p.id)return -2;const auto& b=*found->second.buffer;v.width=b.width;v.height=b.height;v.pitch=b.pitch;v.bpp=32;v.depth=24;v.handle=0;for(const auto& h:p.handles)if(h.second==found->second.buffer){v.handle=h.first;break;}return Store(memory,address,v);}
    if(command==Io(3,0xaf,4)){std::uint32_t id=0;if(!memory.CopyIn(&id,address,4) || !memory.CopyOut(address,&id,4))return -14;const auto found=d.frames.find(id);if(found==d.frames.end() || found->second.owner!=p.id)return -2;if(d.active==id)d.Disable();d.frames.erase(found);return 0;}
    if(command==Io(3,0xa2,sizeof(Crtc))){Crtc v{};if(!Load(memory,address,v))return -14;if(d.master!=p.id)return -13;if(v.id!=CrtcId || v.x || v.y)return -22;
        if(!v.modeValid){if(v.fb || v.countConnectors)return -22;d.Disable();return 0;}
        const auto mode=DisplayMode();if(std::memcmp(&mode,&v.mode,sizeof mode) || v.countConnectors!=1)return -22;std::uint32_t connector=0;if(!memory.CopyIn(&connector,v.connectors,4))return -14;if(connector!=ConnectorId)return -22;
        const auto fb=d.frames.find(v.fb);if(fb==d.frames.end() || fb->second.owner!=p.id)return -2;return d.Present(v.fb);}
    if(command==Io(3,0xb0,sizeof(Flip))){Flip v{};if(!Load(memory,address,v))return -14;if(d.master!=p.id)return -13;if(v.crtc!=CrtcId || !d.active || (v.flags&~1u) || v.reserved)return -22;
        const auto fb=d.frames.find(v.fb);if(fb==d.frames.end() || fb->second.owner!=p.id)return -2;if((v.flags&1) && p.events.size()>=64)return -16;
        const auto error=d.Present(v.fb);if(error)return error;if(v.flags&1){const auto us=std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();p.events.push_back({2,sizeof(Event),v.user,static_cast<std::uint32_t>(us/1000000),static_cast<std::uint32_t>(us%1000000),d.sequence,CrtcId});}return 0;}
    if(command==Io(3,0xb1,sizeof(Dirty))){Dirty v{};if(!Load(memory,address,v))return -14;if(d.master!=p.id)return -13;if(v.flags || v.count || v.clips)return -95;const auto fb=d.frames.find(v.fb);if(fb==d.frames.end() || fb->second.owner!=p.id)return -2;return d.active==v.fb?d.Present(v.fb):0;}
    return -25;
}
} } }

