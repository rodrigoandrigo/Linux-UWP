/* SPDX-License-Identifier: GPL-2.0-or-later */
#define _GNU_SOURCE
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <time.h>
#include <sys/eventfd.h>
#include <sys/timerfd.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#define CHECK(x) do { if(!(x)) { printf("fd-events TEST FAIL line=%d pid=%ld errno=%d\n",__LINE__,(long)getpid(),errno); fflush(stdout); return 90; } } while(0)
int main(int argc,char** argv) {
    uint64_t value=0;
    if(argc==6) {
        int event=atoi(argv[2]),closedEvent=atoi(argv[3]),timer=atoi(argv[4]),closedTimer=atoi(argv[5]);
        struct itimerspec time;
        CHECK(read(event,&value,8)==8 && value==13);
        errno=0; CHECK(fcntl(closedEvent,F_GETFD)==-1 && errno==EBADF);
        CHECK(!timerfd_gettime(timer,&time) && time.it_value.tv_sec>=0 && (time.it_value.tv_sec || time.it_value.tv_nsec));
        errno=0; CHECK(fcntl(closedTimer,F_GETFD)==-1 && errno==EBADF);
        struct itimerspec zero={0}; CHECK(!timerfd_settime(timer,0,&zero,0));
        CHECK(!close(event) && !close(timer));
        puts("fd-events: kernel event/timer descriptors and CLOEXEC survived native exec correctly"); CHECK(!fflush(stdout));
        return 0;
    }
    CHECK(argc==1);
    int event=eventfd(0,EFD_NONBLOCK|EFD_CLOEXEC); CHECK(event>=0);
    CHECK(fcntl(event,F_GETFD)==FD_CLOEXEC && (fcntl(event,F_GETFL)&O_NONBLOCK));
    errno=0; CHECK(read(event,&value,8)==-1 && errno==EAGAIN);
    value=5; CHECK(write(event,&value,8)==8 && read(event,&value,8)==8 && value==5);
    value=UINT64_MAX; errno=0; CHECK(write(event,&value,8)==-1 && errno==EINVAL);
    errno=0; CHECK(read(event,&value,4)==-1 && errno==EINVAL); CHECK(!close(event));
    event=eventfd(2,EFD_SEMAPHORE|EFD_NONBLOCK); CHECK(event>=0);
    int alias=dup(event); CHECK(alias>=0);
    CHECK(read(event,&value,8)==8 && value==1 && read(alias,&value,8)==8 && value==1);
    errno=0; CHECK(read(alias,&value,8)==-1 && errno==EAGAIN && !close(alias) && !close(event));
    event=(int)syscall(SYS_eventfd,9); CHECK(event>=0 && read(event,&value,8)==8 && value==9 && !close(event));
    event=eventfd(0,0); CHECK(event>=0);
    pid_t child=fork(); CHECK(child>=0);
    if(!child) { CHECK(read(event,&value,8)==8 && value==7); value=9; CHECK(write(event,&value,8)==8 && !(fcntl(event,F_GETFL)&O_NONBLOCK)); _exit(0); }
    value=7; CHECK(write(event,&value,8)==8); int status=0;
    CHECK(waitpid(child,&status,0)==child && status==0 && read(event,&value,8)==8 && value==9 && !close(event));
    puts("fd-events: real eventfd counters, semaphore, dup, fork and blocking wakeup OK"); CHECK(!fflush(stdout));
    int timer=timerfd_create(CLOCK_MONOTONIC,TFD_NONBLOCK|TFD_CLOEXEC); CHECK(timer>=0);
    struct itimerspec current={0},periodic={{0,10000000},{0,20000000}},old;
    CHECK(!timerfd_gettime(timer,&current) && !current.it_value.tv_sec && !current.it_value.tv_nsec);
    CHECK(!timerfd_settime(timer,0,&periodic,&old) && !old.it_value.tv_sec && !old.it_value.tv_nsec);
    struct pollfd pollfd={timer,POLLIN,0}; CHECK(poll(&pollfd,1,1000)==1 && (pollfd.revents&POLLIN));
    struct timespec delay={0,35000000}; CHECK(!nanosleep(&delay,0));
    CHECK(read(timer,&value,8)==8 && value>=3);
    struct itimerspec zero={0}; CHECK(!timerfd_settime(timer,0,&zero,&old) && old.it_interval.tv_nsec==10000000);
    errno=0; CHECK(read(timer,&value,8)==-1 && errno==EAGAIN);
    struct itimerspec once={{0,0},{0,200000000}};
    CHECK(!timerfd_settime(timer,0,&once,0));
    errno=0; CHECK(syscall(SYS_timerfd_settime,timer,0,&zero,(void*)1)==-1 && errno==EFAULT);
    CHECK(!timerfd_gettime(timer,&current) && (current.it_value.tv_sec || current.it_value.tv_nsec));
    CHECK(!timerfd_settime(timer,0,&zero,0) && !close(timer));
    timer=timerfd_create(CLOCK_REALTIME,0); CHECK(timer>=0);
    CHECK(!clock_gettime(CLOCK_REALTIME,&once.it_value)); once.it_value.tv_nsec+=20000000;
    if(once.it_value.tv_nsec>=1000000000) { ++once.it_value.tv_sec; once.it_value.tv_nsec-=1000000000; }
    CHECK(!timerfd_settime(timer,TFD_TIMER_ABSTIME,&once,0) && read(timer,&value,8)==8 && value==1 && !close(timer));
    puts("fd-events: real timerfd periodic/absolute clocks, poll, blocking read, disarm and EFAULT rollback OK"); CHECK(!fflush(stdout));
    event=eventfd(13,0); int closedEvent=eventfd(7,EFD_CLOEXEC);
    timer=timerfd_create(CLOCK_MONOTONIC,0); int closedTimer=timerfd_create(CLOCK_MONOTONIC,TFD_CLOEXEC);
    CHECK(event>=0 && closedEvent>=0 && timer>=0 && closedTimer>=0);
    once.it_value.tv_sec=5; once.it_value.tv_nsec=0; CHECK(!timerfd_settime(timer,0,&once,0));
    char args[4][16]; snprintf(args[0],16,"%d",event); snprintf(args[1],16,"%d",closedEvent); snprintf(args[2],16,"%d",timer); snprintf(args[3],16,"%d",closedTimer);
    char* values[]={argv[0],"--verify",args[0],args[1],args[2],args[3],0}; execv(argv[0],values);
    return 91;
}
