/* SPDX-License-Identifier: GPL-2.0-or-later */
#define _GNU_SOURCE
#include <xf86drm.h>
#include <xf86drmMode.h>
#include <sys/mman.h>
#include <sys/ioctl.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <unistd.h>
#include <string.h>
#include <stdint.h>
#include "../graphics_transport.h"
#define CHECK(x) do{if(!(x)){printf("libdrm FAIL line=%d %s\n",__LINE__,#x);return 1;}}while(0)
static int completed;
static void flip_done(int fd,unsigned sequence,unsigned sec,unsigned usec,void* data){(void)fd;(void)sec;(void)usec;if(sequence>=2 && data==(void*)0x12345)completed=1;}
int main(void){
 int fd=open("/dev/dri/card0",O_RDWR|O_NONBLOCK|O_CLOEXEC);CHECK(fd>=0);
 drmVersionPtr version=drmGetVersion(fd);CHECK(version && !strcmp(version->name,"moco-uwp"));drmFreeVersion(version);
 uint64_t value=0;CHECK(!drmGetCap(fd,DRM_CAP_DUMB_BUFFER,&value) && value==1);
 drmModeResPtr resources=drmModeGetResources(fd);CHECK(resources && resources->count_crtcs==1 && resources->count_connectors==1);
 drmModeConnectorPtr connector=drmModeGetConnector(fd,resources->connectors[0]);CHECK(connector && connector->count_modes==1 && connector->connection==DRM_MODE_CONNECTED);
 drmModeEncoderPtr encoder=drmModeGetEncoder(fd,connector->encoder_id);CHECK(encoder && encoder->possible_crtcs==1);
 drmModeCrtcPtr crtc=drmModeGetCrtc(fd,resources->crtcs[0]);CHECK(crtc && !crtc->mode_valid);drmModeFreeCrtc(crtc);
 struct drm_mode_create_dumb bo={.width=1280,.height=720,.bpp=32};CHECK(!drmIoctl(fd,DRM_IOCTL_MODE_CREATE_DUMB,&bo));
 struct drm_mode_map_dumb map={.handle=bo.handle};CHECK(!drmIoctl(fd,DRM_IOCTL_MODE_MAP_DUMB,&map));
 uint32_t *pixels=mmap(0,bo.size,PROT_READ|PROT_WRITE,MAP_SHARED,fd,map.offset);CHECK(pixels!=MAP_FAILED);
 for(unsigned y=0;y<720;++y)for(unsigned x=0;x<1280;++x)pixels[y*(bo.pitch/4)+x]=0x00c04020;
 uint32_t fb=0;CHECK(!drmModeAddFB(fd,1280,720,24,32,bo.pitch,bo.handle,&fb));
 CHECK(!drmModeSetCrtc(fd,resources->crtcs[0],fb,0,0,&connector->connector_id,1,&connector->modes[0]));
 CHECK(!drmModeDirtyFB(fd,fb,0,0));CHECK(!drmModePageFlip(fd,resources->crtcs[0],fb,DRM_MODE_PAGE_FLIP_EVENT,(void*)0x12345));
 struct pollfd wait={fd,POLLIN,0};CHECK(poll(&wait,1,1000)==1 && (wait.revents&POLLIN));
 drmEventContext context={.version=2,.page_flip_handler=flip_done};CHECK(!drmHandleEvent(fd,&context) && completed);
 int output=open("/dev/fb0",O_WRONLY);CHECK(output>=0);uint32_t pixel=0;struct moco_gpu_readback readback={1,0,0,1,1,0,(uintptr_t)&pixel,4};CHECK(!ioctl(output,MOCO_GPU_READBACK,&readback) && pixel==0xffc04020);CHECK(!close(output));
 CHECK(!drmModeRmFB(fd,fb));CHECK(!munmap(pixels,bo.size));struct drm_mode_destroy_dumb destroy={bo.handle};CHECK(!drmIoctl(fd,DRM_IOCTL_MODE_DESTROY_DUMB,&destroy));
 drmModeFreeEncoder(encoder);drmModeFreeConnector(connector);drmModeFreeResources(resources);CHECK(!close(fd));
 puts("libdrm: real shared library enumeration, dumb mmap, modeset, dirtyfb, pageflip callback and GPU pixels OK");return 0;
}
