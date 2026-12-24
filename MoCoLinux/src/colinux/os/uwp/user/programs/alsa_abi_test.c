/* SPDX-License-Identifier: GPL-2.0-or-later */
#define _GNU_SOURCE
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <sound/asound.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <errno.h>
#include <stdint.h>
#include <sched.h>
_Static_assert(sizeof(struct snd_pcm_hw_params)==608,"hw");
_Static_assert(sizeof(struct snd_pcm_sw_params)==136,"sw");
_Static_assert(sizeof(struct snd_pcm_status)==152,"status");
_Static_assert(sizeof(struct snd_pcm_sync_ptr)==136,"sync");
_Static_assert(SNDRV_PCM_IOCTL_WRITEI_FRAMES==0x40184150,"writei ioctl");
#define CHECK(x) do{if(!(x)){printf("alsa ABI FAIL line=%d %s errno=%d\n",__LINE__,#x,errno);fflush(stdout);_Exit(90);}}while(0)
static char silence[32768];
static void any(struct snd_pcm_hw_params *p){memset(p,0,sizeof *p);for(int i=0;i<3;i++)for(int j=0;j<8;j++)p->masks[i].bits[j]=UINT32_MAX;for(int i=0;i<12;i++)p->intervals[i].max=UINT32_MAX;p->rmask=UINT32_MAX;}
static void fixed(struct snd_pcm_hw_params *p,int key,unsigned value){struct snd_interval *v=&p->intervals[key-8];v->min=v->max=value;v->integer=1;}
static int configured(void){int fd=open("/dev/snd/pcmC0D0p",O_RDWR|O_CLOEXEC);CHECK(fd>=0);struct snd_pcm_hw_params p;any(&p);p.masks[0].bits[0]=1<<SNDRV_PCM_ACCESS_RW_INTERLEAVED;p.masks[1].bits[0]=1<<SNDRV_PCM_FORMAT_S16_LE;fixed(&p,10,2);fixed(&p,11,8000);fixed(&p,13,1024);fixed(&p,15,8);fixed(&p,17,8192);CHECK(!ioctl(fd,SNDRV_PCM_IOCTL_HW_PARAMS,&p));struct snd_pcm_sw_params sw={0};sw.period_step=1;sw.avail_min=1024;sw.start_threshold=16384;sw.stop_threshold=8192;sw.boundary=8192*1024;CHECK(!ioctl(fd,SNDRV_PCM_IOCTL_SW_PARAMS,&sw));CHECK(!ioctl(fd,SNDRV_PCM_IOCTL_PREPARE));return fd;}
static void transfer(int fd,unsigned frames){struct snd_xferi x={.buf=silence,.frames=frames};CHECK(!ioctl(fd,SNDRV_PCM_IOCTL_WRITEI_FRAMES,&x) && x.result==frames);}
static void abi(void){int fd=configured();int version=0;CHECK(!ioctl(fd,SNDRV_PCM_IOCTL_PVERSION,&version) && version>=0x2000e);struct snd_pcm_status status;CHECK(!ioctl(fd,SNDRV_PCM_IOCTL_STATUS,&status) && status.state==SNDRV_PCM_STATE_PREPARED && status.appl_ptr==0);
 struct snd_pcm_hw_params hw;any(&hw);hw.masks[0].bits[0]=1<<SNDRV_PCM_ACCESS_MMAP_INTERLEAVED;CHECK(ioctl(fd,SNDRV_PCM_IOCTL_HW_REFINE,&hw)==-1 && errno==EINVAL);
 any(&hw);hw.intervals[3].min=200000;CHECK(ioctl(fd,SNDRV_PCM_IOCTL_HW_REFINE,&hw)==-1 && errno==EINVAL);
 CHECK(syscall(16,fd,SNDRV_PCM_IOCTL_STATUS,1)==-1 && errno==EFAULT);CHECK(ioctl(fd,0xdead)==-1 && errno==ENOTTY);
 struct snd_xferi x={.buf=(void*)1,.frames=64};CHECK(ioctl(fd,SNDRV_PCM_IOCTL_WRITEI_FRAMES,&x)==-1 && errno==EFAULT);x.buf=silence;x.frames=UINT64_MAX;CHECK(ioctl(fd,SNDRV_PCM_IOCTL_WRITEI_FRAMES,&x)==-1 && errno==EINVAL);
 struct snd_pcm_sync_ptr sync={0};sync.flags=SNDRV_PCM_SYNC_PTR_AVAIL_MIN;sync.c.control.appl_ptr=1;CHECK(ioctl(fd,SNDRV_PCM_IOCTL_SYNC_PTR,&sync)==-1 && errno==EOPNOTSUPP);
 CHECK(!ioctl(fd,SNDRV_PCM_IOCTL_STATUS,&status) && !status.appl_ptr);CHECK(mmap(0,4096,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0)==MAP_FAILED);
 transfer(fd,8192);CHECK(!ioctl(fd,SNDRV_PCM_IOCTL_STATUS,&status) && status.appl_ptr==8192 && status.delay==8192);CHECK(!ioctl(fd,SNDRV_PCM_IOCTL_DROP));CHECK(!ioctl(fd,SNDRV_PCM_IOCTL_STATUS,&status) && status.state==SNDRV_PCM_STATE_SETUP && !status.delay);CHECK(!close(fd));puts("alsa ABI sizes/masks/intervals/pointers/mmap/drop OK");}
static int sharedfd,started,alias;
static void *writer(void *unused){(void)unused;__atomic_store_n(&started,1,__ATOMIC_SEQ_CST);transfer(sharedfd,1024);return 0;}
static void pins(void){sharedfd=configured();alias=dup(sharedfd);CHECK(alias>=0);transfer(sharedfd,8192);pthread_t t;CHECK(!pthread_create(&t,0,writer,0));while(!__atomic_load_n(&started,__ATOMIC_SEQ_CST))sched_yield();usleep(30000);CHECK(!close(sharedfd));int replacement=open("/dev/snd/controlC0",O_RDWR);CHECK(replacement==sharedfd);CHECK(!ioctl(alias,SNDRV_PCM_IOCTL_START));CHECK(!pthread_join(t,0));CHECK(!ioctl(alias,SNDRV_PCM_IOCTL_DRAIN));struct snd_ctl_card_info card;CHECK(!ioctl(replacement,SNDRV_CTL_IOCTL_CARD_INFO,&card));CHECK(!close(alias) && !close(replacement));puts("alsa ABI pthread WRITEI pin survives close/reused fd OK");}
static volatile sig_atomic_t received;
static void handler(int sig){if(sig==SIGUSR1)++received;}
static void signals(void){int fd=configured();transfer(fd,8192);struct sigaction action={0};action.sa_handler=handler;CHECK(!sigaction(SIGUSR1,&action,0));pid_t child=fork();CHECK(child>=0);if(!child){usleep(30000);CHECK(!kill(getppid(),SIGUSR1));_Exit(0);}struct snd_xferi x={.buf=silence,.frames=1024};CHECK(ioctl(fd,SNDRV_PCM_IOCTL_WRITEI_FRAMES,&x)==-1 && errno==EINTR && received==1);int status;CHECK(waitpid(child,&status,0)==child && !status);
 action.sa_flags=SA_RESTART;CHECK(!sigaction(SIGUSR1,&action,0));child=fork();CHECK(child>=0);if(!child){usleep(30000);CHECK(!kill(getppid(),SIGUSR1));usleep(30000);CHECK(!ioctl(fd,SNDRV_PCM_IOCTL_START));_Exit(0);}transfer(fd,1024);CHECK(received==2);CHECK(waitpid(child,&status,0)==child && !status);CHECK(!ioctl(fd,SNDRV_PCM_IOCTL_DRAIN));CHECK(!close(fd));puts("alsa ABI fork/EINTR/SA_RESTART WRITEI OK");}
int main(int argc,char **argv){setvbuf(stdout,0,_IONBF,0);CHECK(argc==2);if(!strcmp(argv[1],"abi"))abi();else if(!strcmp(argv[1],"pins"))pins();else if(!strcmp(argv[1],"signals"))signals();else CHECK(0);return 0;}
