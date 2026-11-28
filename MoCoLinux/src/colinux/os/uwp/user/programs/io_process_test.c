/* SPDX-License-Identifier: GPL-2.0-or-later */
#define _GNU_SOURCE
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <sys/uio.h>
#include <sys/syscall.h>
#include <time.h>
#define CHECK(x) do { if(!(x)) { printf("io TEST FAIL line=%d pid=%ld errno=%d\n",__LINE__,(long)getpid(),errno); fflush(stdout); return 90; } } while(0)
static int done(pid_t child) { int status=0; return waitpid(child,&status,0)==child && status==0; }
static long long now(void) { struct timespec t; if(clock_gettime(CLOCK_MONOTONIC,&t)) return -1; return (long long)t.tv_sec*1000000000+t.tv_nsec; }
int main(void) {
    int data[2],ack[2]; CHECK(!pipe(data) && !pipe(ack));
    pid_t child=fork(); CHECK(child>=0);
    char value=0;
    if(!child) {
        CHECK(!close(data[1]) && !close(ack[0]));
        CHECK(read(data[0],&value,1)==1 && value=='Q');
        CHECK(write(ack[1],"R",1)==1);
        _exit(0);
    }
    CHECK(!close(data[0]) && !close(ack[1]));
    CHECK(write(data[1],"Q",1)==1 && read(ack[0],&value,1)==1 && value=='R' && done(child));
    CHECK(!close(data[1]) && !close(ack[0]));
    puts("io: blocking pipe request and reply across native processes OK"); CHECK(!fflush(stdout));
    CHECK(!pipe(data)); child=fork(); CHECK(child>=0);
    unsigned char buffer[8192]; memset(buffer,0x5a,sizeof(buffer));
    if(!child) {
        CHECK(!close(data[0]));
        for(unsigned sent=0;sent<262144;) {
            struct iovec vector={buffer,sizeof(buffer)};
            ssize_t count=writev(data[1],&vector,1); CHECK(count>0);
            sent+=(unsigned)count; CHECK(!(fcntl(data[1],F_GETFL)&O_NONBLOCK));
        }
        _exit(0);
    }
    CHECK(!close(data[1]));
    unsigned received=0;
    for(;;) {
        struct iovec vector={buffer,sizeof(buffer)};
        ssize_t count=readv(data[0],&vector,1); CHECK(count>=0); if(!count) break;
        for(ssize_t i=0;i<count;++i) CHECK(buffer[i]==0x5a);
        received+=(unsigned)count; CHECK(!(fcntl(data[0],F_GETFL)&O_NONBLOCK));
    }
    CHECK(received==262144 && done(child) && !close(data[0]));
    puts("io: full pipe writev/readv backpressure, flags and EOF OK"); CHECK(!fflush(stdout));
    CHECK(!pipe(data)); child=fork(); CHECK(child>=0);
    if(!child) {
        CHECK(!close(data[1])); struct pollfd p={data[0],POLLIN,0};
        CHECK(poll(&p,1,-1)==1 && (p.revents&POLLIN) && read(data[0],&value,1)==1 && value=='P');
        long long start=now(); CHECK(start>=0 && poll(0,0,40)==0 && now()-start>=35000000);
        struct timespec timeout={0,20000000}; start=now();
        CHECK(syscall(SYS_ppoll,0,0,&timeout,0,8)==0 && now()-start>=15000000 && !timeout.tv_sec && !timeout.tv_nsec);
        _exit(0);
    }
    CHECK(!close(data[0]) && write(data[1],"P",1)==1 && !close(data[1]) && done(child));
    CHECK(!pipe2(data,O_NONBLOCK)); errno=0; CHECK(read(data[0],&value,1)==-1 && errno==EAGAIN);
    CHECK(write(data[1],"S",1)==1); errno=0;
    CHECK(syscall(SYS_read,data[0],(void*)1,1)==-1 && errno==EFAULT);
    CHECK(read(data[0],&value,1)==1 && value=='S' && !close(data[0]) && !close(data[1]));
    puts("io: poll wakeup, preserved deadlines, nonblocking mode and EFAULT contents OK"); CHECK(!fflush(stdout));
    char first[7], last=0;
    struct iovec input[2]={{first,sizeof(first)},{&last,1}};
    CHECK(readv(0,input,2)==7 && !memcmp(first,"abcdef\n",7));
    CHECK(read(0,&last,1)==0);
    puts("io: delayed console readv short count and EOF wakeup OK"); CHECK(!fflush(stdout));
    return 0;
}
