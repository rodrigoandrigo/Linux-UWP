/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include "display_viewport.h"
#include <atomic>
namespace moco { namespace uwp {
class PointerBoundary {
public:
    bool Map(float w,float h,float x,float y,int& gx,int& gy,bool& lost) {
        const bool inside=DesktopPointer(w,h,x,y,gx,gy);const bool previous=inside_.exchange(inside);lost=previous && !inside;return inside;
    }
    void Reset(){inside_=false;}
private:std::atomic<bool> inside_{false};
};
} }
