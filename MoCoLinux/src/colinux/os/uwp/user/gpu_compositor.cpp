/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "gpu_compositor.h"
#include "diagnostic_log.h"
#include <d3d11_4.h>
#include <d2d1_3.h>
#include <dxgi1_2.h>
#include <wrl/client.h>
#include <mutex>
#include <unordered_map>
#include <cmath>
#include <cstring>
#include <algorithm>
namespace moco { namespace uwp {
using Microsoft::WRL::ComPtr;
struct GpuCompositor::Impl {
    mutable std::mutex mutex;
    ComPtr<ID3D11Device> device;ComPtr<ID3D11DeviceContext> immediate;
    ComPtr<ID2D1Factory1> factory;ComPtr<ID2D1Device> d2device;ComPtr<ID2D1DeviceContext> context;
    ComPtr<ID3D11Texture2D> front,back,staging;
    ComPtr<ID2D1Bitmap1> frontTarget,backTarget;
    ComPtr<ID2D1SolidColorBrush> brush;
    struct Texture {std::uint64_t revision=0;ComPtr<ID2D1Bitmap1> bitmap;};
    std::unordered_map<std::uint64_t,Texture> textures;
    GpuScene scene;bool valid=false,lost=false,dirty=false;
    moco_gpu_stats stats{1,0,0,0,0,0,0,0};std::string adapter;
    void DropDevice(){textures.clear();brush.Reset();frontTarget.Reset();backTarget.Reset();front.Reset();back.Reset();staging.Reset();context.Reset();d2device.Reset();factory.Reset();immediate.Reset();device.Reset();}
    bool Bind(ID3D11Device* next) {
        DropDevice();struct Guard {Impl* self;bool committed=false;~Guard(){if(!committed)self->DropDevice();}} guard{this};device=next;device->GetImmediateContext(&immediate);
        ComPtr<ID3D11Multithread> protection;if(FAILED(immediate.As(&protection)))return false;protection->SetMultithreadProtected(TRUE);
        ComPtr<IDXGIDevice> dxgi;if(FAILED(device.As(&dxgi)))return false;ComPtr<IDXGIAdapter> gpu;DXGI_ADAPTER_DESC description{};
        if(FAILED(dxgi->GetAdapter(&gpu)) || FAILED(gpu->GetDesc(&description)))return false;
        adapter.clear();for(auto c:description.Description){if(!c)break;adapter+=c<128?static_cast<char>(c):'?';}
        ComPtr<IDXGIAdapter1> gpu1;DXGI_ADAPTER_DESC1 desc1{};
        stats.hardware=SUCCEEDED(gpu.As(&gpu1)) && SUCCEEDED(gpu1->GetDesc1(&desc1)) && !(desc1.Flags&DXGI_ADAPTER_FLAG_SOFTWARE);
        D2D1_FACTORY_OPTIONS options{};
        if(FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_MULTI_THREADED,__uuidof(ID2D1Factory1),&options,&factory)) ||
           FAILED(factory->CreateDevice(dxgi.Get(),&d2device)) || FAILED(d2device->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE,&context)))return false;
        context->SetDpi(96,96);context->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);
        D3D11_TEXTURE2D_DESC desc{};desc.Width=1280;desc.Height=720;desc.MipLevels=desc.ArraySize=1;desc.SampleDesc.Count=1;
        desc.Format=DXGI_FORMAT_B8G8R8A8_UNORM;desc.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
        auto target=[&](ComPtr<ID3D11Texture2D>& texture,ComPtr<ID2D1Bitmap1>& bitmap){
            if(FAILED(device->CreateTexture2D(&desc,nullptr,&texture)))return false;
            ComPtr<IDXGISurface> surface;if(FAILED(texture.As(&surface)))return false;
            const auto properties=D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET,D2D1::PixelFormat(desc.Format,D2D1_ALPHA_MODE_PREMULTIPLIED),96,96);
            return SUCCEEDED(context->CreateBitmapFromDxgiSurface(surface.Get(),&properties,&bitmap));
        };
        if(!target(front,frontTarget) || !target(back,backTarget) || FAILED(context->CreateSolidColorBrush(D2D1::ColorF(0,0,0,1),&brush)))return false;
        guard.committed=true;++stats.device_epoch;dirty=valid;lost=false;
        diagnostics::Emit("graphics","M15 renderer=D3D11/Direct2D; hardware="+std::to_string(stats.hardware)+"; adapter="+adapter+"; epoch="+std::to_string(stats.device_epoch));return true;
    }
    bool Ensure() {
        if(device)return true;if(lost)return false;
        ComPtr<ID3D11Device> next;
        const D3D_FEATURE_LEVEL levels[]={D3D_FEATURE_LEVEL_11_1,D3D_FEATURE_LEVEL_11_0,D3D_FEATURE_LEVEL_10_1,D3D_FEATURE_LEVEL_10_0};
        auto result=D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,levels,4,D3D11_SDK_VERSION,&next,nullptr,nullptr);
        if(FAILED(result))result=D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,levels,4,D3D11_SDK_VERSION,&next,nullptr,nullptr);
        return SUCCEEDED(result) && Bind(next.Get());
    }
    bool Render(const GpuScene& input) {
        if(!Ensure())return false;
        for(const auto& item:input.surfaces) {
            if(item.info.flags&MOCO_GPU_SOLID)continue;
            auto& texture=textures[item.info.id];if(texture.bitmap && texture.revision==item.info.revision)continue;
            const auto props=D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_NONE,D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,(item.info.flags&MOCO_GPU_OPAQUE)?D2D1_ALPHA_MODE_IGNORE:D2D1_ALPHA_MODE_PREMULTIPLIED),96,96);
            const auto size=texture.bitmap?texture.bitmap->GetPixelSize():D2D1::SizeU(0,0);
            if(texture.bitmap && size.width==item.info.width && size.height==item.info.height && texture.bitmap->GetPixelFormat().alphaMode==props.pixelFormat.alphaMode) {
                if(FAILED(texture.bitmap->CopyFromMemory(nullptr,item.pixels->data(),item.info.width*4)))return false;
            }else {texture.bitmap.Reset();if(FAILED(context->CreateBitmap(D2D1::SizeU(item.info.width,item.info.height),item.pixels->data(),item.info.width*4,&props,&texture.bitmap)))return false;}
            texture.revision=item.info.revision;++stats.uploads;
        }
        std::unordered_map<std::uint64_t,const GpuSurfaceUpdate*> index;
        for(const auto& item:input.surfaces)index.emplace(item.info.id,&item);
        context->SetTarget(backTarget.Get());context->BeginDraw();context->SetTransform(D2D1::Matrix3x2F::Identity());context->Clear(D2D1::ColorF(0,0,0,1));
        for(const auto& draw:input.draws) {
            const auto& item=*index.at(draw.surface);
            context->SetTransform(D2D1::Matrix3x2F::Identity());
            context->PushAxisAlignedClip(D2D1::RectF(float(draw.clip[0]),float(draw.clip[1]),float(draw.clip[2]),float(draw.clip[3])),D2D1_ANTIALIAS_MODE_ALIASED);
            context->SetTransform(D2D1::Matrix3x2F(draw.transform[0],draw.transform[1],draw.transform[2],draw.transform[3],draw.transform[4],draw.transform[5]));
            const auto rect=D2D1::RectF(draw.source[0],draw.source[1],draw.source[2],draw.source[3]);
            if(item.info.flags&MOCO_GPU_SOLID){brush->SetColor(D2D1::ColorF(item.info.color[0],item.info.color[1],item.info.color[2],item.info.color[3]));brush->SetOpacity(draw.opacity);context->FillRectangle(rect,brush.Get());}
            else context->DrawBitmap(textures.at(draw.surface).bitmap.Get(),rect,draw.opacity,draw.filter?D2D1_INTERPOLATION_MODE_LINEAR:D2D1_INTERPOLATION_MODE_NEAREST_NEIGHBOR,rect);
            context->PopAxisAlignedClip();
        }
        const auto result=context->EndDraw();context->SetTarget(nullptr);
        if(FAILED(result)) {
            diagnostics::Emit("graphics","M15 composition failed; HRESULT="+std::to_string(result));
            if(result==D2DERR_RECREATE_TARGET || result==DXGI_ERROR_DEVICE_REMOVED || result==DXGI_ERROR_DEVICE_RESET){DropDevice();lost=true;}
            return false;
        }
        std::swap(front,back);std::swap(frontTarget,backTarget);++stats.frames;stats.draws+=input.draws.size();dirty=false;
        for(auto it=textures.begin();it!=textures.end();)if(index.find(it->first)==index.end())it=textures.erase(it);else ++it;
        return true;
    }
};
GpuCompositor::GpuCompositor():impl_(new Impl){}
GpuCompositor::~GpuCompositor()=default;
bool GpuCompositor::Available(){std::lock_guard<std::mutex> lock(impl_->mutex);return impl_->Ensure();}
bool GpuCompositor::HasScene()const{std::lock_guard<std::mutex> lock(impl_->mutex);return impl_->valid;}
moco_gpu_stats GpuCompositor::Statistics()const{std::lock_guard<std::mutex> lock(impl_->mutex);return impl_->stats;}
std::string GpuCompositor::Adapter()const{std::lock_guard<std::mutex> lock(impl_->mutex);return impl_->adapter;}
void GpuCompositor::Clear(){std::lock_guard<std::mutex> lock(impl_->mutex);impl_->scene={};impl_->textures.clear();impl_->valid=impl_->dirty=false;}
bool GpuCompositor::Attach(ID3D11Device* device){std::lock_guard<std::mutex> lock(impl_->mutex);if(!device){impl_->DropDevice();impl_->lost=true;impl_->dirty=impl_->valid;return true;}if(impl_->device.Get()==device)return true;return impl_->Bind(device) && (!impl_->valid || impl_->Render(impl_->scene));}
bool GpuCompositor::ImportTexture(void* handle,void* fenceHandle,std::uint64_t ready,std::uint64_t released){
    std::lock_guard<std::mutex> lock(impl_->mutex);if(!handle||!impl_->Ensure())return false;
    ComPtr<ID3D11Device1> device;ComPtr<ID3D11Texture2D> texture;
    if(FAILED(impl_->device.As(&device))||FAILED(device->OpenSharedResource1(handle,IID_PPV_ARGS(&texture))))return false;
    D3D11_TEXTURE2D_DESC desc{};texture->GetDesc(&desc);if(desc.Width!=1280||desc.Height!=720||desc.Format!=DXGI_FORMAT_B8G8R8A8_UNORM||desc.MipLevels!=1||desc.ArraySize!=1||desc.SampleDesc.Count!=1)return false;
    ComPtr<ID3D11Device5> d5;ComPtr<ID3D11DeviceContext4> c4;ComPtr<ID3D11Fence> fence;
    if(FAILED(device.As(&d5))||FAILED(impl_->immediate.As(&c4))||FAILED(d5->OpenSharedFence(fenceHandle,IID_PPV_ARGS(&fence)))||FAILED(c4->Wait(fence.Get(),ready)))return false;
    impl_->immediate->CopyResource(impl_->front.Get(),texture.Get());if(FAILED(c4->Signal(fence.Get(),released)))return false;impl_->immediate->Flush();impl_->scene={};impl_->valid=true;impl_->dirty=false;++impl_->stats.frames;return true;
}
bool GpuCompositor::Submit(const GpuScene& value) {
    std::lock_guard<std::mutex> lock(impl_->mutex);auto candidate=value;
    if(!value.serial || value.surfaces.size()>MOCO_GPU_MAX_SURFACES || value.draws.size()>MOCO_GPU_MAX_DRAWS || (impl_->valid && value.owner==impl_->scene.owner && value.serial<=impl_->scene.serial))return false;
    std::unordered_map<std::uint64_t,const GpuSurfaceUpdate*> previous,index;std::size_t total=0;
    if(impl_->valid && value.owner==impl_->scene.owner)for(const auto& item:impl_->scene.surfaces)previous.emplace(item.info.id,&item);
    for(auto& item:candidate.surfaces) {
        auto& info=item.info;
        if(!info.id || !info.revision || !info.width || !info.height || info.width>4096 || info.height>4096 || (info.flags&~3U) || !index.emplace(info.id,&item).second)return false;
        for(const auto color:info.color)if(!std::isfinite(color) || color<0 || color>1)return false;
        if(!(info.flags&MOCO_GPU_SOLID)) {
            const auto count=std::size_t(info.width)*info.height;if(count>16*1024*1024-total)return false;total+=count;
            const auto old=previous.find(info.id);
            if(!item.pixels){if(old==previous.end() || old->second->info.revision!=info.revision || old->second->info.width!=info.width || old->second->info.height!=info.height || old->second->info.flags!=info.flags)return false;item.pixels=old->second->pixels;}
            else {if(item.pixels->size()!=count || (old!=previous.end() && info.revision<=old->second->info.revision))return false;}
        }
    }
    for(const auto& draw:candidate.draws) {
        const auto surface=index.find(draw.surface);if(surface==index.end())return false;
        if(!std::isfinite(draw.opacity) || draw.opacity<0 || draw.opacity>1 || draw.filter>1)return false;
        for(const auto entry:draw.transform)if(!std::isfinite(entry) || std::abs(entry)>65536)return false;
        for(const auto entry:draw.source)if(!std::isfinite(entry) || entry<0)return false;
        if(draw.source[2]<draw.source[0] || draw.source[3]<draw.source[1] || draw.source[2]>surface->second->info.width || draw.source[3]>surface->second->info.height)return false;
        if(draw.clip[0]<0 || draw.clip[1]<0 || draw.clip[2]>1280 || draw.clip[3]>720 || draw.clip[2]<draw.clip[0] || draw.clip[3]<draw.clip[1])return false;
    }
    if(impl_->valid && value.owner!=impl_->scene.owner)impl_->textures.clear();
    if(!impl_->lost && !impl_->Render(candidate) && !impl_->lost)return false;
    impl_->scene=std::move(candidate);impl_->valid=true;impl_->dirty=impl_->lost;return true;
}
bool GpuCompositor::Snapshot(std::vector<std::uint32_t>& pixels) {
    std::lock_guard<std::mutex> lock(impl_->mutex);if(!impl_->valid || (impl_->dirty && !impl_->Render(impl_->scene)) || !impl_->device)return false;
    if(!impl_->staging){D3D11_TEXTURE2D_DESC desc{};impl_->front->GetDesc(&desc);desc.BindFlags=0;desc.Usage=D3D11_USAGE_STAGING;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;if(FAILED(impl_->device->CreateTexture2D(&desc,nullptr,&impl_->staging)))return false;}
    pixels.resize(1280*720);impl_->immediate->CopyResource(impl_->staging.Get(),impl_->front.Get());D3D11_MAPPED_SUBRESOURCE mapped{};
    if(FAILED(impl_->immediate->Map(impl_->staging.Get(),0,D3D11_MAP_READ,0,&mapped)))return false;
    for(unsigned y=0;y<720;++y)std::memcpy(pixels.data()+y*1280,static_cast<unsigned char*>(mapped.pData)+y*mapped.RowPitch,1280*4);
    impl_->immediate->Unmap(impl_->staging.Get(),0);++impl_->stats.readbacks;return true;
}
long GpuCompositor::Present(ID2D1DeviceContext2* context,const float destination[4],const float transform[6]) {
    std::lock_guard<std::mutex> lock(impl_->mutex);if(!impl_->valid)return S_FALSE;if(!impl_->device)return E_PENDING;if(impl_->dirty && !impl_->Render(impl_->scene))return E_PENDING;
    ComPtr<IDXGISurface> surface;ComPtr<ID2D1Bitmap1> bitmap;auto result=impl_->front.As(&surface);if(FAILED(result))return result;
    const auto props=D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_NONE,D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_IGNORE),96,96);
    result=context->CreateBitmapFromDxgiSurface(surface.Get(),&props,&bitmap);if(FAILED(result))return result;
    context->BeginDraw();context->SetTransform(D2D1::Matrix3x2F(transform[0],transform[1],transform[2],transform[3],transform[4],transform[5]));
    context->DrawBitmap(bitmap.Get(),D2D1::RectF(destination[0],destination[1],destination[2],destination[3]));result=context->EndDraw();if(SUCCEEDED(result))++impl_->stats.presents;return result;
}
} }
