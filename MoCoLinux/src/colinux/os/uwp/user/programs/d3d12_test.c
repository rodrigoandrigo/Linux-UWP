#include <stdint.h>
#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
#include <sys/ioctl.h>
#include "../graphics_transport.h"
typedef unsigned char BYTE;
#include "../bridge_ps_alt.h"
#include "../bridge_vs_buffer.h"
#include "../bridge_cs.h"
#include "../bridge_cs_alt.h"
#include "../bridge_vs_color.h"
#include "../bridge_ps_color.h"
#define CHECK(x) do{if(!(x)){printf("D12 FAIL %d errno=%d\n",__LINE__,errno);return 1;}}while(0)
struct request {uint32_t version,op,id,reserved;uint64_t fence;float color[4];};
struct buffer_request {uint32_t version,kind,id,stride;uint64_t data,size;};
struct work_request {uint32_t version,kind,vertex,index,count,instances,first,startInstance;int32_t baseVertex;uint32_t x,y,z;uint64_t fence;};
struct element {uint32_t semantic,index,format,offset;};
struct layout_request {uint32_t version,count,topology,reserved;uint64_t elements;};
static int green_near(int fd,unsigned x,unsigned y){uint32_t pixels[16*16];struct moco_gpu_readback r={1,x,y,16,16,0,(uintptr_t)pixels,64};CHECK(!ioctl(fd,MOCO_GPU_READBACK,&r));unsigned count=0;for(unsigned i=0;i<256;++i)count+=pixels[i]==0xff00ff00;CHECK(count>0);return 0;}
int main(void){int fd=open("/dev/fb0",O_WRONLY);CHECK(fd>=0);struct request r={.version=1};CHECK(!ioctl(fd,0x4d430020u,&r)&&r.id==1);r.op=1;CHECK(!ioctl(fd,0x4d430020u,&r));CHECK(ioctl(fd,0x4d430020u,&r)==-1&&errno==EBUSY);
r.op=2;r.color[0]=r.color[3]=1;CHECK(!ioctl(fd,0x4d430020u,&r)&&r.fence==1);r.op=3;r.fence=2;CHECK(ioctl(fd,0x4d430020u,&r)==-1&&errno==EINVAL);r.fence=1;CHECK(!ioctl(fd,0x4d430020u,&r));r.op=4;CHECK(!ioctl(fd,0x4d430020u,&r));uint32_t pixel=0;struct moco_gpu_readback read={1,0,0,1,1,0,(uintptr_t)&pixel,4};CHECK(!ioctl(fd,MOCO_GPU_READBACK,&read)&&pixel==0xffff0000);
r.op=2;r.color[0]=0;r.color[2]=1;CHECK(!ioctl(fd,0x4d430020u,&r)&&r.fence==2);r.op=4;CHECK(!ioctl(fd,0x4d430020u,&r));CHECK(!ioctl(fd,MOCO_GPU_READBACK,&read)&&pixel==0xff0000ff);struct {uint32_t version,stage;uint64_t data,size;} shader={1,1,(uintptr_t)bridge_ps_alt,sizeof bridge_ps_alt};CHECK(!ioctl(fd,0x4d430021u,&shader));shader.stage=3;CHECK(ioctl(fd,0x4d430021u,&shader)==-1&&errno==EINVAL);shader.stage=1;shader.data=1;CHECK(ioctl(fd,0x4d430021u,&shader)==-1&&errno==EFAULT);
unsigned char invalid[32]={'D','X','B','C'};shader.data=(uintptr_t)invalid;shader.size=sizeof invalid;CHECK(ioctl(fd,0x4d430021u,&shader)==-1&&errno==EINVAL);
struct moco_gpu_stats before,after;
r.op=6;CHECK(!ioctl(fd,0x4d430020u,&r));CHECK(!ioctl(fd,MOCO_GPU_STATS,&before));r.op=8;CHECK(!ioctl(fd,0x4d430020u,&r));CHECK(!ioctl(fd,MOCO_GPU_STATS,&after)&&after.readbacks==before.readbacks);CHECK(!ioctl(fd,MOCO_GPU_READBACK,&read)&&pixel==0xffffff00);
r.op=7;CHECK(!ioctl(fd,0x4d430020u,&r));CHECK(!ioctl(fd,MOCO_GPU_STATS,&before));r.op=8;CHECK(!ioctl(fd,0x4d430020u,&r));CHECK(!ioctl(fd,MOCO_GPU_STATS,&after)&&after.readbacks==before.readbacks);CHECK(!ioctl(fd,MOCO_GPU_READBACK,&read)&&pixel==0xffff00ff);
float vertices[][4]={{-10,-10,0,1},{-1,1,0,1},{1,1,0,1},{-1,-1,0,1}};
struct buffer_request buffer={1,1,1,16,(uintptr_t)vertices,sizeof vertices};CHECK(!ioctl(fd,0x4d430022u,&buffer));vertices[1][0]=1000;
shader.stage=0;shader.data=(uintptr_t)bridge_vs_buffer;shader.size=sizeof bridge_vs_buffer;CHECK(!ioctl(fd,0x4d430021u,&shader));
r.op=2;CHECK(!ioctl(fd,0x4d430020u,&r));
struct work_request work={.version=1,.vertex=1,.count=3,.instances=2,.first=1,.startInstance=4};CHECK(!ioctl(fd,0x4d430023u,&work));r.fence=work.fence;r.op=8;CHECK(!ioctl(fd,0x4d430020u,&r));read.x=100;read.y=100;CHECK(!ioctl(fd,MOCO_GPU_READBACK,&read)&&pixel==0xffffff00);read.x=1100;read.y=600;CHECK(!ioctl(fd,MOCO_GPU_READBACK,&read)&&pixel==0xff0000ff);read.x=read.y=100;
uint16_t indices16[]={2,3,4};buffer=(struct buffer_request){1,2,2,0,(uintptr_t)indices16,sizeof indices16};CHECK(!ioctl(fd,0x4d430022u,&buffer));
r.op=2;CHECK(!ioctl(fd,0x4d430020u,&r));work.kind=1;work.index=2;work.first=0;work.baseVertex=-1;CHECK(!ioctl(fd,0x4d430023u,&work));r.fence=work.fence;r.op=8;CHECK(!ioctl(fd,0x4d430020u,&r));CHECK(!ioctl(fd,MOCO_GPU_READBACK,&read)&&pixel==0xffffff00);
uint32_t indices32[]={1,2,3};buffer=(struct buffer_request){1,3,3,0,(uintptr_t)indices32,sizeof indices32};CHECK(!ioctl(fd,0x4d430022u,&buffer));r.op=2;CHECK(!ioctl(fd,0x4d430020u,&r));work.index=3;work.baseVertex=0;CHECK(!ioctl(fd,0x4d430023u,&work));r.fence=work.fence;r.op=8;CHECK(!ioctl(fd,0x4d430020u,&r));CHECK(!ioctl(fd,MOCO_GPU_READBACK,&read)&&pixel==0xffffff00);
work.count=4;CHECK(ioctl(fd,0x4d430023u,&work)==-1&&errno==EINVAL);work.count=3;work.baseVertex=-2;CHECK(ioctl(fd,0x4d430023u,&work)==-1&&errno==EINVAL);work.baseVertex=0;work.vertex=16;CHECK(ioctl(fd,0x4d430023u,&work)==-1&&errno==EINVAL);work.vertex=1;
buffer=(struct buffer_request){1,1,4,16,1,64};CHECK(ioctl(fd,0x4d430022u,&buffer)==-1&&errno==EFAULT);buffer.data=(uintptr_t)vertices;buffer.stride=3;CHECK(ioctl(fd,0x4d430022u,&buffer)==-1&&errno==EINVAL);
shader.stage=2;shader.data=(uintptr_t)bridge_cs_alt;shader.size=sizeof bridge_cs_alt;CHECK(!ioctl(fd,0x4d430021u,&shader));work=(struct work_request){.version=1,.kind=2,.x=1,.y=1,.z=1};CHECK(!ioctl(fd,0x4d430023u,&work));r.fence=work.fence;r.op=8;CHECK(!ioctl(fd,0x4d430020u,&r));read.x=read.y=0;CHECK(!ioctl(fd,MOCO_GPU_READBACK,&read)&&pixel==0xff00ffff);read.x=100;read.y=100;CHECK(!ioctl(fd,MOCO_GPU_READBACK,&read)&&pixel==0xffff00ff);
work.x=160;work.y=90;CHECK(!ioctl(fd,0x4d430023u,&work));r.fence=work.fence;r.op=8;CHECK(!ioctl(fd,0x4d430020u,&r));CHECK(!ioctl(fd,MOCO_GPU_READBACK,&read)&&pixel==0xff00ffff);work.x=0;CHECK(ioctl(fd,0x4d430023u,&work)==-1&&errno==EINVAL);work.x=65535;work.y=65535;CHECK(ioctl(fd,0x4d430023u,&work)==-1&&errno==EINVAL);
buffer=(struct buffer_request){.version=1,.id=1};CHECK(!ioctl(fd,0x4d430022u,&buffer));CHECK(ioctl(fd,0x4d430022u,&buffer)==-1&&errno==ENOENT);
struct element elements[]={{0,0,16,0},{1,0,28,8}};
struct layout_request layout={1,2,4,0,(uintptr_t)elements};CHECK(!ioctl(fd,0x4d430024u,&layout));
shader.stage=0;shader.data=(uintptr_t)bridge_vs_color;shader.size=sizeof bridge_vs_color;CHECK(!ioctl(fd,0x4d430021u,&shader));shader.stage=1;shader.data=(uintptr_t)bridge_ps_color;shader.size=sizeof bridge_ps_color;CHECK(!ioctl(fd,0x4d430021u,&shader));
struct {float x,y;uint32_t color;} colored[]={{-.5f,.5f,0xff00ff00},{.5f,.5f,0xff00ff00},{-.5f,-.5f,0xff00ff00},{.5f,-.5f,0xff00ff00}};
buffer=(struct buffer_request){1,1,4,12,(uintptr_t)colored,sizeof colored};CHECK(!ioctl(fd,0x4d430022u,&buffer));work=(struct work_request){.version=1,.vertex=4,.count=3,.instances=1};
for(unsigned topology=1;topology<=5;++topology){layout.topology=topology;CHECK(!ioctl(fd,0x4d430024u,&layout));r.op=2;CHECK(!ioctl(fd,0x4d430020u,&r));work.count=topology==5?4:3;CHECK(!ioctl(fd,0x4d430023u,&work));r.op=8;r.fence=work.fence;CHECK(!ioctl(fd,0x4d430020u,&r));if(topology==1){CHECK(!green_near(fd,312,172));}else if(topology<=3){CHECK(!green_near(fd,632,172));if(topology==3){CHECK(!green_near(fd,632,352));}else{read.x=640;read.y=360;CHECK(!ioctl(fd,MOCO_GPU_READBACK,&read)&&pixel==0xff0000ff);}}else{read.x=400;read.y=250;CHECK(!ioctl(fd,MOCO_GPU_READBACK,&read)&&pixel==0xff00ff00);if(topology==5){read.x=900;read.y=500;CHECK(!ioctl(fd,MOCO_GPU_READBACK,&read)&&pixel==0xff00ff00);}}}
layout.count=1;CHECK(ioctl(fd,0x4d430024u,&layout)==-1&&errno==EINVAL);layout.count=2;
layout.topology=6;CHECK(ioctl(fd,0x4d430024u,&layout)==-1&&errno==EINVAL);layout.topology=4;elements[1]=elements[0];CHECK(ioctl(fd,0x4d430024u,&layout)==-1&&errno==EINVAL);elements[1]=(struct element){1,0,28,8};elements[0].format=999;CHECK(ioctl(fd,0x4d430024u,&layout)==-1&&errno==EINVAL);elements[0].format=16;layout.elements=1;CHECK(ioctl(fd,0x4d430024u,&layout)==-1&&errno==EFAULT);layout.elements=(uintptr_t)elements;
CHECK(!ioctl(fd,0x4d430023u,&work));
r.op=5;CHECK(!ioctl(fd,0x4d430020u,&r));r.op=4;CHECK(ioctl(fd,0x4d430020u,&r)==-1&&errno==ENOENT);CHECK(!close(fd));puts("D12 layouts formats semantics topologies vertex index configurable GPU pixels and negatives OK");return 0;}
