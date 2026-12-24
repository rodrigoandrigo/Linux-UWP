/* SPDX-License-Identifier: GPL-2.0-or-later */
#define _GNU_SOURCE
#include <alsa/asoundlib.h>
#include <sys/epoll.h>
#include <sys/wait.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <pthread.h>
#include <unistd.h>
#include <signal.h>
#include <fcntl.h>
#include <errno.h>
#include <stdint.h>
#include <sched.h>
#define CHECK(x) do{if(!(x)){printf("alsa FAIL line=%d %s errno=%d\n",__LINE__,#x,errno);fflush(stdout);_Exit(90);}}while(0)
#define OK(x) do{int e=(x);if(e<0){printf("alsa FAIL line=%d %s error=%d (%s)\n",__LINE__,#x,e,snd_strerror(e));fflush(stdout);_Exit(90);}}while(0)
static int16_t silence[8192];
static snd_pcm_t *open_pcm(int mode,unsigned channels,unsigned rate){snd_pcm_t *p=0;OK(snd_pcm_open(&p,"default",SND_PCM_STREAM_PLAYBACK,mode));
 snd_pcm_hw_params_t *hw;snd_pcm_hw_params_alloca(&hw);OK(snd_pcm_hw_params_any(p,hw));
 CHECK(snd_pcm_hw_params_test_access(p,hw,SND_PCM_ACCESS_MMAP_INTERLEAVED)<0);
 OK(snd_pcm_hw_params_set_access(p,hw,SND_PCM_ACCESS_RW_INTERLEAVED));OK(snd_pcm_hw_params_set_format(p,hw,SND_PCM_FORMAT_S16_LE));OK(snd_pcm_hw_params_set_channels(p,hw,channels));OK(snd_pcm_hw_params_set_rate(p,hw,rate,0));
 OK(snd_pcm_hw_params_set_period_size(p,hw,1024,0));OK(snd_pcm_hw_params_set_buffer_size(p,hw,4096));OK(snd_pcm_hw_params(p,hw));
 CHECK(snd_pcm_state(p)==SND_PCM_STATE_PREPARED);return p;}
static void thresholds(snd_pcm_t *p,snd_pcm_uframes_t start){snd_pcm_sw_params_t *sw;snd_pcm_sw_params_alloca(&sw);OK(snd_pcm_sw_params_current(p,sw));OK(snd_pcm_sw_params_set_start_threshold(p,sw,start));OK(snd_pcm_sw_params_set_avail_min(p,sw,1024));OK(snd_pcm_sw_params(p,sw));}
static void playback(void){snd_pcm_t *p=open_pcm(0,2,48000);thresholds(p,4096);CHECK(snd_pcm_writei(p,silence,4096)==4096);OK(snd_pcm_drain(p));CHECK(snd_pcm_state(p)==SND_PCM_STATE_SETUP);OK(snd_pcm_prepare(p));CHECK(snd_pcm_writei(p,silence,4096)==4096);OK(snd_pcm_drain(p));OK(snd_pcm_close(p));puts("alsa real libasound negotiation/writei/drain/prepare OK");}
static void control(void){snd_ctl_t *ctl=0;snd_ctl_card_info_t *info;snd_ctl_card_info_alloca(&info);OK(snd_ctl_open(&ctl,"hw:0",0));OK(snd_ctl_card_info(ctl,info));CHECK(!strcmp(snd_ctl_card_info_get_id(info),"UWP"));int device=-1;OK(snd_ctl_pcm_next_device(ctl,&device));CHECK(device==0);OK(snd_ctl_pcm_next_device(ctl,&device));CHECK(device==-1);snd_pcm_info_t *pcm;snd_pcm_info_alloca(&pcm);snd_pcm_info_set_device(pcm,0);snd_pcm_info_set_subdevice(pcm,0);snd_pcm_info_set_stream(pcm,SND_PCM_STREAM_PLAYBACK);OK(snd_ctl_pcm_info(ctl,pcm));CHECK(!strcmp(snd_pcm_info_get_id(pcm),"UWP"));OK(snd_ctl_close(ctl));puts("alsa real libasound control/card/device enumeration OK");}
static void ready(void){snd_pcm_t *p=open_pcm(SND_PCM_NONBLOCK,2,48000);thresholds(p,8192);CHECK(snd_pcm_writei(p,silence,4096)==4096);CHECK(snd_pcm_writei(p,silence,1024)==-EAGAIN);struct pollfd fd;CHECK(snd_pcm_poll_descriptors(p,&fd,1)==1);CHECK(poll(&fd,1,0)==0);int ep=epoll_create1(0);CHECK(ep>=0);struct epoll_event e={.events=EPOLLOUT|EPOLLET|EPOLLONESHOT,.data.u64=73};CHECK(!epoll_ctl(ep,EPOLL_CTL_ADD,fd.fd,&e));CHECK(epoll_wait(ep,&e,1,0)==0);OK(snd_pcm_start(p));CHECK(epoll_wait(ep,&e,1,3000)==1 && e.data.u64==73);CHECK(epoll_wait(ep,&e,1,0)==0);OK(snd_pcm_nonblock(p,0));OK(snd_pcm_drain(p));OK(snd_pcm_close(p));CHECK(!close(ep));puts("alsa nonblock/avail_min/poll/epoll backpressure OK");}
static void pause_pcm(void){snd_pcm_t *p=open_pcm(0,2,8000);thresholds(p,8192);CHECK(snd_pcm_writei(p,silence,4096)==4096);OK(snd_pcm_start(p));OK(snd_pcm_pause(p,1));snd_pcm_sframes_t first,last;OK(snd_pcm_delay(p,&first));usleep(60000);OK(snd_pcm_delay(p,&last));CHECK(first==last && snd_pcm_state(p)==SND_PCM_STATE_PAUSED);OK(snd_pcm_pause(p,0));OK(snd_pcm_drain(p));OK(snd_pcm_close(p));puts("alsa pause/resume preserves queued frames OK");}
static void xrun(void){snd_pcm_t *p=open_pcm(0,2,48000);CHECK(snd_pcm_writei(p,silence,4096)==4096);usleep(180000);CHECK(snd_pcm_state(p)==SND_PCM_STATE_XRUN);CHECK(snd_pcm_writei(p,silence,1024)==-EPIPE);OK(snd_pcm_recover(p,-EPIPE,1));CHECK(snd_pcm_state(p)==SND_PCM_STATE_PREPARED);thresholds(p,4096);CHECK(snd_pcm_writei(p,silence,4096)==4096);OK(snd_pcm_drain(p));OK(snd_pcm_close(p));puts("alsa XRUN/EPIPE and snd_pcm_recover OK");}
static void formats(void){for(unsigned ch=1;ch<=2;ch++)for(unsigned rate=8000;rate<=192000;rate+=184000){snd_pcm_t *p=open_pcm(0,ch,rate);thresholds(p,8192);CHECK(snd_pcm_writei(p,silence,4096)==4096);OK(snd_pcm_drain(p));OK(snd_pcm_close(p));}puts("alsa mono/stereo rate limits and explicit prepared drain OK");}
static void invalid(void){snd_pcm_t *p=open_pcm(0,2,48000);CHECK(snd_pcm_writei(p,(void*)1,1024)==-EFAULT);snd_pcm_hw_params_t *hw;snd_pcm_hw_params_alloca(&hw);OK(snd_pcm_hw_params_any(p,hw));CHECK(snd_pcm_hw_params_set_format(p,hw,SND_PCM_FORMAT_FLOAT_LE)<0);CHECK(snd_pcm_hw_params_set_channels(p,hw,3)<0);CHECK(snd_pcm_hw_params_set_rate(p,hw,4000,0)<0);OK(snd_pcm_close(p));CHECK(snd_pcm_open(&p,"hw:0,0",SND_PCM_STREAM_CAPTURE,0)<0);puts("alsa invalid pointers/unsupported format/rate/channels/capture OK");}
static void convenience(void){for(unsigned rate=44100;rate<=48000;rate+=3900){snd_pcm_t *p=0;OK(snd_pcm_open(&p,"hw:0,0",SND_PCM_STREAM_PLAYBACK,0));OK(snd_pcm_set_params(p,SND_PCM_FORMAT_S16_LE,SND_PCM_ACCESS_RW_INTERLEAVED,2,rate,1,100000));snd_pcm_uframes_t buffer,period;OK(snd_pcm_get_params(p,&buffer,&period));CHECK(buffer>=64 && period>=32);thresholds(p,buffer*2);CHECK(snd_pcm_writei(p,silence,1024)==1024);OK(snd_pcm_drain(p));OK(snd_pcm_close(p));}puts("alsa snd_pcm_set_params convenience/rate-near/latency OK");}
static void tiny(void){snd_pcm_t *p=open_pcm(0,2,48000);thresholds(p,512);for(unsigned i=0;i<512;++i)CHECK(snd_pcm_writei(p,silence,1)==1);OK(snd_pcm_drain(p));OK(snd_pcm_close(p));puts("alsa tiny writes coalesce until start threshold OK");}
int main(int argc,char **argv){setvbuf(stdout,0,_IONBF,0);CHECK(argc==2);if(!strcmp(argv[1],"playback"))playback();else if(!strcmp(argv[1],"control"))control();else if(!strcmp(argv[1],"ready"))ready();else if(!strcmp(argv[1],"pause"))pause_pcm();else if(!strcmp(argv[1],"xrun"))xrun();else if(!strcmp(argv[1],"formats"))formats();else if(!strcmp(argv[1],"invalid"))invalid();else if(!strcmp(argv[1],"convenience"))convenience();else if(!strcmp(argv[1],"tiny"))tiny();else CHECK(0);return 0;}
