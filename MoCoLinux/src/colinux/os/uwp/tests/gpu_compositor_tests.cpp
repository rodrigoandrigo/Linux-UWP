/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "../user/gpu_compositor.h"
#include "../user/framebuffer_readback.h"
#include <d2d1_3.h>
#include <limits>
#include <cstdio>
#include <cstdlib>
using namespace moco::uwp;using Microsoft::WRL::ComPtr;
#define CHECK(x) do{if(!(x)){std::printf("GPU FAIL line=%d %s\n",__LINE__,#x);std::exit(90);}}while(0)
static moco_gpu_draw Draw(std::uint64_t id,float x,float y,float scale=1) {
    moco_gpu_draw value{};value.surface=id;value.transform[0]=value.transform[3]=scale;value.transform[4]=x;value.transform[5]=y;
    value.source[2]=value.source[3]=2;value.clip[2]=1280;value.clip[3]=720;value.opacity=1;return value;
}
int main(int argc,char** argv) {
    const bool hardware=argc>1 && std::string(argv[1])=="hardware";
    ComPtr<ID3D11Device> device;const auto created=D3D11CreateDevice(nullptr,hardware?D3D_DRIVER_TYPE_HARDWARE:D3D_DRIVER_TYPE_WARP,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,nullptr,0,D3D11_SDK_VERSION,&device,nullptr,nullptr);
    if(FAILED(created)){std::printf("GPU environment unavailable HRESULT=%ld\n",created);return 4;}
    GpuCompositor gpu;CHECK(gpu.Attach(device.Get()));CHECK(!hardware || gpu.Statistics().hardware);
    GpuScene scene;scene.owner=1;scene.serial=1;
    GpuSurfaceUpdate background;background.info.id=1;background.info.revision=1;background.info.width=1280;background.info.height=720;background.info.flags=MOCO_GPU_SOLID;
    background.info.color[0]=32.0f/255;background.info.color[1]=64.0f/255;background.info.color[2]=96.0f/255;background.info.color[3]=1;
    GpuSurfaceUpdate surface;surface.info.id=2;surface.info.revision=1;surface.info.width=surface.info.height=2;surface.info.pitch=8;
    surface.pixels=std::make_shared<const std::vector<std::uint32_t>>(std::initializer_list<std::uint32_t>{0xffff0000,0x80008000,0,0xff0000ff});
    scene.surfaces={background,surface};auto base=Draw(1,0,0);base.source[2]=1280;base.source[3]=720;
    auto image=Draw(2,10,10,20);image.clip[0]=image.clip[1]=15;image.clip[2]=image.clip[3]=45;scene.draws={base,image};
    CHECK(gpu.Submit(scene));std::vector<std::uint32_t> pixels;CHECK(gpu.Snapshot(pixels));
    auto at=[&](unsigned x,unsigned y){return pixels[y*1280+x];};
    CHECK(at(0,0)==0xff204060 && at(10,10)==0xff204060 && at(20,20)==0xffff0000);
    const auto blended=at(35,20);CHECK(((blended>>16)&255)>=15 && ((blended>>16)&255)<=17 && ((blended>>8)&255)>=159 && ((blended>>8)&255)<=161 && (blended&255)>=47 && (blended&255)<=49);
    CHECK(at(20,35)==0xff204060 && at(35,35)==0xff0000ff && at(46,35)==0xff204060);
    const auto uploads=gpu.Statistics().uploads;scene.serial=2;scene.surfaces[1].pixels.reset();
    image.transform[0]=image.transform[3]=0;image.transform[1]=20;image.transform[2]=-20;image.transform[4]=150;image.transform[5]=20;image.clip[0]=image.clip[1]=0;image.clip[2]=1280;image.clip[3]=720;scene.draws={base,image};
    CHECK(gpu.Submit(scene));CHECK(gpu.Statistics().uploads==uploads);CHECK(gpu.Snapshot(pixels) && at(140,30)==0xffff0000);
    const auto accepted=gpu.Statistics().frames;auto invalid=scene;invalid.serial=3;invalid.draws[1].opacity=std::numeric_limits<float>::quiet_NaN();CHECK(!gpu.Submit(invalid));
    invalid=scene;invalid.serial=3;invalid.surfaces.push_back(invalid.surfaces[0]);CHECK(!gpu.Submit(invalid));CHECK(gpu.Statistics().frames==accepted);
    scene.serial=3;scene.surfaces[1].info.revision=2;scene.surfaces[1].info.flags=MOCO_GPU_OPAQUE;
    scene.surfaces[1].pixels=std::make_shared<const std::vector<std::uint32_t>>(4,0x00204080);scene.draws[1]=Draw(2,70,20,10);
    CHECK(gpu.Submit(scene) && gpu.Snapshot(pixels) && at(75,25)==0xff204080);
    // Loss stages a scene without falsely reporting another GPU composition.
    const auto frames=gpu.Statistics().frames;CHECK(gpu.Attach(nullptr));scene.serial=4;scene.surfaces[1].pixels.reset();scene.draws[1].transform[4]=90;
    CHECK(gpu.Submit(scene) && gpu.Statistics().frames==frames && !gpu.Snapshot(pixels));CHECK(gpu.Attach(device.Get()));
    CHECK(gpu.Snapshot(pixels) && at(95,25)==0xff204080 && at(75,25)==0xff204060);
    CHECK(gpu.Statistics().device_epoch==2);
    // Present directly from a DXGI texture on the same device. No CPU snapshot
    // or full-frame upload is involved in this presentation operation.
    ComPtr<ID2D1Factory3> factory;D2D1_FACTORY_OPTIONS options{};CHECK(SUCCEEDED(D2D1CreateFactory(D2D1_FACTORY_TYPE_MULTI_THREADED,__uuidof(ID2D1Factory3),&options,&factory)));
    ComPtr<IDXGIDevice> dxgi;CHECK(SUCCEEDED(device.As(&dxgi)));ComPtr<ID2D1Device2> d2device;CHECK(SUCCEEDED(factory->CreateDevice(dxgi.Get(),&d2device)));
    ComPtr<ID2D1DeviceContext2> context;CHECK(SUCCEEDED(d2device->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE,&context)));
    D3D11_TEXTURE2D_DESC desc{};desc.Width=1280;desc.Height=720;desc.MipLevels=desc.ArraySize=1;desc.SampleDesc.Count=1;desc.Format=DXGI_FORMAT_B8G8R8A8_UNORM;desc.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
    ComPtr<ID3D11Texture2D> target;CHECK(SUCCEEDED(device->CreateTexture2D(&desc,nullptr,&target)));ComPtr<IDXGISurface> dxgiSurface;CHECK(SUCCEEDED(target.As(&dxgiSurface)));
    ComPtr<ID2D1Bitmap1> bitmap;const auto props=D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET,D2D1::PixelFormat(desc.Format,D2D1_ALPHA_MODE_PREMULTIPLIED),96,96);CHECK(SUCCEEDED(context->CreateBitmapFromDxgiSurface(dxgiSurface.Get(),&props,&bitmap)));context->SetTarget(bitmap.Get());
    const auto reads=gpu.Statistics().readbacks;const float destination[]={0,0,1280,720},matrix[]={1,0,0,1,0,0};CHECK(SUCCEEDED(gpu.Present(context.Get(),destination,matrix)));CHECK(gpu.Statistics().readbacks==reads && gpu.Statistics().presents==1);
    scene.owner=2;scene.serial=1;scene.surfaces[1].info.revision=1;scene.surfaces[1].pixels=std::make_shared<const std::vector<std::uint32_t>>(4,0x00ff00ff);
    CHECK(gpu.Submit(scene) && gpu.Snapshot(pixels) && at(95,25)==0xffff00ff);
    scene.serial=2;scene.surfaces.resize(1);scene.draws.resize(1);CHECK(gpu.Submit(scene) && gpu.Snapshot(pixels) && at(95,25)==0xff204060);
    const auto stats=gpu.Statistics();std::printf("GPU composition OK hardware=%u frames=%llu uploads=%llu draws=%llu readbacks=%llu presents=%llu epochs=%llu adapter=%s\n",stats.hardware,static_cast<unsigned long long>(stats.frames),static_cast<unsigned long long>(stats.uploads),static_cast<unsigned long long>(stats.draws),static_cast<unsigned long long>(stats.readbacks),static_cast<unsigned long long>(stats.presents),static_cast<unsigned long long>(stats.device_epoch),gpu.Adapter().c_str());return 0;
}
