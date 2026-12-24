/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include <algorithm>
#include <cmath>
namespace moco { namespace uwp {
struct DisplayViewport {float x=0,y=0,width=0,height=0;};
inline DisplayViewport FitDesktop(float width,float height) {
    if(!std::isfinite(width) || !std::isfinite(height) || width<=0 || height<=0) return {};
    const float scale=(std::min)(width/1280.f,height/720.f);
    return {(width-1280.f*scale)/2,(height-720.f*scale)/2,1280.f*scale,720.f*scale};
}
inline bool DesktopPointer(float width,float height,float x,float y,int& guestX,int& guestY,bool clamp=false) {
    const auto v=FitDesktop(width,height);
    if(v.width<=0 || v.height<=0 || !std::isfinite(x) || !std::isfinite(y)) return false;
    if(!clamp && (x<v.x || y<v.y || x>=v.x+v.width || y>=v.y+v.height)) return false;
    guestX=static_cast<int>((std::max)(0.f,(std::min)(1279.f,(x-v.x)*1280.f/v.width)));
    guestY=static_cast<int>((std::max)(0.f,(std::min)(719.f,(y-v.y)*720.f/v.height)));return true;
}
} }
