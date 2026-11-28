/* SPDX-License-Identifier: GPL-2.0-or-later */
#define _GNU_SOURCE
#include <unistd.h>
#include <stdio.h>
#include <stdint.h>
#include <errno.h>
#include <signal.h>
#include <sched.h>
#include <time.h>
#include <poll.h>
#include <sys/eventfd.h>
#include <sys/epoll.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#define CHECK(x) do { if(!(x)) { int error=errno; char text[180]; int n=snprintf(text,sizeof(text),"eintr TEST FAIL line=%d pid=%ld errno=%d\n",__LINE__,(long)getpid(),error); write(2,text,n); return 90; } } while(0)
static int gate=-1; static volatile sig_atomic_t handled=0;
static void handler(int signal) { (void)signal; ++handled; uint64_t one=1; if(write(gate,&one,8)!=8) _exit(91); }
static pid_t sender(int output) {
    pid_t parent=getpid(),child=fork(); if(child) return child;
    uint64_t value=0;
    if(sched_yield() || kill(parent,SIGUSR1) || read(gate,&value,8)!=8 || value!=1) _exit(92);
    if(output>=0 && write(output,"Z",1)!=1) _exit(93);
    _exit(17);
}
static int reap(pid_t child) { int status; CHECK(waitpid(child,&status,0)==child && WIFEXITED(status) && WEXITSTATUS(status)==17); return 0; }
int main(void) {
    gate=eventfd(0,0); CHECK(gate>=0); struct sigaction action={0}; action.sa_handler=handler;
    for(int restart=0;restart<2;++restart) {
        action.sa_flags=restart ? SA_RESTART : 0; CHECK(!sigaction(SIGUSR1,&action,0));
        int endpoints[2]; CHECK(!pipe(endpoints)); pid_t child=sender(endpoints[1]); CHECK(child>0);
        char byte=0; errno=0; ssize_t result=read(endpoints[0],&byte,1);
        if(restart) CHECK(result==1 && byte=='Z');
        else { CHECK(result==-1 && errno==EINTR); CHECK(read(endpoints[0],&byte,1)==1 && byte=='Z'); }
        CHECK(!reap(child) && !close(endpoints[0]) && !close(endpoints[1]));
        child=sender(-1); CHECK(child>0); int status; errno=0; pid_t waited=waitpid(child,&status,0);
        if(restart) CHECK(waited==child && WIFEXITED(status) && WEXITSTATUS(status)==17);
        else { CHECK(waited==-1 && errno==EINTR && !reap(child)); }
    }
    struct timespec request={10,0},remaining={123,456}; pid_t child=sender(-1); CHECK(child>0);
    errno=0; CHECK(nanosleep(&request,&remaining)==-1 && errno==EINTR && remaining.tv_sec>=0 && remaining.tv_sec<=10 &&
        remaining.tv_nsec>=0 && remaining.tv_nsec<1000000000 && (remaining.tv_sec || remaining.tv_nsec));
    CHECK(!reap(child));
    struct timespec deadline; CHECK(!clock_gettime(CLOCK_MONOTONIC,&deadline)); deadline.tv_sec+=10;
    remaining=(struct timespec){123,456}; child=sender(-1); CHECK(child>0);
    CHECK(clock_nanosleep(CLOCK_MONOTONIC,TIMER_ABSTIME,&deadline,&remaining)==EINTR && remaining.tv_sec==123 && remaining.tv_nsec==456 && !reap(child));
    child=sender(-1); CHECK(child>0); errno=0;
    CHECK(poll(0,0,10000)==-1 && errno==EINTR && !reap(child));
    remaining=(struct timespec){10,0}; child=sender(-1); CHECK(child>0); errno=0;
    CHECK(syscall(SYS_ppoll,0,0,&remaining,0,8)==-1 && errno==EINTR && remaining.tv_sec>=0 && remaining.tv_sec<=10 &&
        remaining.tv_nsec>=0 && remaining.tv_nsec<1000000000 && (remaining.tv_sec || remaining.tv_nsec) && !reap(child));
    int ep=epoll_create1(0); CHECK(ep>=0); struct epoll_event event;
    child=sender(-1); CHECK(child>0); errno=0;
    CHECK(epoll_wait(ep,&event,1,10000)==-1 && errno==EINTR && !reap(child) && !close(ep));
    child=sender(-1); CHECK(child>0); errno=0;
    CHECK(syscall(SYS_nanosleep,&request,(void*)1)==-1 && errno==EFAULT && !reap(child));
    action.sa_flags=0; CHECK(!sigaction(SIGUSR1,&action,0));
    int readyPipe[2]; CHECK(!pipe(readyPipe)); pid_t parent=getpid(); child=fork(); CHECK(child>=0);
    if(!child) {
        uint64_t value=0;
        CHECK(!sched_yield() && write(readyPipe[1],"Z",1)==1 && !kill(parent,SIGUSR1));
        CHECK(read(gate,&value,8)==8 && value==1); _exit(17);
    }
    char readyByte=0; CHECK(read(readyPipe[0],&readyByte,1)==1 && readyByte=='Z' && !reap(child));
    CHECK(handled==11 && !close(readyPipe[0]) && !close(readyPipe[1]) && !close(gate));
    puts("eintr: native read/wait restart, nanosleep/clock/ppoll remainders, poll/epoll interruption and handlers OK"); return 0;
}
