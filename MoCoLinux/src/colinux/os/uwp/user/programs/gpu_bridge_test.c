/* SPDX-License-Identifier: GPL-2.0-or-later */
#define _GNU_SOURCE
#include "../graphics_transport.h"
#include <sys/ioctl.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <errno.h>
#include <math.h>
#include <string.h>
#define CHECK(x) do{if(!(x)){printf("GPU bridge FAIL line=%d %s errno=%d\n",__LINE__,#x,errno);fflush(stdout);_Exit(90);}}while(0)
_Static_assert(sizeof(struct moco_gpu_surface)==56 && sizeof(struct moco_gpu_draw)==72 && sizeof(struct moco_gpu_frame)==48,"GPU UAPI layout");
static uint32_t source[16*16],pixels[16*16];
int main(void) {
 setvbuf(stdout,0,_IONBF,0);int fd=open("/dev/fb0",O_WRONLY);CHECK(fd>=0);
 struct moco_gpu_caps caps={0};CHECK(!ioctl(fd,MOCO_GPU_QUERY,&caps) && caps.version==1 && caps.available);
 for(unsigned i=0;i<256;++i)source[i]=0x00102030;
 struct moco_gpu_surface surface={.id=1,.revision=1,.width=16,.height=16,.pitch=64,.flags=MOCO_GPU_OPAQUE,.pixels=(uintptr_t)source};
 struct moco_gpu_draw draw={.surface=1,.transform={1,0,0,1,0,0},.source={0,0,16,16},.clip={0,0,1280,720},.opacity=1};
 struct moco_gpu_frame frame={1,1280,720,1,1,0,(uintptr_t)&surface,(uintptr_t)&draw,1};CHECK(!ioctl(fd,MOCO_GPU_PRESENT,&frame));
 struct moco_gpu_readback readback={1,0,0,16,16,0,(uintptr_t)pixels,64};CHECK(!ioctl(fd,MOCO_GPU_READBACK,&readback));for(unsigned i=0;i<256;++i)CHECK(pixels[i]==0xff102030);
 memset(source,0,sizeof source);surface.pixels=0;frame.serial=2;CHECK(!ioctl(fd,MOCO_GPU_PRESENT,&frame));CHECK(!ioctl(fd,MOCO_GPU_READBACK,&readback) && pixels[0]==0xff102030);
 struct moco_gpu_stats before,after;CHECK(!ioctl(fd,MOCO_GPU_STATS,&before) && before.frames==2 && before.uploads==1);
 CHECK(ioctl(fd,MOCO_GPU_PRESENT,&frame)==-1 && errno==EINVAL);frame.serial=3;
 draw.opacity=NAN;CHECK(ioctl(fd,MOCO_GPU_PRESENT,&frame)==-1 && errno==EINVAL);draw.opacity=1;
 draw.surface=999;CHECK(ioctl(fd,MOCO_GPU_PRESENT,&frame)==-1 && errno==EINVAL);draw.surface=1;
 frame.surface_count=65;CHECK(ioctl(fd,MOCO_GPU_PRESENT,&frame)==-1 && errno==EINVAL);frame.surface_count=1;
 frame.surfaces=1;CHECK(ioctl(fd,MOCO_GPU_PRESENT,&frame)==-1 && errno==EFAULT);frame.surfaces=(uintptr_t)&surface;
 surface.revision=2;surface.pixels=1;CHECK(ioctl(fd,MOCO_GPU_PRESENT,&frame)==-1 && errno==EFAULT);surface.pixels=0;surface.revision=1;
 CHECK(syscall(16,fd,MOCO_GPU_QUERY,1)==-1 && errno==EFAULT);readback.pixels=1;CHECK(ioctl(fd,MOCO_GPU_READBACK,&readback)==-1 && errno==EFAULT);readback.pixels=(uintptr_t)pixels;
 CHECK(!ioctl(fd,MOCO_GPU_STATS,&after) && after.frames==before.frames && after.uploads==before.uploads);
 CHECK(!ioctl(fd,MOCO_GPU_READBACK,&readback) && pixels[0]==0xff102030);
 surface.revision=2;surface.pixels=(uintptr_t)source;for(unsigned i=0;i<256;++i)source[i]=0x00abcdef;
 CHECK(!ioctl(fd,MOCO_GPU_PRESENT,&frame));CHECK(!ioctl(fd,MOCO_GPU_READBACK,&readback) && pixels[0]==0xffabcdef);
 CHECK(!ioctl(fd,MOCO_GPU_STATS,&after));CHECK(!close(fd));
 printf("GPU bridge immutable copy/cache/atomic validation/readback OK hardware=%u frames=%llu uploads=%llu\n",after.hardware,(unsigned long long)after.frames,(unsigned long long)after.uploads);return 0;
}
