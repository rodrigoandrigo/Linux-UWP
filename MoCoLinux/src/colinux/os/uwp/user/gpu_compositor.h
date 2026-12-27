/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include "graphics_transport.h"
#include <memory>
#include <vector>
#include <string>
struct ID3D11Device;
struct ID2D1DeviceContext2;
namespace moco { namespace uwp {
struct GpuSurfaceUpdate {moco_gpu_surface info{};std::shared_ptr<const std::vector<std::uint32_t>> pixels;};
struct GpuScene {std::uint64_t owner=0,serial=0;std::vector<GpuSurfaceUpdate> surfaces;std::vector<moco_gpu_draw> draws;};
class GpuCompositor final {
public:
    GpuCompositor();~GpuCompositor();
    bool Available();
    bool Submit(const GpuScene&);
    bool ImportTexture(void* sharedHandle,void* fenceHandle,std::uint64_t ready,std::uint64_t released);
    bool Snapshot(std::vector<std::uint32_t>&);
    long Present(ID2D1DeviceContext2*,const float destination[4],const float transform[6]);
    bool Attach(ID3D11Device*); // nullptr: explicit device loss, retain CPU scene.
    void Clear();
    bool HasScene()const;
    moco_gpu_stats Statistics()const;
    std::string Adapter()const;
private:
    struct Impl;std::unique_ptr<Impl> impl_;
};
} }
