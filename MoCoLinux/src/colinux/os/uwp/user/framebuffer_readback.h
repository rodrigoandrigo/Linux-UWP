/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include <windows.h>
#include <fileapifromapp.h>
#include <d3d11.h>
#include <wrl/client.h>
#include <vector>
#include <cstdint>
#include <cstring>
#include <string>
#include "display_viewport.h"
namespace moco { namespace uwp {
inline HRESULT ExportGpuFrame(ID3D11Device* device,ID3D11DeviceContext* context,ID3D11Texture2D* source,const wchar_t* path) {
    Microsoft::WRL::ComPtr<ID3D11Texture2D> staging;
    HRESULT hr=S_OK;
    D3D11_TEXTURE2D_DESC desc{};
    source->GetDesc(&desc);
    if (desc.Format != DXGI_FORMAT_B8G8R8A8_UNORM || desc.SampleDesc.Count != 1 ||
        !desc.Width || !desc.Height || desc.Width > 8192 || desc.Height > 8192) return E_NOTIMPL;
    desc.Usage = D3D11_USAGE_STAGING;
    desc.BindFlags = 0; desc.MiscFlags = 0; desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    hr = device->CreateTexture2D(&desc, nullptr, &staging);
    if (FAILED(hr)) return hr;
    context->CopyResource(staging.Get(), source);
    D3D11_MAPPED_SUBRESOURCE mapped{};
    hr = context->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped);
    if (FAILED(hr)) return hr;
    HANDLE file = CreateFileFromAppW(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) { hr = HRESULT_FROM_WIN32(GetLastError()); context->Unmap(staging.Get(), 0); return hr; }
#pragma pack(push, 1)
    struct FileHeader { WORD bfType; DWORD bfSize; WORD reserved1, reserved2; DWORD bfOffBits; };
#pragma pack(pop)
    static_assert(sizeof(FileHeader) == 14, "BMP file header");
    FileHeader header{};
    BITMAPINFOHEADER info{};
    header.bfType = 0x4d42; header.bfOffBits = sizeof(header) + sizeof(info);
    header.bfSize = header.bfOffBits + desc.Width * desc.Height * 4;
    info.biSize = sizeof(info); info.biWidth = desc.Width; info.biHeight = -static_cast<LONG>(desc.Height);
    info.biPlanes = 1; info.biBitCount = 32; info.biCompression = BI_RGB;
    info.biSizeImage = desc.Width * desc.Height * 4;
    auto write = [file](const void* data, DWORD bytes) {
        DWORD count = 0;
        return WriteFile(file, data, bytes, &count, nullptr) && count == bytes;
    };
    bool valid = write(&header, sizeof(header)) && write(&info, sizeof(info));
    for (unsigned y = 0; valid && y < desc.Height; ++y)
        valid = write(static_cast<const unsigned char*>(mapped.pData) + std::size_t(y) * mapped.RowPitch, desc.Width * 4);
    hr = valid && FlushFileBuffers(file) ? S_OK : E_FAIL;
    CloseHandle(file);
    context->Unmap(staging.Get(), 0);
    return hr;
}
inline bool GpuFrameMatches(const wchar_t* path,const std::vector<std::uint32_t>& pixels,std::string* detail=nullptr) {
    if(pixels.size()!=1280*720) return false;
    HANDLE file=CreateFileFromAppW(path,GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(file==INVALID_HANDLE_VALUE) return false;
    unsigned char header[54]{};DWORD n=0;LARGE_INTEGER length{};
    bool ok=GetFileSizeEx(file,&length) && ReadFile(file,header,54,&n,nullptr) && n==54 && header[0]=='B' && header[1]=='M';
    std::int32_t width=0,height=0;std::uint32_t offset=0,info=0,compression=0;std::uint16_t bits=0,planes=0;
    std::memcpy(&offset,header+10,4);std::memcpy(&info,header+14,4);std::memcpy(&width,header+18,4);std::memcpy(&height,header+22,4);
    std::memcpy(&planes,header+26,2);std::memcpy(&bits,header+28,2);std::memcpy(&compression,header+30,4);
    ok=ok && width>0 && width<=8192 && height<0 && height>=-8192 && bits==32 && planes==1 && offset==54 && info==40 && !compression;
    if(ok) ok=length.QuadPart==54+static_cast<LONGLONG>(width)*(-height)*4;
    if(detail) *detail="BMP="+std::to_string(width)+"x"+std::to_string(-static_cast<long long>(height));
    if(ok) {
        const auto viewport=FitDesktop(static_cast<float>(width),static_cast<float>(-height));
        const int samples[][2]={{50,80},{560,80},{560,420}};
        for(const auto& sample:samples) {
            const auto x=static_cast<unsigned>(viewport.x+viewport.width*sample[0]/1280.f);
            const auto y=static_cast<unsigned>(viewport.y+viewport.height*sample[1]/720.f);
            LARGE_INTEGER at;at.QuadPart=offset+(static_cast<LONGLONG>(y)*width+x)*4;std::uint32_t value=0;
            const auto expected=pixels[sample[1]*1280+sample[0]]&0xffffffu;
            const bool match=SetFilePointerEx(file,at,nullptr,FILE_BEGIN) && ReadFile(file,&value,4,&n,nullptr) && n==4 && (value&0xffffffu)==expected;
            if(detail) *detail+="; sample="+std::to_string(x)+","+std::to_string(y)+" expected="+std::to_string(expected)+" actual="+std::to_string(value&0xffffffu);
            if(!match) ok=false;
        }
    }
    CloseHandle(file);return ok;
}
} }
