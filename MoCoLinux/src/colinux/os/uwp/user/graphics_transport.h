/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef MOCO_GRAPHICS_TRANSPORT_H
#define MOCO_GRAPHICS_TRANSPORT_H
#include <stdint.h>
/* Private host transport, deliberately not the Linux fbdev ioctl ABI. */
#define MOCO_FRAME_PRESENT 0x4d430001u
struct moco_frame {
    uint32_t version, width, height, reserved;
    uint64_t pixels, pitch;
};
/* Versioned scene transport: pointers are copied during ioctl, never retained. */
#define MOCO_GPU_QUERY 0x4d430010u
#define MOCO_GPU_PRESENT 0x4d430011u
#define MOCO_GPU_STATS 0x4d430012u
#define MOCO_GPU_READBACK 0x4d430013u
struct moco_gpu_readback {uint32_t version,x,y,width,height,reserved;uint64_t pixels,pitch;};
#define MOCO_GPU_MAX_SURFACES 64u
#define MOCO_GPU_MAX_DRAWS 1024u
#define MOCO_GPU_SOLID 1u
#define MOCO_GPU_OPAQUE 2u
struct moco_gpu_caps {uint32_t version,available,hardware,max_surfaces,max_draws,reserved;};
struct moco_gpu_surface {
    uint64_t id,revision;
    uint32_t width,height,pitch,flags;
    uint64_t pixels;
    float color[4];
};
struct moco_gpu_draw {
    uint64_t surface;
    float transform[6],source[4];
    int32_t clip[4];
    float opacity;
    uint32_t filter; /* 0 nearest, 1 linear */
};
struct moco_gpu_frame {uint32_t version,width,height,surface_count,draw_count,reserved;uint64_t surfaces,draws,serial;};
struct moco_gpu_stats {uint32_t version,hardware;uint64_t frames,uploads,draws,readbacks,presents,device_epoch;};
#ifdef __cplusplus
static_assert(sizeof(moco_gpu_frame)==48 && sizeof(moco_gpu_surface)==56 && sizeof(moco_gpu_draw)==72 && sizeof(moco_gpu_readback)==40,"GPU transport ABI");
#endif
#endif
