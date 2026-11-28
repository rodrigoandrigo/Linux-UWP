/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include "user_devices.h"
#include <d2d1_3.h>
#include <wrl/client.h>

namespace moco { namespace uwp {
// Call on the owning render thread. Reset after device/context replacement.
class FramebufferPresenter final {
public:
    HRESULT Draw(ID2D1DeviceContext2* context, const UserDevices& devices,
        const D2D1_RECT_F& destination, const D2D1_MATRIX_3X2_F& transform);
    void Reset();
private:
    Microsoft::WRL::ComPtr<ID2D1Bitmap1> bitmap_;
    std::uint64_t generation_ = 0;
    std::vector<std::uint32_t> pixels_;
};
} }
