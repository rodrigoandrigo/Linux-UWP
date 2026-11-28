/* SPDX-License-Identifier: GPL-2.0-or-later */
#define _GNU_SOURCE
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <sched.h>
#include <signal.h>
#include <sys/eventfd.h>
#include <sys/epoll.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#define CHECK(x) do { if(!(x)) { int error=errno; char text[180]; int n=snprintf(text,sizeof(text),"clone-files TEST FAIL line=%d pid=%ld errno=%d\n",__LINE__,(long)getpid(),error); write(2,text,n); return 90; } } while(0)
static int put(int fd,uint64_t value) { return write(fd,&value,8)==8; }
static uint64_t get(int fd) { uint64_t value=0; return read(fd,&value,8)==8 ? value : UINT64_MAX; }
static int dead(int fd) { errno=0; return fcntl(fd,F_GETFD)==-1 && errno==EBADF; }
int main(int argc,char** argv) {
    if(argc==6) {
        int keep=atoi(argv[2]),closed=atoi(argv[3]),ack=atoi(argv[4]),gate=atoi(argv[5]);
        CHECK(dead(closed) && !close(keep));
        int local=open("/home/clone-exec-private.txt",O_CREAT|O_TRUNC|O_WRONLY,0600); CHECK(local>=0 && dup2(local,61)==61);
        CHECK(put(ack,1) && get(gate)==1);
        CHECK(!close(local) && !close(61));
        puts("clone-files: exec detached the shared table before CLOEXEC and private descriptor changes OK"); return 33;
    }
    CHECK(argc==1);
    int keep=open("/home/clone-files.txt",O_CREAT|O_TRUNC|O_RDWR,0600); CHECK(keep>=0);
    CHECK(write(keep,"shared-file",11)==11 && lseek(keep,0,SEEK_SET)==0);
    int ack=eventfd(0,0),gate=eventfd(0,0); CHECK(ack>=0 && gate>=0);
    pid_t child=(pid_t)syscall(SYS_clone,SIGCHLD|CLONE_FILES,0,0,0,0); CHECK(child>=0);
    if(!child) {
        CHECK(!close(keep) && put(ack,1) && get(gate)==1);
        int opened=open("/home/clone-files.txt",O_RDONLY|O_CLOEXEC); CHECK(opened>=0);
        CHECK(put(ack,(uint64_t)opened) && get(gate)==1);
        CHECK(fcntl(opened,F_GETFD)==0 && fcntl(61,F_GETFD)==0 && !close(61));
        CHECK(put(ack,1)); _exit(21);
    }
    CHECK(get(ack)==1 && dead(keep) && put(gate,1));
    keep=(int)get(ack); CHECK(keep>=0 && fcntl(keep,F_GETFD)==FD_CLOEXEC);
    char bytes[12]={0}; CHECK(read(keep,bytes,11)==11 && !memcmp(bytes,"shared-file",11));
    CHECK(!fcntl(keep,F_SETFD,0) && dup2(keep,61)==61 && put(gate,1));
    CHECK(get(ack)==1 && dead(61));
    int status; CHECK(waitpid(child,&status,0)==child && WIFEXITED(status) && WEXITSTATUS(status)==21);
    CHECK(fcntl(keep,F_GETFD)==0); // child exit must not close a still-shared table
    pid_t copied=fork(); CHECK(copied>=0);
    if(!copied) { CHECK(!close(keep)); _exit(25); }
    CHECK(waitpid(copied,&status,0)==copied && WIFEXITED(status) && WEXITSTATUS(status)==25 && fcntl(keep,F_GETFD)==0);
    int oldPipe[2],newPipe[2]; CHECK(!pipe(oldPipe) && !pipe(newPipe));
    child=(pid_t)syscall(SYS_clone,SIGCHLD|CLONE_FILES,0,0,0,0); CHECK(child>=0);
    if(!child) {
        CHECK(!sched_yield() && !close(oldPipe[0]) && dup2(newPipe[0],oldPipe[0])==oldPipe[0] && !close(newPipe[0]));
        CHECK(write(oldPipe[1],"A",1)==1 && write(newPipe[1],"B",1)==1); _exit(27);
    }
    char byte;
    CHECK(read(oldPipe[0],&byte,1)==1 && byte=='A'); // in-flight read holds old description
    CHECK(read(oldPipe[0],&byte,1)==1 && byte=='B'); // next syscall sees the replacement
    CHECK(waitpid(child,&status,0)==child && WIFEXITED(status) && WEXITSTATUS(status)==27);
    CHECK(!close(oldPipe[0]) && !close(oldPipe[1]) && !close(newPipe[1]));
    int event=eventfd(0,0),ep=epoll_create1(0),other=dup(keep); CHECK(event>=0 && ep>=0 && other>=0);
    struct epoll_event interest={.events=EPOLLIN,.data.u64=0x123456789abcdef0ULL},ready;
    CHECK(!epoll_ctl(ep,EPOLL_CTL_ADD,event,&interest));
    child=(pid_t)syscall(SYS_clone,SIGCHLD|CLONE_FILES,0,0,0,0); CHECK(child>=0);
    if(!child) { CHECK(!sched_yield() && !close(ep) && dup2(other,ep)==ep && put(event,1)); _exit(28); }
    CHECK(epoll_wait(ep,&ready,1,1000)==1 && ready.data.u64==interest.data.u64);
    errno=0; CHECK(epoll_wait(ep,&ready,1,0)==-1 && errno==EINVAL);
    CHECK(waitpid(child,&status,0)==child && WIFEXITED(status) && WEXITSTATUS(status)==28);
    CHECK(!close(ep) && !close(other) && !close(event));
    puts("clone-files: blocked read and epoll retained original descriptions across close/reuse OK"); CHECK(!fflush(stdout));
    int closed=dup(keep),victim=dup(keep); CHECK(closed>=0 && victim>=0 && !fcntl(closed,F_SETFD,FD_CLOEXEC));
    uint64_t args[11]={0}; args[0]=CLONE_FILES; args[4]=SIGCHLD;
    child=(pid_t)syscall(SYS_clone3,args,sizeof(args)); CHECK(child>=0);
    if(!child) {
        char* invalid[]={"missing",0}; errno=0;
        CHECK(execv("/home/no-such-clone-program",invalid)==-1 && errno==ENOENT);
        CHECK(!close(victim) && put(ack,1) && get(gate)==1); // failed exec retained sharing
        char a[20],b[20],c[20],d[20]; snprintf(a,sizeof(a),"%d",keep); snprintf(b,sizeof(b),"%d",closed);
        snprintf(c,sizeof(c),"%d",ack); snprintf(d,sizeof(d),"%d",gate);
        char* next[]={argv[0],"--exec",a,b,c,d,0}; execv(argv[0],next); CHECK(0);
    }
    CHECK(get(ack)==1 && dead(victim) && fcntl(closed,F_GETFD)==FD_CLOEXEC && put(gate,1));
    CHECK(get(ack)==1 && fcntl(keep,F_GETFD)==0 && fcntl(closed,F_GETFD)==FD_CLOEXEC && dead(61));
    CHECK(put(gate,1) && waitpid(child,&status,0)==child && WIFEXITED(status) && WEXITSTATUS(status)==33);
    CHECK(fcntl(keep,F_GETFD)==0 && !close(keep) && !close(closed) && !close(ack) && !close(gate));
    puts("clone-files: shared close/open/dup/FD flags, child lifetime, fork isolation and failed-exec sharing OK");
    return 0;
}
