/* SPDX-License-Identifier: GPL-2.0-or-later */
#define _GNU_SOURCE
#include <unistd.h>
#include <stdint.h>
#include <errno.h>
#include <stdio.h>
#include <time.h>
#include <sys/syscall.h>
#include <sys/wait.h>
static volatile int cookie=11;
#define CHECK(x) do { if(!(x)) { printf("timer TEST FAIL line=%d pid=%ld errno=%d\n",__LINE__,(long)getpid(),errno); fflush(stdout); return 90; } } while(0)
static int64_t stamp(void) { struct timespec t; if(clock_gettime(CLOCK_MONOTONIC,&t)) return -1; return (int64_t)t.tv_sec*1000000000+t.tv_nsec; }
static struct timespec later(clockid_t clock,long nanos) {
    struct timespec t={0}; clock_gettime(clock,&t); t.tv_nsec+=nanos;
    if(t.tv_nsec>=1000000000) { ++t.tv_sec; t.tv_nsec-=1000000000; }
    return t;
}
int main(void) {
    int pipefd[2]; CHECK(!pipe(pipefd));
    pid_t child=fork(); CHECK(child>=0);
    if(!child) {
        CHECK(!close(pipefd[1]));
        int64_t start=stamp(), sent=0; CHECK(start>=0);
        struct timespec delay={0,500000000},remaining={17,19};
        CHECK(!syscall(SYS_nanosleep,&delay,&remaining));
        CHECK(stamp()-start>=490000000 && remaining.tv_sec==17 && remaining.tv_nsec==19 && cookie==11);
        CHECK(read(pipefd[0],&sent,sizeof(sent))==sizeof(sent) && sent-start<400000000);
        _exit(0);
    }
    CHECK(!close(pipefd[0])); cookie=22;
    int64_t sent=stamp(); CHECK(sent>=0 && write(pipefd[1],&sent,sizeof(sent))==sizeof(sent));
    for(unsigned i=0;i<12;++i) { struct timespec tiny={0,1000000}; CHECK(!nanosleep(&tiny,0)); }
    int status=0; CHECK(waitpid(child,&status,0)==child && status==0 && cookie==22 && !close(pipefd[1]));
    puts("timer: sleeping child released worker, parent progressed and independent deadlines survived switching"); CHECK(!fflush(stdout));
    const clockid_t clocks[]={CLOCK_MONOTONIC,CLOCK_REALTIME,CLOCK_BOOTTIME};
    for(unsigned i=0;i<3;++i) {
        struct timespec target=later(clocks[i],20000000),remaining={23,29};
        int64_t start=stamp();
        CHECK(!clock_nanosleep(clocks[i],TIMER_ABSTIME,&target,&remaining));
        CHECK(stamp()-start>=15000000 && remaining.tv_sec==23 && remaining.tv_nsec==29);
        struct timespec past={0,0}; CHECK(!clock_nanosleep(clocks[i],TIMER_ABSTIME,&past,0));
        struct timespec relative={0,10000000}; start=stamp();
        CHECK(!clock_nanosleep(clocks[i],0,&relative,&remaining) && stamp()-start>=9000000);
        CHECK(remaining.tv_sec==23 && remaining.tv_nsec==29);
    }
    puts("timer: relative and absolute monotonic, realtime and boottime sleeps OK"); CHECK(!fflush(stdout));
    struct timespec invalid={-1,0},zero={0,0},huge={INT64_MAX,0};
    errno=0; CHECK(syscall(SYS_nanosleep,&invalid,0)==-1 && errno==EINVAL);
    invalid.tv_sec=0; invalid.tv_nsec=1000000000;
    errno=0; CHECK(syscall(SYS_nanosleep,&invalid,0)==-1 && errno==EINVAL);
    errno=0; CHECK(syscall(SYS_nanosleep,(void*)1,0)==-1 && errno==EFAULT);
    errno=0; CHECK(syscall(SYS_nanosleep,&huge,0)==-1 && errno==EOVERFLOW);
    CHECK(syscall(SYS_nanosleep,&zero,(void*)1)==0);
    CHECK(clock_nanosleep(CLOCK_MONOTONIC,2,&zero,0)==EINVAL);
    CHECK(clock_nanosleep(99,0,&zero,0)==EINVAL);
    CHECK(clock_nanosleep(CLOCK_PROCESS_CPUTIME_ID,0,&zero,0)==ENOTSUP);
    CHECK(clock_nanosleep((clockid_t)-1,0,&zero,0)==EINVAL);
    CHECK(clock_nanosleep(CLOCK_PROCESS_CPUTIME_ID,0,&zero,0)==ENOTSUP);
    puts("timer: zero/past deadlines, untouched remainder and rejected inputs OK"); CHECK(!fflush(stdout));
    return 0;
}
