/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "../user/framebuffer_presenter.h"
#include <d3d11.h>
#include <dxgi.h>
#include <cstdio>
#include <cstdlib>

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "FAIL presenter line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)
void TestPresenter()
{
    using Microsoft::WRL::ComPtr;
    using namespace moco::uwp;
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    CHECK(SUCCEEDED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr,
        D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION, &device, nullptr, &context)));
    ComPtr<IDXGIDevice> dxgi;
    CHECK(SUCCEEDED(device.As(&dxgi)));
    ComPtr<ID2D1Device> d2dDevice;
    CHECK(SUCCEEDED(D2D1CreateDevice(dxgi.Get(), nullptr, &d2dDevice)));
    ComPtr<ID2D1Device2> d2dDevice2;
    CHECK(SUCCEEDED(d2dDevice.As(&d2dDevice2)));
    ComPtr<ID2D1DeviceContext2> d2d;
    CHECK(SUCCEEDED(d2dDevice2->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &d2d)));
    D3D11_TEXTURE2D_DESC desc = {};
    desc.Width = UserDevices::Width; desc.Height = UserDevices::Height;
    desc.MipLevels = desc.ArraySize = desc.SampleDesc.Count = 1;
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    ComPtr<ID3D11Texture2D> texture;
    CHECK(SUCCEEDED(device->CreateTexture2D(&desc, nullptr, &texture)));
    ComPtr<IDXGISurface> surface;
    CHECK(SUCCEEDED(texture.As(&surface)));
    ComPtr<ID2D1Bitmap1> target;
    auto properties = D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE));
    CHECK(SUCCEEDED(d2d->CreateBitmapFromDxgiSurface(surface.Get(), &properties, &target)));
    d2d->SetTarget(target.Get());
    UserDevices devices;
    const std::uint32_t pattern[] = {0xff0000ff, 0xff00ff00, 0xffff0000, 0xffffffff};
    CHECK(devices.WritePixels(0, 0, 2, 2, pattern, sizeof(pattern), 8));
    FramebufferPresenter presenter;
    const auto rect = D2D1::RectF(0, 0, float(UserDevices::Width), float(UserDevices::Height));
    CHECK(SUCCEEDED(presenter.Draw(d2d.Get(), devices, rect, D2D1::Matrix3x2F::Identity())));
    // Present must redraw unchanged generations, since the swap chain discards frames.
    d2d->BeginDraw();
    d2d->Clear(D2D1::ColorF(D2D1::ColorF::Yellow));
    CHECK(SUCCEEDED(d2d->EndDraw()));
    CHECK(SUCCEEDED(presenter.Draw(d2d.Get(), devices, rect, D2D1::Matrix3x2F::Identity())));
    desc.Usage = D3D11_USAGE_STAGING;
    desc.BindFlags = 0;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> staging;
    CHECK(SUCCEEDED(device->CreateTexture2D(&desc, nullptr, &staging)));
    context->CopyResource(staging.Get(), texture.Get());
    D3D11_MAPPED_SUBRESOURCE mapped;
    CHECK(SUCCEEDED(context->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped)));
    auto first = static_cast<const std::uint32_t*>(mapped.pData);
    auto second = reinterpret_cast<const std::uint32_t*>(static_cast<const unsigned char*>(mapped.pData) + mapped.RowPitch);
    CHECK(first[0] == pattern[0] && first[1] == pattern[1]);
    CHECK(second[0] == pattern[2] && second[1] == pattern[3]);
    CHECK(first[2] == 0xff000000);
    context->Unmap(staging.Get(), 0);
    presenter.Reset();
    CHECK(SUCCEEDED(presenter.Draw(d2d.Get(), devices, rect, D2D1::Matrix3x2F::Identity())));
    wchar_t compositorFrame[32768];
    const auto pathLength=GetEnvironmentVariableW(L"MOCO_COMPOSITOR_FRAME",compositorFrame,32768);
    if(pathLength) {
        CHECK(pathLength<32768);
        FILE* file=nullptr; CHECK(!_wfopen_s(&file,compositorFrame,L"rb") && file);
        std::vector<std::uint32_t> frame(UserDevices::Width*UserDevices::Height);
        CHECK(std::fread(frame.data(),4,frame.size(),file)==frame.size());
        CHECK(std::fgetc(file)==EOF); std::fclose(file);
        CHECK(devices.WritePixels(0,0,UserDevices::Width,UserDevices::Height,frame.data(),frame.size()*4,UserDevices::Width*4));
        CHECK(SUCCEEDED(presenter.Draw(d2d.Get(),devices,rect,D2D1::Matrix3x2F::Identity())));
        context->CopyResource(staging.Get(),texture.Get());
        CHECK(SUCCEEDED(context->Map(staging.Get(),0,D3D11_MAP_READ,0,&mapped)));
        for(unsigned y=0;y<UserDevices::Height;++y) {
            auto row=reinterpret_cast<const std::uint32_t*>(static_cast<const unsigned char*>(mapped.pData)+y*mapped.RowPitch);
            for(unsigned x=0;x<UserDevices::Width;++x) CHECK((row[x]&0xffffffu)==(frame[y*UserDevices::Width+x]&0xffffffu));
        }
        context->Unmap(staging.Get(),0);
        std::puts("PASS: actual libweston composed frame, all RGB pixels through Direct2D/WARP readback");
    }
    d2d->SetTarget(nullptr);
    std::puts("PASS: Direct2D/WARP BGRA pixel readback, unchanged-frame redraw and presenter recreation");
}
