/* SPDX-License-Identifier: GPL-2.0-or-later */
#define _GNU_SOURCE
#include <sys/inotify.h>
#include <sys/signalfd.h>
#include <sys/epoll.h>
#include <sys/ioctl.h>
#include <sys/uio.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <signal.h>
#include <poll.h>
#include <pthread.h>
#include <sched.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#define CHECK(x) do {if(!(x)){printf("notifications FAIL line=%d: %s errno=%d\n",__LINE__,#x,errno);fflush(stdout);_Exit(90);}}while(0)
static void block_signals(sigset_t *set) {sigemptyset(set);sigaddset(set,SIGUSR1);sigaddset(set,SIGUSR2);sigaddset(set,SIGCHLD);CHECK(sigprocmask(SIG_BLOCK,set,0)==0);}
static int event_wait(int ep,unsigned expected,int timeout) {struct epoll_event event;int n=epoll_wait(ep,&event,1,timeout);CHECK(n>=0);if(n)CHECK(event.data.u64==expected && (event.events&EPOLLIN) && !(event.events&EPOLLOUT));return n;}
static void signal_basic(void) {
 sigset_t set;block_signals(&set);CHECK(sizeof(struct signalfd_siginfo)==128);
 int fd=signalfd(-1,&set,SFD_NONBLOCK|SFD_CLOEXEC);CHECK(fd>=0);
 CHECK((fcntl(fd,F_GETFD)&FD_CLOEXEC) && (fcntl(fd,F_GETFL)&O_NONBLOCK) && !(fcntl(fd,F_GETFL)&O_ACCMODE));
 struct signalfd_siginfo info[3];errno=0;CHECK(read(fd,info,128)==-1 && errno==EAGAIN);
 struct iovec empty={0,0};CHECK(readv(fd,0,0)==0 && readv(fd,&empty,1)==0);
 struct pollfd p={fd,POLLIN|POLLOUT,0};CHECK(poll(&p,1,0)==0);
 int ep=epoll_create1(EPOLL_CLOEXEC);CHECK(ep>=0);struct epoll_event event={.events=EPOLLIN|EPOLLOUT|EPOLLET,.data.u64=71};CHECK(epoll_ctl(ep,EPOLL_CTL_ADD,fd,&event)==0);CHECK(event_wait(ep,71,0)==0);
 CHECK(kill(getpid(),SIGUSR2)==0 && kill(getpid(),SIGUSR1)==0 && kill(getpid(),SIGUSR1)==0);
 CHECK(poll(&p,1,0)==1 && (p.revents&POLLIN) && !(p.revents&POLLOUT));CHECK(event_wait(ep,71,1000)==1);CHECK(event_wait(ep,71,0)==0);
 void *bad=mmap(0,4096,PROT_NONE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);CHECK(bad!=MAP_FAILED);errno=0;CHECK(read(fd,bad,128)==-1 && errno==EFAULT);
 errno=0;CHECK(read(fd,info,127)==-1 && errno==EINVAL);
 CHECK(read(fd,info,sizeof info)==256 && info[0].ssi_signo==SIGUSR1 && info[1].ssi_signo==SIGUSR2);
 CHECK(info[0].ssi_pid==(unsigned)getpid() && info[0].ssi_uid==getuid() && info[0].ssi_code==SI_USER);
 CHECK(poll(&p,1,0)==0);sigset_t pending;CHECK(sigpending(&pending)==0 && !sigismember(&pending,SIGUSR1) && !sigismember(&pending,SIGUSR2));
 CHECK(kill(getpid(),SIGUSR2)==0);sigemptyset(&set);sigaddset(&set,SIGUSR1);CHECK(signalfd(fd,&set,0)==fd);CHECK(poll(&p,1,0)==0);
 sigaddset(&set,SIGUSR2);int duplicate=dup(fd);CHECK(duplicate>=0 && signalfd(duplicate,&set,0)==duplicate);CHECK(read(fd,info,128)==128 && info[0].ssi_signo==SIGUSR2);
 CHECK(syscall(SYS_tgkill,getpid(),syscall(SYS_gettid),SIGUSR1)==0);
 unsigned char split[128];struct iovec vec[2]={{split,37},{split+37,91}};CHECK(readv(duplicate,vec,2)==128);memcpy(info,split,128);CHECK(info[0].ssi_signo==SIGUSR1 && info[0].ssi_code==SI_TKILL);
 errno=0;CHECK(write(fd,info,128)==-1 && errno==EBADF);
 errno=0;CHECK(signalfd(-1,&set,8)==-1 && errno==EINVAL);
 errno=0;CHECK(syscall(SYS_signalfd4,-1,&set,4,0)==-1 && errno==EINVAL);
 errno=0;CHECK(syscall(SYS_signalfd4,-1,bad,8,0)==-1 && errno==EFAULT);
 CHECK(close(fd)==0);errno=0;CHECK(read(duplicate,info,128)==-1 && errno==EAGAIN);CHECK(close(duplicate)==0 && close(ep)==0 && munmap(bad,4096)==0);
 puts("notifications: signalfd ABI, ordering/coalescing, sender, mask update, dup, ET, readv, readonly, EFAULT rollback and invalid arguments OK");
}
static void signal_fork(void) {
 sigset_t set;block_signals(&set);int fd=signalfd(-1,&set,0);CHECK(fd>=0);pid_t child=fork();CHECK(child>=0);
 if(!child) {CHECK(kill(getpid(),SIGUSR1)==0);struct signalfd_siginfo info;CHECK(read(fd,&info,128)==128 && info.ssi_pid==(unsigned)getpid());CHECK(kill(getppid(),SIGUSR2)==0);_Exit(23);}
 struct signalfd_siginfo info;CHECK(read(fd,&info,128)==128 && info.ssi_signo==SIGUSR2 && info.ssi_pid==(unsigned)child);
 int status;CHECK(waitpid(child,&status,0)==child && WIFEXITED(status) && WEXITSTATUS(status)==23);
 CHECK(read(fd,&info,128)==128 && info.ssi_signo==SIGCHLD && info.ssi_pid==(unsigned)child && info.ssi_code==CLD_EXITED && info.ssi_status==23);
 struct sigaction ignore={0};ignore.sa_handler=SIG_IGN;CHECK(sigaction(SIGCHLD,&ignore,0)==0);
 child=fork();CHECK(child>=0);if(!child)_Exit(0);
 errno=0;CHECK(waitpid(child,&status,0)==-1 && errno==ECHILD);
 CHECK(fcntl(fd,F_SETFL,O_NONBLOCK)==0);errno=0;CHECK(read(fd,&info,128)==-1 && errno==EAGAIN);
 CHECK(close(fd)==0);puts("notifications: signalfd inherited description, per-process pending, blocking wakeup, SIGCHLD sender/status and waitpid OK");
}
static int thread_signal_fd;static pid_t thread_tid;static void *signal_worker(void *unused) {
 (void)unused;__atomic_store_n(&thread_tid,(pid_t)syscall(SYS_gettid),__ATOMIC_SEQ_CST);struct signalfd_siginfo info;
 CHECK(read(thread_signal_fd,&info,128)==128 && info.ssi_signo==SIGUSR1 && info.ssi_code==SI_TKILL);return 0;
}
static void signal_thread(void) {
 sigset_t set;block_signals(&set);thread_signal_fd=signalfd(-1,&set,0);CHECK(thread_signal_fd>=0);pthread_t thread;CHECK(pthread_create(&thread,0,signal_worker,0)==0);
 while(!__atomic_load_n(&thread_tid,__ATOMIC_SEQ_CST))CHECK(sched_yield()==0);
 CHECK(syscall(SYS_tgkill,getpid(),thread_tid,SIGUSR1)==0 && pthread_join(thread,0)==0);
 CHECK(kill(getpid(),SIGUSR1)==0 && syscall(SYS_tgkill,getpid(),syscall(SYS_gettid),SIGUSR2)==0 && syscall(SYS_tgkill,getpid(),syscall(SYS_gettid),SIGUSR1)==0);
 struct signalfd_siginfo info[3];CHECK(read(thread_signal_fd,info,sizeof info)==sizeof info);
 CHECK(info[0].ssi_signo==SIGUSR1 && info[0].ssi_code==SI_TKILL && info[1].ssi_signo==SIGUSR2 && info[1].ssi_code==SI_TKILL && info[2].ssi_signo==SIGUSR1 && info[2].ssi_code==SI_USER);
 CHECK(close(thread_signal_fd)==0);puts("notifications: signalfd shared across pthreads, directed/shared pending priority, duplicate signal numbers and cooperative wakeup OK");
}
static void inotify_basic(void) {
 CHECK(mkdir("/home/notify",0700)==0 || errno==EEXIST);
 int fd=inotify_init1(IN_NONBLOCK|IN_CLOEXEC);CHECK(fd>=0 && (fcntl(fd,F_GETFD)&FD_CLOEXEC));
 int watch=inotify_add_watch(fd,"/home/notify",IN_CREATE|IN_MODIFY|IN_CLOSE_WRITE|IN_MOVED_FROM|IN_MOVED_TO|IN_DELETE);CHECK(watch>=0);
 int duplicate=dup(fd);CHECK(duplicate>=0);int ep=epoll_create1(0);CHECK(ep>=0);struct epoll_event event={.events=EPOLLIN,.data.u64=81};CHECK(epoll_ctl(ep,EPOLL_CTL_ADD,duplicate,&event)==0);
 CHECK(chdir("/home/notify")==0);int file=open("one",O_CREAT|O_TRUNC|O_WRONLY,0600);CHECK(file>=0 && write(file,"hello",5)==5 && close(file)==0);
 CHECK(rename("one","two")==0 && unlink("two")==0 && event_wait(ep,81,1000)==1);
 int available=0;CHECK(ioctl(fd,FIONREAD,&available)==0 && available>0);
 char buffer[4096];errno=0;CHECK(read(fd,buffer,1)==-1 && errno==EINVAL);
 void *bad=mmap(0,4096,PROT_NONE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);CHECK(bad!=MAP_FAILED);errno=0;CHECK(read(fd,bad,4096)==-1 && errno==EFAULT);
 ssize_t bytes=read(duplicate,buffer,sizeof buffer);CHECK(bytes>0);unsigned masks=0,from=0,to=0;
 for(ssize_t at=0;at<bytes;) {struct inotify_event *e=(void*)(buffer+at);CHECK(bytes-at>=(ssize_t)sizeof *e && (ssize_t)(sizeof *e+e->len)<=bytes-at && e->wd==watch);masks|=e->mask;if(e->mask&IN_MOVED_FROM)from=e->cookie;if(e->mask&IN_MOVED_TO)to=e->cookie;at+=(ssize_t)(sizeof *e+e->len);}
 CHECK((masks&(IN_CREATE|IN_MODIFY|IN_CLOSE_WRITE|IN_MOVED_FROM|IN_MOVED_TO|IN_DELETE))==(IN_CREATE|IN_MODIFY|IN_CLOSE_WRITE|IN_MOVED_FROM|IN_MOVED_TO|IN_DELETE) && from && from==to);
 CHECK(close(fd)==0 && inotify_rm_watch(duplicate,watch)==0);bytes=read(duplicate,buffer,sizeof buffer);CHECK(bytes>=16 && (((struct inotify_event*)buffer)->mask&IN_IGNORED));errno=0;CHECK(read(duplicate,buffer,sizeof buffer)==-1 && errno==EAGAIN);
 errno=0;CHECK(inotify_init1(8)==-1 && errno==EINVAL);errno=0;CHECK(inotify_add_watch(duplicate,bad,IN_CREATE)==-1 && errno==EFAULT);errno=0;CHECK(inotify_rm_watch(duplicate,watch)==-1 && errno==EINVAL);
 CHECK(munmap(bad,4096)==0 && close(duplicate)==0 && close(ep)==0 && chdir("/home")==0);
 puts("notifications: inotify real VFS create/modify/close/rename/delete, cookies, dup, epoll, FIONREAD, watch removal and EFAULT rollback OK");
}
static void inotify_fork(void) {
 CHECK(mkdir("/home/notify",0700)==0 || errno==EEXIST);int fd=inotify_init();CHECK(fd>=0);int watch=inotify_add_watch(fd,"/home/notify",IN_CREATE|IN_ONESHOT);CHECK(watch>=0);
 pid_t child=fork();CHECK(child>=0);if(!child) {int file=open("/home/notify/child",O_CREAT|O_TRUNC|O_WRONLY,0600);CHECK(file>=0 && close(file)==0);_Exit(0);}
 char buffer[512];CHECK(read(fd,buffer,sizeof buffer)>=16 && (((struct inotify_event*)buffer)->mask&IN_CREATE));int status;CHECK(waitpid(child,&status,0)==child && !status);CHECK(close(fd)==0);
 puts("notifications: inotify inherited watch, child VFS mutation, blocking read and one-shot watch OK");
}
static void exec_prepare(const char *self) {
 sigset_t set;block_signals(&set);int fds[4];
 fds[0]=(int)syscall(SYS_signalfd,-1,&set,8);fds[1]=signalfd(-1,&set,SFD_CLOEXEC);
 fds[2]=inotify_init();fds[3]=inotify_init1(IN_CLOEXEC);
 char args[4][24];for(int i=0;i<4;++i){CHECK(fds[i]>=0);snprintf(args[i],sizeof args[i],"%d",fds[i]);}
 CHECK(kill(getpid(),SIGUSR1)==0);execl(self,self,"after-exec",args[0],args[1],args[2],args[3],(char*)0);CHECK(0);
}
static void exec_check(char **argv) {
 int fds[4];for(int i=0;i<4;++i)fds[i]=atoi(argv[i+2]);
 CHECK(fcntl(fds[0],F_GETFD)==0 && fcntl(fds[2],F_GETFD)==0);
 errno=0;CHECK(fcntl(fds[1],F_GETFD)==-1 && errno==EBADF);errno=0;CHECK(fcntl(fds[3],F_GETFD)==-1 && errno==EBADF);
 struct signalfd_siginfo info;CHECK(read(fds[0],&info,128)==128 && info.ssi_signo==SIGUSR1 && info.ssi_pid==(unsigned)getpid());
 int watch=inotify_add_watch(fds[2],"/home",IN_CREATE);CHECK(watch>=0 && inotify_rm_watch(fds[2],watch)==0);
 CHECK(close(fds[0])==0 && close(fds[2])==0);puts("notifications: signalfd/inotify native exec inheritance, pending preservation, legacy signalfd and CLOEXEC OK");
}
int main(int argc,char **argv) {
 setvbuf(stdout,0,_IONBF,0);
 if(argc==6 && !strcmp(argv[1],"after-exec")){exec_check(argv);return 0;}
 if(argc!=2)return 2;
 if(!strcmp(argv[1],"signal"))signal_basic();else if(!strcmp(argv[1],"signal-fork"))signal_fork();else if(!strcmp(argv[1],"signal-thread"))signal_thread();else if(!strcmp(argv[1],"inotify"))inotify_basic();else if(!strcmp(argv[1],"inotify-fork"))inotify_fork();else if(!strcmp(argv[1],"exec"))exec_prepare(argv[0]);else return 2;
 return 0;
}
