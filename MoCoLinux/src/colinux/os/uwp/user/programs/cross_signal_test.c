/* SPDX-License-Identifier: GPL-2.0-or-later */
#define _GNU_SOURCE
#include <unistd.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <errno.h>
#include <signal.h>
#include <sched.h>
#include <time.h>
#include <sys/eventfd.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#define CHECK(x) do { if(!(x)) { int error=errno; char text[180]; int n=snprintf(text,sizeof(text),"cross-signals TEST FAIL line=%d pid=%ld errno=%d\n",__LINE__,(long)getpid(),error); write(2,text,n); return 90; } } while(0)
static volatile sig_atomic_t usr1=0,usr2=0;
static int ack=-1;
static int put(int fd) { uint64_t one=1; return write(fd,&one,8)==8; }
static uint64_t get(int fd) { uint64_t value=0; return read(fd,&value,8)==8 ? value : UINT64_MAX; }
static void handler(int signal) { if(signal==SIGUSR1) ++usr1; else if(signal==SIGUSR2) ++usr2; if(!put(ack)) _exit(91); }
int main(int argc,char** argv) {
    if(argc==2 && !strcmp(argv[1],"--root-block")) {
        int endpoints[2]; CHECK(!pipe(endpoints)); pid_t parent=getpid(),sender=fork(); CHECK(sender>=0);
        if(!sender) { CHECK(!sched_yield() && !kill(parent,SIGTERM)); _exit(94); }
        puts("cross-signals: root waiting for child termination signal"); CHECK(!fflush(stdout));
        char byte; CHECK(read(endpoints[0],&byte,1)==1); CHECK(0);
    }
    CHECK(argc==1);
    ack=eventfd(0,0); int gate=eventfd(0,0); CHECK(ack>=0 && gate>=0);
    struct sigaction action={0}; action.sa_handler=handler;
    CHECK(!sigemptyset(&action.sa_mask) && !sigaction(SIGUSR1,&action,0) && !sigaction(SIGUSR2,&action,0));
    pid_t parent=getpid(),child=fork(); CHECK(child>=0);
    if(!child) {
        CHECK(!kill(parent,0) && !kill(parent,SIGUSR1));
        CHECK(!syscall(SYS_tkill,parent,SIGUSR2) && !syscall(SYS_tgkill,parent,parent,SIGUSR1));
        CHECK(get(ack)==3);
        errno=0; CHECK(syscall(SYS_tgkill,parent,getpid(),SIGUSR1)==-1 && errno==ESRCH);
        errno=0; CHECK(kill(parent,65)==-1 && errno==EINVAL);
        errno=0; CHECK(kill(999999,0)==-1 && errno==ESRCH); _exit(17);
    }
    while(usr1<2 || usr2<1) CHECK(!sched_yield());
    int status; CHECK(waitpid(child,&status,0)==child && WIFEXITED(status) && WEXITSTATUS(status)==17);
    int pipefd[2]; CHECK(!pipe(pipefd));
    child=fork(); CHECK(child>=0);
    if(!child) { char byte; CHECK(read(pipefd[0],&byte,1)==1); _exit(92); }
    CHECK(!kill(child,0) && !kill(child,SIGTERM));
    CHECK(waitpid(child,&status,0)==child && WIFSIGNALED(status) && WTERMSIG(status)==SIGTERM);
    CHECK(!close(pipefd[0]) && !close(pipefd[1]));
    struct timespec before,after; CHECK(!clock_gettime(CLOCK_MONOTONIC,&before));
    child=fork(); CHECK(child>=0);
    if(!child) {
        sigset_t blocked; CHECK(!sigemptyset(&blocked) && !sigaddset(&blocked,SIGTERM) && !sigprocmask(SIG_BLOCK,&blocked,0));
        struct timespec delay={10,0}; CHECK(!nanosleep(&delay,0)); _exit(93);
    }
    CHECK(!kill(child,SIGKILL) && waitpid(child,&status,0)==child && WIFSIGNALED(status) && WTERMSIG(status)==SIGKILL);
    CHECK(!clock_gettime(CLOCK_MONOTONIC,&after));
    CHECK((after.tv_sec-before.tv_sec)*1000000000LL+after.tv_nsec-before.tv_nsec<2000000000LL);
    child=fork(); CHECK(child>=0); if(!child) _exit(23);
    CHECK(!kill(child,0) && !kill(child,SIGUSR1));
    CHECK(waitpid(child,&status,0)==child && WIFEXITED(status) && WEXITSTATUS(status)==23);
    errno=0; CHECK(kill(child,0)==-1 && errno==ESRCH);
    child=fork(); CHECK(child>=0);
    if(!child) {
        usr1=0; sigset_t blocked,pending; CHECK(!sigemptyset(&blocked) && !sigaddset(&blocked,SIGUSR1));
        CHECK(!sigprocmask(SIG_BLOCK,&blocked,0) && put(ack) && get(gate)==1 && usr1==0);
        CHECK(!sigpending(&pending) && sigismember(&pending,SIGUSR1)==1);
        CHECK(!sigprocmask(SIG_UNBLOCK,&blocked,0) && usr1==1); _exit(27);
    }
    CHECK(get(ack)==1 && !kill(child,SIGUSR1) && put(gate));
    CHECK(waitpid(child,&status,0)==child && WIFEXITED(status) && WEXITSTATUS(status)==27 && get(ack)==1);
    CHECK(!close(ack) && !close(gate));
    puts("cross-signals: native cross-PID kill/tkill/tgkill, masked delivery, zombie probes and fatal blocked I/O cancellation OK");
    return 0;
}
