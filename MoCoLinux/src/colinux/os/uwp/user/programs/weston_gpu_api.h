/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include "../graphics_transport.h"
struct moco_gpu_api {int (*present)(const struct moco_gpu_frame*,void*);int (*read_pixels)(void*,uint32_t,uint32_t,uint32_t,uint32_t,void*);void *data;};
