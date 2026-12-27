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
 int fd=open("/dev/dri/card0",O_RDWR|O_NONBLOCK),other=open("/dev/dri/card0",O_RDWR);CHECK(fd>=0&&other>=0);
 struct bo b={0};CHECK(!make_bo(fd,&b));b.pixels[0]=0x123456;
 struct {uint32_t handle,name;} name={b.create.handle,0};CHECK(!ioctl(fd,CMD(0x0a,typeof(name)),&name));
 struct {uint32_t name,handle;uint64_t size;} shared={name.name,0,0};CHECK(!ioctl(other,CMD(0x0b,typeof(shared)),&shared)&&shared.size==b.create.size);
 struct drm_mode_map_dumb map={.handle=shared.handle};CHECK(!ioctl(other,CMD(0xb3,struct drm_mode_map_dumb),&map));
 uint32_t *pixels=mmap(0,shared.size,3,MAP_SHARED,other,map.offset);CHECK(pixels!=MAP_FAILED&&pixels[0]==0x123456);pixels[0]=0xabcdef;CHECK(b.pixels[0]==0xabcdef);
 struct cap cap={3,1};CHECK(!ioctl(fd,_IOW('d',0x0d,struct cap),&cap));
 struct drm_mode_get_plane_res planes={0};CHECK(!ioctl(fd,CMD(0xb5,struct drm_mode_get_plane_res),&planes)&&planes.count_planes==1);
 uint32_t plane=0;planes.plane_id_ptr=(uintptr_t)&plane;CHECK(!ioctl(fd,CMD(0xb5,struct drm_mode_get_plane_res),&planes)&&plane==44);
 struct drm_mode_obj_get_properties query={.obj_id=44,.obj_type=0xeeeeeeee};CHECK(!ioctl(fd,CMD(0xb9,struct drm_mode_obj_get_properties),&query)&&query.count_props==10);
 struct drm_mode_get_property property={.prop_id=4};CHECK(!ioctl(fd,CMD(0xaa,struct drm_mode_get_property),&property)&&!strcmp(property.name,"FB_ID"));
 struct drm_mode_modeinfo mode={.clock=74250,.hdisplay=1280,.hsync_start=1390,.hsync_end=1430,.htotal=1650,.vdisplay=720,.vsync_start=725,.vsync_end=730,.vtotal=750,.vrefresh=60,.flags=5,.type=0x48,.name="1280x720"};
 struct drm_mode_create_blob blob={.data=(uintptr_t)&mode,.length=sizeof mode};CHECK(!ioctl(fd,CMD(0xbd,struct drm_mode_create_blob),&blob));
 uint32_t objects[]={42,41,44},counts[]={1,2,10},props[]={1,2,3,4,5,6,7,8,9,10,11,12,13};
 uint64_t values[]={41,1,blob.blob_id,b.fb,41,0,0,1280,720,0,0,1280ULL<<16,720ULL<<16};
 struct drm_mode_atomic a={.flags=0x500,.count_objs=3,.objs_ptr=(uintptr_t)objects,.count_props_ptr=(uintptr_t)counts,.props_ptr=(uintptr_t)props,.prop_values_ptr=(uintptr_t)values};
 CHECK(!ioctl(fd,CMD(0xbc,struct drm_mode_atomic),&a));struct drm_mode_crtc crtc={.crtc_id=41};CHECK(!ioctl(fd,CMD(0xa1,struct drm_mode_crtc),&crtc)&&!crtc.fb_id);
 a.flags=0x401;a.user_data=123;CHECK(!ioctl(fd,CMD(0xbc,struct drm_mode_atomic),&a));int fb=open("/dev/fb0",O_WRONLY);CHECK(fb>=0&&!read_pixel(fb,0xffabcdef));
 struct event e;CHECK(read(fd,&e,sizeof e)==sizeof e&&e.user==123&&e.type==2);
 values[7]=1279;CHECK(ioctl(fd,CMD(0xbc,struct drm_mode_atomic),&a)==-1&&errno==EINVAL);CHECK(!read_pixel(fb,0xffabcdef));values[7]=1280;
 a.props_ptr=1;CHECK(ioctl(fd,CMD(0xbc,struct drm_mode_atomic),&a)==-1&&errno==EFAULT);a.props_ptr=(uintptr_t)props;
 cap=(struct cap){3,1};CHECK(!ioctl(other,_IOW('d',0x0d,struct cap),&cap));CHECK(ioctl(other,CMD(0xbc,struct drm_mode_atomic),&a)==-1&&errno==EACCES);
 a.flags=0x400;values[0]=values[1]=values[2]=values[3]=values[4]=0;CHECK(!ioctl(fd,CMD(0xbc,struct drm_mode_atomic),&a));
 CHECK(!munmap(pixels,shared.size)&&!munmap(b.pixels,b.create.size));CHECK(!close(other)&&!close(fd)&&!close(fb));
 puts("ATOMIC GEM sharing TEST_ONLY commit rollback events master GPU pixels OK");return 0;
}
