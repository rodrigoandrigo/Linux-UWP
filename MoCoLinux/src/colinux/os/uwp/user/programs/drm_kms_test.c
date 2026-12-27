/* SPDX-License-Identifier: GPL-2.0-or-later */
#define _GNU_SOURCE
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/epoll.h>
#include <sys/wait.h>
#include <poll.h>
// Import the independently pinned libdrm mode UAPI, with musl integer types.
#define _DRM_H_
typedef uint8_t __u8;typedef int8_t __s8;typedef uint16_t __u16;typedef int16_t __s16;
typedef uint32_t __u32;typedef int32_t __s32;typedef uint64_t __u64;typedef int64_t __s64;
#include <drm_mode.h>
#include "../graphics_transport.h"
#define CMD(n,t) _IOWR('d',n,t)
#define CHECK(x) do{if(!(x)){printf("KMS FAIL line=%d %s errno=%d\n",__LINE__,#x,errno);return 1;}}while(0)
struct version {int major,minor,patch;size_t name_len;char *name;size_t date_len;char *date;size_t desc_len;char *desc;};
struct cap {uint64_t capability,value;};
struct event {uint32_t type,length;uint64_t user;uint32_t seconds,microseconds,sequence,crtc;};
struct bo {struct drm_mode_create_dumb create;uint32_t fb;uint32_t *pixels;};
static int make_bo(int fd,struct bo *b){
 b->create=(struct drm_mode_create_dumb){.width=1280,.height=720,.bpp=32};CHECK(!ioctl(fd,CMD(0xb2,struct drm_mode_create_dumb),&b->create));
 struct drm_mode_map_dumb map={.handle=b->create.handle};CHECK(!ioctl(fd,CMD(0xb3,struct drm_mode_map_dumb),&map));
 b->pixels=mmap(0,b->create.size,PROT_READ|PROT_WRITE,MAP_SHARED,fd,(off_t)map.offset);CHECK(b->pixels!=MAP_FAILED);
 struct drm_mode_fb_cmd2 fb={.width=1280,.height=720,.pixel_format=0x34325258};fb.handles[0]=b->create.handle;fb.pitches[0]=b->create.pitch;
 CHECK(!ioctl(fd,CMD(0xb8,struct drm_mode_fb_cmd2),&fb));b->fb=fb.fb_id;return 0;
}
static int read_pixel(int fd,uint32_t expected){uint32_t pixel=0;struct moco_gpu_readback b={1,0,0,1,1,0,(uintptr_t)&pixel,4};CHECK(!ioctl(fd,MOCO_GPU_READBACK,&b));CHECK(pixel==expected);return 0;}
int main(void){
 setvbuf(stdout,0,_IONBF,0);int fd=open("/dev/dri/card0",O_RDWR|O_NONBLOCK|O_CLOEXEC);CHECK(fd>=0);struct stat stat;CHECK(!fstat(fd,&stat) && S_ISCHR(stat.st_mode));
 CHECK(!lstat("/dev/dri/card0",&stat) && S_ISCHR(stat.st_mode));errno=0;CHECK(syscall(-0x4d4f4353L,1)==-1 && errno==ENOSYS);
 struct version version={0};CHECK(!ioctl(fd,CMD(0,struct version),&version));char name[64]={0};version.name=name;version.name_len=sizeof name;version.date_len=version.desc_len=0;CHECK(!ioctl(fd,CMD(0,struct version),&version) && !strcmp(name,"moco-uwp"));
 int interface_version[4]={1,4,-1,-1};CHECK(!ioctl(fd,_IOWR('d',0x07,int[4]),interface_version) && interface_version[0]==1 && interface_version[1]==4);
 struct cap cap={1,0};CHECK(!ioctl(fd,CMD(0x0c,struct cap),&cap) && cap.value==1);cap.capability=5;CHECK(!ioctl(fd,CMD(0x0c,struct cap),&cap) && !cap.value);
 cap.capability=3;cap.value=1;errno=0;CHECK(!ioctl(fd,_IOW('d',0x0d,struct cap),&cap));
 struct drm_mode_card_res resources={0};CHECK(!ioctl(fd,CMD(0xa0,struct drm_mode_card_res),&resources));CHECK(resources.count_crtcs==1 && resources.count_connectors==1 && resources.count_encoders==1);
 uint32_t crtc=0,connector=0,encoder=0;resources.crtc_id_ptr=(uintptr_t)&crtc;resources.connector_id_ptr=(uintptr_t)&connector;resources.encoder_id_ptr=(uintptr_t)&encoder;
 CHECK(!ioctl(fd,CMD(0xa0,struct drm_mode_card_res),&resources));struct drm_mode_get_connector output={.connector_id=connector};CHECK(!ioctl(fd,CMD(0xa7,struct drm_mode_get_connector),&output));CHECK(output.count_modes==1 && output.connection==1);
 struct drm_mode_modeinfo mode={0};output.modes_ptr=(uintptr_t)&mode;output.encoders_ptr=(uintptr_t)&encoder;CHECK(!ioctl(fd,CMD(0xa7,struct drm_mode_get_connector),&output));CHECK(mode.hdisplay==1280 && mode.vdisplay==720);
 struct bo a={0},b={0};CHECK(!make_bo(fd,&a));CHECK(!make_bo(fd,&b));
 for(unsigned y=0;y<720;++y)for(unsigned x=0;x<1280;++x){a.pixels[y*(a.create.pitch/4)+x]=0x00102030;b.pixels[y*(b.create.pitch/4)+x]=0x0000bb44;}
 pid_t child=fork();CHECK(child>=0);if(!child){a.pixels[15]=0x00446688;struct cap inherited={1,0};_exit(ioctl(fd,CMD(0x0c,struct cap),&inherited) || inherited.value!=1);}
 int childStatus=0;CHECK(waitpid(child,&childStatus,0)==child && WIFEXITED(childStatus) && !WEXITSTATUS(childStatus));CHECK(a.pixels[15]==0x00446688);a.pixels[15]=0x00102030;
 int reader=open("/dev/fb0",O_WRONLY);CHECK(reader>=0);
 struct drm_mode_crtc state={.set_connectors_ptr=(uintptr_t)&connector,.count_connectors=1,.crtc_id=crtc,.fb_id=a.fb,.mode_valid=1,.mode=mode};CHECK(!ioctl(fd,CMD(0xa2,struct drm_mode_crtc),&state));CHECK(!read_pixel(reader,0xff102030));
 int other=open("/dev/dri/card0",O_RDWR|O_NONBLOCK);CHECK(other>=0);errno=0;CHECK(ioctl(other,CMD(0xa2,struct drm_mode_crtc),&state)==-1 && errno==EACCES);
 int ep=epoll_create1(0);CHECK(ep>=0);struct epoll_event registration={.events=EPOLLIN,.data.u64=0x12345678};CHECK(!epoll_ctl(ep,EPOLL_CTL_ADD,fd,&registration));
 struct drm_mode_crtc_page_flip flip={.crtc_id=crtc,.fb_id=b.fb,.flags=DRM_MODE_PAGE_FLIP_EVENT,.user_data=0xfedcba9876543210ULL};CHECK(!ioctl(fd,CMD(0xb0,struct drm_mode_crtc_page_flip),&flip));CHECK(!read_pixel(reader,0xff00bb44));
 struct epoll_event ready={0};CHECK(epoll_wait(ep,&ready,1,0)==1 && ready.data.u64==0x12345678);
 errno=0;CHECK(read(fd,name,1)==-1 && errno==EINVAL);errno=0;CHECK(syscall(0,fd,(void*)1,sizeof(struct event))==-1 && errno==EFAULT);
 struct event event={0};CHECK(read(fd,&event,sizeof event)==sizeof event && event.type==2 && event.length==32 && event.user==flip.user_data && event.crtc==crtc && event.sequence>=2);CHECK(!epoll_wait(ep,&ready,1,0));errno=0;CHECK(read(fd,&event,sizeof event)==-1 && errno==EAGAIN);
 b.pixels[0]=0x00aa6611;struct drm_mode_fb_dirty_cmd dirty={.fb_id=b.fb};CHECK(!ioctl(fd,CMD(0xb1,struct drm_mode_fb_dirty_cmd),&dirty));CHECK(!read_pixel(reader,0xffaa6611));
 b.pixels[0]=0x0000bb44;CHECK(!ioctl(fd,CMD(0xb1,struct drm_mode_fb_dirty_cmd),&dirty));
 int alias=dup(fd);CHECK(alias>=0);CHECK(!close(fd));fd=alias;CHECK(!ioctl(fd,_IO('d',0x1f),0));CHECK(!ioctl(other,_IO('d',0x1e),0));errno=0;CHECK(ioctl(fd,CMD(0xb0,struct drm_mode_crtc_page_flip),&flip)==-1 && errno==EACCES);CHECK(!ioctl(other,_IO('d',0x1f),0));CHECK(!ioctl(fd,_IO('d',0x1e),0));
 state.mode.hdisplay=1;errno=0;CHECK(ioctl(fd,CMD(0xa2,struct drm_mode_crtc),&state)==-1 && errno==EINVAL);CHECK(!read_pixel(reader,0xff00bb44));
 struct drm_mode_create_dumb bad={.width=4097,.height=720,.bpp=32};errno=0;CHECK(ioctl(fd,CMD(0xb2,struct drm_mode_create_dumb),&bad)==-1 && errno==EINVAL);
 errno=0;CHECK(syscall(16,fd,CMD(0xb2,struct drm_mode_create_dumb),1)==-1 && errno==EFAULT);
 struct drm_mode_map_dumb map={.handle=a.create.handle};CHECK(!ioctl(fd,CMD(0xb3,struct drm_mode_map_dumb),&map));errno=0;CHECK(mmap(0,a.create.size,PROT_READ|PROT_WRITE,MAP_PRIVATE,fd,(off_t)map.offset)==MAP_FAILED && errno==EINVAL);
 CHECK(!ioctl(fd,CMD(0xb4,uint32_t),&a.create.handle));a.pixels[0]=0x00654321;flip.fb_id=a.fb;flip.flags=0;CHECK(!ioctl(fd,CMD(0xb0,struct drm_mode_crtc_page_flip),&flip));CHECK(!read_pixel(reader,0xff654321));
 struct moco_gpu_surface surface={.id=1,.revision=1,.width=1280,.height=720,.flags=MOCO_GPU_SOLID,.color={0.25f,0.5f,0.75f,1}};
 struct moco_gpu_draw draw={.surface=1,.transform={1,0,0,1,0,0},.source={0,0,1280,720},.clip={0,0,1280,720},.opacity=1};
 struct moco_gpu_frame scene={1,1280,720,1,1,0,(uintptr_t)&surface,(uintptr_t)&draw,1};CHECK(!ioctl(reader,MOCO_GPU_PRESENT,&scene));
 CHECK(!munmap(a.pixels,a.create.size));CHECK(!ioctl(fd,CMD(0xaf,uint32_t),&a.fb));CHECK(!read_pixel(reader,0xff4080bf));
 CHECK(!ioctl(fd,CMD(0xaf,uint32_t),&b.fb));CHECK(!munmap(b.pixels,b.create.size));CHECK(!ioctl(fd,CMD(0xb4,uint32_t),&b.create.handle));
 CHECK(!close(ep));CHECK(!close(other));CHECK(!close(fd));CHECK(!close(reader));
 puts("KMS: Linux DRM UAPI, dumb mmap, modeset, GPU pixels, flip events/epoll, master, dup, lifetime and negatives OK");return 0;
}
