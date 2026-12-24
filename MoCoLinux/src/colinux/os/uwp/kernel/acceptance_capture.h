/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include "../user/framebuffer_presenter.h"
#include "../user/framebuffer_readback.h"
#include "../user/diagnostic_log.h"
// Offscreen CLI validation of the same presenter, viewport, readback and matcher.
// WARP is component evidence, never an Xbox presentation claim.
inline bool CaptureAcceptanceFrame(const std::vector<std::uint32_t>& pixels,const wchar_t* path,unsigned width=1200,unsigned height=900) {
    using Microsoft::WRL::ComPtr;using namespace moco::uwp;
    if(pixels.size()!=1280*720) return false;
    ComPtr<ID3D11Device> device;ComPtr<ID3D11DeviceContext> context;
    if(FAILED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,nullptr,0,D3D11_SDK_VERSION,&device,nullptr,&context))) return false;
    ComPtr<IDXGIDevice> dxgi;if(FAILED(device.As(&dxgi))) return false;
    ComPtr<ID2D1Device> d2dDevice;if(FAILED(D2D1CreateDevice(dxgi.Get(),nullptr,&d2dDevice))) return false;
    ComPtr<ID2D1Device2> d2dDevice2;if(FAILED(d2dDevice.As(&d2dDevice2))) return false;
    ComPtr<ID2D1DeviceContext2> d2d;if(FAILED(d2dDevice2->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE,&d2d))) return false;
    D3D11_TEXTURE2D_DESC desc{};desc.Width=width;desc.Height=height;desc.MipLevels=desc.ArraySize=desc.SampleDesc.Count=1;
    desc.Format=DXGI_FORMAT_B8G8R8A8_UNORM;desc.BindFlags=D3D11_BIND_RENDER_TARGET;
    ComPtr<ID3D11Texture2D> texture;if(FAILED(device->CreateTexture2D(&desc,nullptr,&texture))) return false;
    ComPtr<IDXGISurface> surface;if(FAILED(texture.As(&surface))) return false;
    ComPtr<ID2D1Bitmap1> target;
    const auto properties=D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET|D2D1_BITMAP_OPTIONS_CANNOT_DRAW,D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_IGNORE));
    if(FAILED(d2d->CreateBitmapFromDxgiSurface(surface.Get(),&properties,&target))) return false;
    d2d->SetTarget(target.Get());UserDevices devices;
    if(!devices.WritePixels(0,0,1280,720,pixels.data(),pixels.size()*4,1280*4)) return false;
    FramebufferPresenter presenter;const auto v=FitDesktop(static_cast<float>(width),static_cast<float>(height));
    if(FAILED(presenter.Draw(d2d.Get(),devices,D2D1::RectF(v.x,v.y,v.x+v.width,v.y+v.height),D2D1::Matrix3x2F::Identity()))) return false;
    if(FAILED(ExportGpuFrame(device.Get(),context.Get(),texture.Get(),path))) return false;
    std::string detail;const auto passed=GpuFrameMatches(path,pixels,&detail);
    diagnostics::Emit("presentation",std::string("WARP shared GPU readback ")+(passed?"PASS; ":"FAIL; ")+detail);return passed;
}
