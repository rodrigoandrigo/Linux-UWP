/* SPDX-License-Identifier: GPL-2.0-or-later */
#define _GNU_SOURCE
#include <sys/soundcard.h>
#include <sys/ioctl.h>
#include <sys/epoll.h>
#include <sys/uio.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <stdint.h>
#define CHECK(x) do{if(!(x)){printf("audio FAIL line=%d: %s errno=%d\n",__LINE__,#x,errno);fflush(stdout);_Exit(90);}}while(0)
static char silence[32768];
static int open_pcm(int flags){int fd=open("/dev/dsp",O_WRONLY|flags);CHECK(fd>=0);int v=AFMT_S16_LE;CHECK(ioctl(fd,SNDCTL_DSP_SETFMT,&v)==0 && v==AFMT_S16_LE);v=2;CHECK(ioctl(fd,SNDCTL_DSP_CHANNELS,&v)==0 && v==2);v=48000;CHECK(ioctl(fd,SNDCTL_DSP_SPEED,&v)==0 && v==48000);return fd;}
static void trigger(int fd,int enabled){int v=enabled?PCM_ENABLE_OUTPUT:0;CHECK(ioctl(fd,SNDCTL_DSP_SETTRIGGER,&v)==0);}
static void playback(void){
 CHECK(access("/dev/dsp",W_OK)==0);struct stat node;CHECK(stat("/dev/dsp0",&node)==0 && S_ISCHR(node.st_mode));
 int fd=open_pcm(0),v=0;struct stat s;CHECK(fstat(fd,&s)==0 && S_ISCHR(s.st_mode));
 CHECK(ioctl(fd,SNDCTL_DSP_GETFMTS,&v)==0 && (v&AFMT_S16_LE));
 struct iovec vec[2]={{silence,16384},{silence+16384,16384}};
 for(int i=0;i<4;i++){ssize_t at=0;while(at<32768){ssize_t n=i?write(fd,silence+at,(size_t)(32768-at)):writev(fd,vec,2);CHECK(n>0);if(!i){CHECK(n==32768);break;}at+=n;}}
 CHECK(ioctl(fd,SNDCTL_DSP_SYNC)==0);count_info pos;CHECK(ioctl(fd,SNDCTL_DSP_GETOPTR,&pos)==0 && pos.bytes==131072);
 CHECK(ioctl(fd,SNDCTL_DSP_GETODELAY,&v)==0 && v==0);CHECK(close(fd)==0);puts("audio playback silent PCM consumed=131072 OK");
}
static void ready(void){
 int fd=open_pcm(O_NONBLOCK),v=0;trigger(fd,0);CHECK(write(fd,silence,sizeof silence)==sizeof silence);
 CHECK(write(fd,silence,4)==-1 && errno==EAGAIN);struct pollfd p={fd,POLLOUT,0};CHECK(poll(&p,1,0)==0);
 int ep=epoll_create1(0);CHECK(ep>=0);struct epoll_event e={.events=EPOLLOUT|EPOLLET|EPOLLONESHOT,.data.u64=777};CHECK(epoll_ctl(ep,EPOLL_CTL_ADD,fd,&e)==0);
 CHECK(epoll_wait(ep,&e,1,0)==0);audio_buf_info info;CHECK(ioctl(fd,SNDCTL_DSP_GETOSPACE,&info)==0 && !info.bytes);
 trigger(fd,1);CHECK(epoll_wait(ep,&e,1,3000)==1 && e.data.u64==777 && (e.events&EPOLLOUT));CHECK(epoll_wait(ep,&e,1,0)==0);
 CHECK(fcntl(fd,F_SETFL,O_WRONLY)==0);CHECK(ioctl(fd,SNDCTL_DSP_SYNC)==0);CHECK(ioctl(fd,SNDCTL_DSP_GETODELAY,&v)==0 && !v);
 CHECK(epoll_ctl(ep,EPOLL_CTL_MOD,fd,&(struct epoll_event){.events=EPOLLOUT,.data.u64=88})==0);CHECK(epoll_wait(ep,&e,1,0)==1 && e.data.u64==88);
 CHECK(close(fd)==0 && close(ep)==0);puts("audio poll/epoll backpressure OK");
}
static void invalid(void){
 int fd=open_pcm(0),v=123;CHECK(ioctl(fd,SNDCTL_DSP_SPEED,&v)==-1 && errno==EINVAL);v=AFMT_MU_LAW;CHECK(ioctl(fd,SNDCTL_DSP_SETFMT,&v)==-1 && errno==EINVAL);
 CHECK(ioctl(fd,0xdead)==-1 && errno==ENOTTY);CHECK(syscall(16,fd,SNDCTL_DSP_GETOSPACE,1)==-1 && errno==EFAULT);
 CHECK(syscall(1,fd,1,4)==-1 && errno==EFAULT);CHECK(write(fd,silence,3)==-1 && errno==EINVAL);
 CHECK(read(fd,silence,4)==-1 && errno==EBADF);CHECK(lseek(fd,0,SEEK_SET)==-1 && errno==ESPIPE);
 CHECK(mmap(0,4096,PROT_READ,MAP_PRIVATE,fd,0)==MAP_FAILED);CHECK(close(fd)==0);
 CHECK(open("/dev/dsp",O_RDONLY)==-1 && errno==EOPNOTSUPP);puts("audio invalid pointers/format/capture/mmap OK");
}
static void inheritance(void){
 int fd=open_pcm(O_CLOEXEC),copy=dup(fd);CHECK(copy>=0 && fcntl(fd,F_GETFD)==FD_CLOEXEC && !fcntl(copy,F_GETFD));
 trigger(fd,0);CHECK(write(fd,silence,4096)==4096);CHECK(close(fd)==0);
 pid_t child=fork();CHECK(child>=0);if(!child){int v=0;CHECK(ioctl(copy,SNDCTL_DSP_GETODELAY,&v)==0 && v==4096);trigger(copy,1);CHECK(ioctl(copy,SNDCTL_DSP_SYNC)==0);_Exit(0);}
 int status=0;CHECK(waitpid(child,&status,0)==child && WIFEXITED(status) && !WEXITSTATUS(status));
 int v=-1;CHECK(ioctl(copy,SNDCTL_DSP_GETODELAY,&v)==0 && !v);CHECK(close(copy)==0);puts("audio dup/fork shared voice OK");
}
static int sharedfd,go,thread_result;static void *starter(void *arg){(void)arg;while(!__atomic_load_n(&go,__ATOMIC_ACQUIRE))sched_yield();usleep(30000);trigger(sharedfd,1);return 0;}
static void threads(void){sharedfd=open_pcm(0);trigger(sharedfd,0);CHECK(write(sharedfd,silence,sizeof silence)==sizeof silence);pthread_t t;CHECK(!pthread_create(&t,0,starter,0));__atomic_store_n(&go,1,__ATOMIC_RELEASE);thread_result=(int)write(sharedfd,silence,4);CHECK(thread_result==4);CHECK(!pthread_join(t,0));CHECK(ioctl(sharedfd,SNDCTL_DSP_SYNC)==0);CHECK(close(sharedfd)==0);puts("audio pthread cooperative write/drain OK");}
static volatile sig_atomic_t delivered;
static void handler(int signal){if(signal==SIGUSR1)++delivered;}
static void interrupted(void){
 int fd=open_pcm(0);trigger(fd,0);CHECK(write(fd,silence,sizeof silence)==sizeof silence);
 struct sigaction action={0};action.sa_handler=handler;CHECK(!sigaction(SIGUSR1,&action,0));pid_t child=fork();CHECK(child>=0);
 if(!child){usleep(30000);CHECK(kill(getppid(),SIGUSR1)==0);_Exit(0);}
 CHECK(write(fd,silence,4)==-1 && errno==EINTR && delivered==1);int status;CHECK(waitpid(child,&status,0)==child && !status);
 action.sa_flags=SA_RESTART;CHECK(!sigaction(SIGUSR1,&action,0));child=fork();CHECK(child>=0);
 if(!child){usleep(30000);CHECK(kill(getppid(),SIGUSR1)==0);usleep(30000);trigger(fd,1);_Exit(0);}
 CHECK(write(fd,silence,4)==4 && delivered==2);CHECK(waitpid(child,&status,0)==child && !status);CHECK(ioctl(fd,SNDCTL_DSP_SYNC)==0 && close(fd)==0);puts("audio EINTR/SA_RESTART queued PCM preserved OK");
}
static void *pinned_writer(void *arg){(void)arg;__atomic_store_n(&go,1,__ATOMIC_SEQ_CST);CHECK(write(sharedfd,silence,4)==4);return 0;}
static void pins(void){
 sharedfd=open_pcm(0);trigger(sharedfd,0);CHECK(write(sharedfd,silence,sizeof silence)==sizeof silence);int keep=dup(sharedfd);CHECK(keep>=0);
 pthread_t thread;CHECK(!pthread_create(&thread,0,pinned_writer,0));while(!__atomic_load_n(&go,__ATOMIC_SEQ_CST))sched_yield();usleep(30000);
 CHECK(close(sharedfd)==0);int replacement=open_pcm(O_NONBLOCK);CHECK(replacement==sharedfd);trigger(keep,1);CHECK(!pthread_join(thread,0));
 int bytes=-1;CHECK(ioctl(replacement,SNDCTL_DSP_GETODELAY,&bytes)==0 && !bytes);CHECK(ioctl(keep,SNDCTL_DSP_SYNC)==0);
 CHECK(close(keep)==0 && close(replacement)==0);puts("audio blocked write pins original voice across close/reuse OK");
}
static void formats(void){int fd=open_pcm(0),v;for(int ch=1;ch<=2;ch++){v=ch;CHECK(ioctl(fd,SNDCTL_DSP_CHANNELS,&v)==0 && v==ch);for(int r=8000;r<=192000;r+=184000){v=r;CHECK(ioctl(fd,SNDCTL_DSP_SPEED,&v)==0 && v==r);CHECK(write(fd,silence,1024)==1024 && ioctl(fd,SNDCTL_DSP_SYNC)==0);}}
 v=(2<<16)|8;CHECK(ioctl(fd,SNDCTL_DSP_SETFRAGMENT,&v)==0);audio_buf_info info;CHECK(ioctl(fd,SNDCTL_DSP_GETOSPACE,&info)==0 && info.fragstotal==2 && info.fragsize==256 && info.bytes==512);
 trigger(fd,0);CHECK(write(fd,silence,1024)==512);v=44100;CHECK(ioctl(fd,SNDCTL_DSP_SPEED,&v)==-1 && errno==EBUSY);CHECK(ioctl(fd,SNDCTL_DSP_RESET)==0);v=AFMT_U8;CHECK(ioctl(fd,SNDCTL_DSP_SETFMT,&v)==0 && v==AFMT_U8);CHECK(close(fd)==0);puts("audio mono/stereo rates/fragments/reset/partial writes OK");}
static int close_finished;
static void *closer(void *arg){(void)arg;__atomic_store_n(&go,1,__ATOMIC_SEQ_CST);CHECK(close(sharedfd)==0);__atomic_store_n(&close_finished,1,__ATOMIC_SEQ_CST);return 0;}
static void closing(void){sharedfd=open_pcm(0);int v=8000;CHECK(ioctl(sharedfd,SNDCTL_DSP_SPEED,&v)==0);trigger(sharedfd,0);CHECK(write(sharedfd,silence,sizeof silence)==sizeof silence);
 pthread_t thread;CHECK(!pthread_create(&thread,0,closer,0));while(!__atomic_load_n(&go,__ATOMIC_SEQ_CST))sched_yield();usleep(30000);CHECK(!__atomic_load_n(&close_finished,__ATOMIC_SEQ_CST));
 int replacement=open_pcm(O_NONBLOCK);CHECK(replacement==sharedfd);CHECK(!pthread_join(thread,0));CHECK(fcntl(replacement,F_GETFD)==0 && close(replacement)==0);puts("audio last close drains cooperatively without closing reused fd OK");}
static void after_exec(int fd,int closed){CHECK(fcntl(closed,F_GETFD)==-1 && errno==EBADF);CHECK(write(fd,silence,4096)==4096 && ioctl(fd,SNDCTL_DSP_SYNC)==0);CHECK(close(fd)==0);puts("audio native exec voice/CLOEXEC OK");}
static void execute(const char *self){int fd=open_pcm(0),closed=open_pcm(O_CLOEXEC);char a[24],b[24];snprintf(a,sizeof a,"%d",fd);snprintf(b,sizeof b,"%d",closed);execl(self,self,"after-exec",a,b,(char*)0);CHECK(0);}
int main(int argc,char **argv){setvbuf(stdout,0,_IONBF,0);if(argc==4 && !strcmp(argv[1],"after-exec")){after_exec(atoi(argv[2]),atoi(argv[3]));return 0;}CHECK(argc==2);if(!strcmp(argv[1],"playback"))playback();else if(!strcmp(argv[1],"ready"))ready();else if(!strcmp(argv[1],"invalid"))invalid();else if(!strcmp(argv[1],"inherit"))inheritance();else if(!strcmp(argv[1],"threads"))threads();else if(!strcmp(argv[1],"interrupt"))interrupted();else if(!strcmp(argv[1],"pins"))pins();else if(!strcmp(argv[1],"formats"))formats();else if(!strcmp(argv[1],"exec"))execute(argv[0]);else if(!strcmp(argv[1],"close"))closing();else CHECK(0);return 0;}
