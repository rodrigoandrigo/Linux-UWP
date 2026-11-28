/* SPDX-License-Identifier: GPL-2.0-or-later */
#define _GNU_SOURCE
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <errno.h>
#include <fcntl.h>
#include <time.h>
#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <sys/timerfd.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#define CHECK(x) do { if(!(x)) { printf("epoll TEST FAIL line=%d pid=%ld errno=%d\n",__LINE__,(long)getpid(),errno); fflush(stdout); return 90; } } while(0)
int main(int argc,char** argv) {
    struct epoll_event event={0}, ready[4]; uint64_t value=1;
    if(argc==5) {
        int ep=atoi(argv[2]),fd=atoi(argv[3]),closed=atoi(argv[4]);
        CHECK(epoll_wait(ep,ready,4,0)==1 && ready[0].data.u64==0x123456789abcdef0ULL);
        CHECK(read(fd,&value,8)==8 && value==1);
        errno=0; CHECK(fcntl(closed,F_GETFD)==-1 && errno==EBADF);
        CHECK(!epoll_ctl(ep,EPOLL_CTL_DEL,fd,0));
        CHECK(!close(fd) && !close(ep));
        puts("epoll: inherited registrations, native exec and CLOEXEC OK"); return 0;
    }
    CHECK(argc==1);
    errno=0; CHECK(epoll_create(0)==-1 && errno==EINVAL);
    errno=0; CHECK(epoll_create1(1)==-1 && errno==EINVAL);
    int ep=epoll_create1(EPOLL_CLOEXEC),fd=eventfd(0,EFD_NONBLOCK); CHECK(ep>=0 && fd>=0);
    CHECK(fcntl(ep,F_GETFD)==FD_CLOEXEC);
    event.events=EPOLLIN; event.data.u64=0xfedcba9876543210ULL;
    CHECK(!epoll_ctl(ep,EPOLL_CTL_ADD,fd,&event));
    errno=0; CHECK(epoll_ctl(ep,EPOLL_CTL_ADD,fd,&event)==-1 && errno==EEXIST);
    CHECK(epoll_wait(ep,ready,4,0)==0 && write(fd,&value,8)==8);
    CHECK(epoll_wait(ep,ready,4,0)==1 && ready[0].events==EPOLLIN && ready[0].data.u64==event.data.u64);
    CHECK(epoll_wait(ep,ready,4,0)==1); // level-triggered
    event.events=EPOLLIN|EPOLLONESHOT; event.data.u64=77;
    CHECK(!epoll_ctl(ep,EPOLL_CTL_MOD,fd,&event));
    CHECK(epoll_wait(ep,ready,4,0)==1 && ready[0].data.u64==77);
    CHECK(epoll_wait(ep,ready,4,0)==0);
    CHECK(!epoll_ctl(ep,EPOLL_CTL_MOD,fd,&event) && epoll_wait(ep,ready,4,0)==1);
    CHECK(read(fd,&value,8)==8 && !epoll_ctl(ep,EPOLL_CTL_DEL,fd,0));
    errno=0; CHECK(epoll_ctl(ep,EPOLL_CTL_MOD,fd,&event)==-1 && errno==ENOENT);
    event.events=EPOLLIN|EPOLLET;
    CHECK(!epoll_ctl(ep,EPOLL_CTL_ADD,fd,&event) && write(fd,&value,8)==8);
    CHECK(epoll_wait(ep,ready,4,0)==1 && epoll_wait(ep,ready,4,0)==0);
    CHECK(read(fd,&value,8)==8 && write(fd,&value,8)==8 && epoll_wait(ep,ready,4,0)==1);
    CHECK(read(fd,&value,8)==8 && !epoll_ctl(ep,EPOLL_CTL_DEL,fd,0));
    int alias=dup(fd); CHECK(alias>=0);
    event.events=EPOLLIN; event.data.u64=11; CHECK(!epoll_ctl(ep,EPOLL_CTL_ADD,fd,&event));
    event.data.u64=22; CHECK(!epoll_ctl(ep,EPOLL_CTL_ADD,alias,&event));
    CHECK(write(fd,&value,8)==8 && epoll_wait(ep,ready,4,0)==2);
    CHECK((ready[0].data.u64==11 && ready[1].data.u64==22) || (ready[0].data.u64==22 && ready[1].data.u64==11));
    CHECK(!close(fd) && epoll_wait(ep,ready,4,0)==2); // alias retains both watches
    int replacement=eventfd(0,EFD_NONBLOCK); CHECK(replacement==fd);
    errno=0; CHECK(epoll_ctl(ep,EPOLL_CTL_MOD,replacement,&event)==-1 && errno==ENOENT);
    event.data.u64=23; CHECK(!epoll_ctl(ep,EPOLL_CTL_ADD,replacement,&event));
    CHECK(write(replacement,&value,8)==8 && epoll_wait(ep,ready,4,0)==3);
    CHECK(!close(replacement) && epoll_wait(ep,ready,4,0)==2);
    CHECK(!close(alias) && epoll_wait(ep,ready,4,0)==0); // last close removes both
    fd=eventfd(0,EFD_NONBLOCK); CHECK(fd>=0);
    event.data.u64=33; CHECK(!epoll_ctl(ep,EPOLL_CTL_ADD,fd,&event));
    int epAlias=dup(ep); CHECK(epAlias>=0);
    pid_t child=fork(); CHECK(child>=0);
    if(!child) {
        event.data.u64=44; CHECK(!epoll_ctl(epAlias,EPOLL_CTL_MOD,fd,&event));
        struct timespec delay={0,30000000}; CHECK(!nanosleep(&delay,0));
        CHECK(write(fd,&value,8)==8); _exit(0);
    }
    CHECK(epoll_wait(ep,ready,4,1000)==1 && ready[0].data.u64==44);
    int status; CHECK(waitpid(child,&status,0)==child && status==0);
    CHECK(read(fd,&value,8)==8 && !epoll_ctl(epAlias,EPOLL_CTL_DEL,fd,0));
    CHECK(!close(epAlias));
    int pipefd[2]; CHECK(!pipe(pipefd));
    event.events=EPOLLOUT; event.data.u64=66;
    CHECK(!epoll_ctl(ep,EPOLL_CTL_ADD,pipefd[1],&event));
    child=fork(); CHECK(child>=0);
    if(!child) { CHECK(!close(ep) && !close(pipefd[0]) && !close(pipefd[1])); _exit(0); }
    CHECK(!close(pipefd[1])); char byte;
    CHECK(read(pipefd[0],&byte,1)==0); // hidden watch references must not suppress EOF
    CHECK(waitpid(child,&status,0)==child && status==0 && !close(pipefd[0]));
    CHECK(epoll_wait(ep,ready,4,0)==0);
    int inner=epoll_create(1); CHECK(inner>=0);
    event.events=EPOLLIN; event.data.u64=67; CHECK(!epoll_ctl(inner,EPOLL_CTL_ADD,fd,&event));
    event.data.u64=68; CHECK(!epoll_ctl(ep,EPOLL_CTL_ADD,inner,&event));
    errno=0; CHECK(epoll_ctl(inner,EPOLL_CTL_ADD,ep,&event)==-1 && errno==ELOOP);
    value=1; CHECK(write(fd,&value,8)==8 && epoll_wait(ep,ready,4,0)==1 && ready[0].data.u64==68);
    CHECK(read(fd,&value,8)==8 && epoll_wait(ep,ready,4,0)==0);
    CHECK(!close(fd) && epoll_wait(ep,ready,4,0)==0); // prune nested interests too
    CHECK(!close(inner) && epoll_wait(ep,ready,4,0)==0);
    fd=eventfd(0,EFD_NONBLOCK); CHECK(fd>=0);
    struct timespec before,after; CHECK(!clock_gettime(CLOCK_MONOTONIC,&before));
    CHECK(epoll_pwait(ep,ready,4,30,0)==0 && !clock_gettime(CLOCK_MONOTONIC,&after));
    CHECK((after.tv_sec-before.tv_sec)*1000000000LL+after.tv_nsec-before.tv_nsec>=20000000);
    struct timespec shortWait={0,1000000}; CHECK(syscall(SYS_epoll_pwait2,ep,ready,4,&shortWait,0,8)==0);
    int timer=timerfd_create(CLOCK_MONOTONIC,0); CHECK(timer>=0);
    struct itimerspec spec={{0,0},{0,20000000}}; CHECK(!timerfd_settime(timer,0,&spec,0));
    event.events=EPOLLIN; event.data.u64=55; CHECK(!epoll_ctl(ep,EPOLL_CTL_ADD,timer,&event));
    CHECK(epoll_wait(ep,ready,4,-1)==1 && ready[0].data.u64==55 && read(timer,&value,8)==8);
    CHECK(!epoll_ctl(ep,EPOLL_CTL_DEL,timer,0) && !close(timer));
    event.events=EPOLLIN|EPOLLONESHOT; event.data.u64=99; CHECK(!epoll_ctl(ep,EPOLL_CTL_ADD,fd,&event));
    value=1; CHECK(write(fd,&value,8)==8);
    errno=0; CHECK(syscall(SYS_epoll_wait,ep,(void*)1,4,0)==-1 && errno==EFAULT);
    CHECK(epoll_wait(ep,ready,4,0)==1 && ready[0].data.u64==99 && read(fd,&value,8)==8);
    CHECK(!epoll_ctl(ep,EPOLL_CTL_DEL,fd,0));
    errno=0; CHECK(epoll_ctl(ep,EPOLL_CTL_ADD,1,&event)==-1 && errno==EPERM);
    puts("epoll: real kernel LT/ET/ONESHOT, dup/close, fork wakeup, timerfd, timeouts and EFAULT rollback OK"); CHECK(!fflush(stdout));
    CHECK(!fcntl(ep,F_SETFD,0));
    event.events=EPOLLIN; event.data.u64=0x123456789abcdef0ULL;
    CHECK(!epoll_ctl(ep,EPOLL_CTL_ADD,fd,&event) && write(fd,&value,8)==8);
    int closed=epoll_create1(EPOLL_CLOEXEC); CHECK(closed>=0);
    char a[20],b[20],c[20]; snprintf(a,sizeof(a),"%d",ep); snprintf(b,sizeof(b),"%d",fd); snprintf(c,sizeof(c),"%d",closed);
    char* args[]={argv[0],"--exec",a,b,c,0}; execv(argv[0],args); CHECK(0);
}
