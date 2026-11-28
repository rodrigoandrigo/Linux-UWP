/* SPDX-License-Identifier: GPL-2.0-or-later */
#define _GNU_SOURCE
#include <unistd.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <sched.h>
#include <sys/wait.h>
#define CHECK(x) do { if(!(x)) { int error=errno; char text[160]; int n=snprintf(text,sizeof(text),"stack TEST FAIL line=%d pid=%ld errno=%d\n",__LINE__,(long)getpid(),error); write(2,text,n); return 90; } } while(0)
static __thread unsigned tls=17;
static volatile sig_atomic_t handled=0;
static void handler(int signal) {
    volatile unsigned char local[65536];
    for(unsigned i=0;i<sizeof(local);i+=4096) local[i]=(unsigned char)(i/4096+signal);
    for(unsigned i=0;i<sizeof(local);i+=4096) if(local[i]!=(unsigned char)(i/4096+signal)) _exit(91);
    ++handled;
}
__attribute__((noinline)) static int leaf(void) {
    unsigned char data[1024*1024];
    for(unsigned i=0;i<sizeof(data);++i) data[i]=(unsigned char)(i*13+7);
    int fd=open("/home/large-stack.bin",O_CREAT|O_TRUNC|O_RDWR,0600); CHECK(fd>=0);
    for(unsigned at=0;at<sizeof(data);) { ssize_t n=write(fd,data+at,sizeof(data)-at); CHECK(n>0); at+=(unsigned)n; }
    CHECK(lseek(fd,0,SEEK_SET)==0); memset(data,0,sizeof(data));
    for(unsigned at=0;at<sizeof(data);) { ssize_t n=read(fd,data+at,sizeof(data)-at); CHECK(n>0); at+=(unsigned)n; }
    CHECK(!close(fd)); for(unsigned i=0;i<sizeof(data);++i) CHECK(data[i]==(unsigned char)(i*13+7));
    pid_t child=fork(); CHECK(child>=0);
    if(!child) {
        tls=41; data[131072]=99;
        for(int i=0;i<12;++i) { CHECK(!sched_yield() && data[131072]==99 && tls==41); }
        _exit(23);
    }
    CHECK(kill(getpid(),SIGUSR1)==0 && handled==1);
    for(int i=0;i<12;++i) CHECK(!sched_yield() && data[131072]==7 && tls==17);
    int status; CHECK(waitpid(child,&status,0)==child && WIFEXITED(status) && WEXITSTATUS(status)==23);
    for(unsigned i=0;i<sizeof(data);++i) CHECK(data[i]==(unsigned char)(i*13+7));
    return 0;
}
__attribute__((noinline)) static int descend(unsigned depth) {
    volatile unsigned char frame[131072];
    for(unsigned i=0;i<sizeof(frame);i+=257) frame[i]=(unsigned char)(depth+i);
    int result=depth ? descend(depth-1) : leaf();
    CHECK(!result);
    for(unsigned i=0;i<sizeof(frame);i+=257) CHECK(frame[i]==(unsigned char)(depth+i));
    return 0;
}
__attribute__((noinline)) static int fresh(void) {
    volatile unsigned char frame[2*1024*1024];
    for(unsigned i=0;i<sizeof(frame);i+=4096) frame[i]=(unsigned char)(i/4096);
    CHECK(tls==17 && !sched_yield());
    for(unsigned i=0;i<sizeof(frame);i+=4096) CHECK(frame[i]==(unsigned char)(i/4096));
    puts("stack: fresh 2 MiB native exec stack, TLS and resumption OK"); return 0;
}
int main(int argc,char** argv) {
    if(argc==2) return fresh();
    CHECK(argc==1); struct sigaction action={0}; action.sa_handler=handler;
    CHECK(!sigaction(SIGUSR1,&action,0) && !descend(47));
    puts("stack: 7 MiB nested stack, 1 MiB syscall buffers, fork isolation, signal stack and native continuation OK"); CHECK(!fflush(stdout));
    char* args[]={argv[0],"--exec",0}; execv(argv[0],args); CHECK(0);
}
