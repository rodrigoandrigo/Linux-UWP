/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "framebuffer_presenter.h"

namespace moco { namespace uwp {
HRESULT FramebufferPresenter::Draw(ID2D1DeviceContext2* context, const UserDevices& devices,
    const D2D1_RECT_F& destination, const D2D1_MATRIX_3X2_F& transform)
{
    if (!context) return E_POINTER;
    if (!bitmap_) {
        const auto properties = D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_NONE,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE));
        const auto result = context->CreateBitmap(D2D1::SizeU(UserDevices::Width, UserDevices::Height),
            nullptr, 0, &properties, &bitmap_);
        if (FAILED(result)) return result;
        generation_ = 0;
    }
    auto nextGeneration = generation_;
    if (devices.Snapshot(nextGeneration, pixels_)) {
        const auto result = bitmap_->CopyFromMemory(nullptr, pixels_.data(), UserDevices::Width * 4);
        if (FAILED(result)) return result;
        generation_ = nextGeneration;
    }
    context->BeginDraw();
    context->SetTransform(transform);
    context->DrawBitmap(bitmap_.Get(), destination);
    return context->EndDraw();
}
void FramebufferPresenter::Reset()
{
    bitmap_.Reset();
    generation_ = 0;
}
} }
