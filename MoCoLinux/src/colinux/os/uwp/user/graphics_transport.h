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
#endif
