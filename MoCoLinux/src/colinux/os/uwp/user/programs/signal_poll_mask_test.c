#include <signal.h>
#include <unistd.h>
#include <errno.h>
#include <stdio.h>
#include <stdint.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <poll.h>
#include <sched.h>
#define CHECK(x) do { if(!(x)) { dprintf(2,"maskwait FAIL line=%d mode=%d errno=%d\n",__LINE__,mode,errno); return 90; } } while(0)
static volatile sig_atomic_t count,bad;
static uint64_t empty=0; static int ep,fd; static struct epoll_event event;
static void handler(int n) {
    sigset_t mask;
    if(n!=SIGUSR1 || sigprocmask(SIG_SETMASK,0,&mask) || !sigismember(&mask,SIGUSR1) || sigismember(&mask,SIGUSR2)) bad=1;
    ++count;
}
// syscall() is variadic: its stack-passed size_t argument must be 64 bits.
static long masked(int mode,void *mask,unsigned size,int timeout,int ready) {
    struct timespec delay={timeout/1000,(timeout%1000)*1000000L}; struct pollfd p={fd,POLLIN,0};
    if(mode==0) return syscall(SYS_ppoll,ready ? &p : 0,ready ? 1 : 0,&delay,mask,(unsigned long)size);
    if(mode==1) return syscall(SYS_epoll_pwait,ep,&event,1,timeout,mask,(unsigned long)size);
    return syscall(SYS_epoll_pwait2,ep,&event,1,&delay,mask,(unsigned long)size);
}
static int original(void) { sigset_t mask; return !sigprocmask(SIG_SETMASK,0,&mask) && sigismember(&mask,SIGUSR1) && sigismember(&mask,SIGUSR2); }
int main(void) {
    int mode=-1; sigset_t blocked; sigemptyset(&blocked); sigaddset(&blocked,SIGUSR1); sigaddset(&blocked,SIGUSR2);
    struct sigaction action={0}; action.sa_handler=handler; action.sa_flags=SA_RESTART;
    CHECK(!sigaction(SIGUSR1,&action,0) && !sigprocmask(SIG_SETMASK,&blocked,0));
    fd=eventfd(0,EFD_NONBLOCK); ep=epoll_create1(0); CHECK(fd>=0 && ep>=0);
    struct epoll_event interest={.events=EPOLLIN,.data.u64=0x123456789abcdef0ULL}; CHECK(!epoll_ctl(ep,EPOLL_CTL_ADD,fd,&interest));
    for(mode=0;mode<3;++mode) {
        int before=count; CHECK(!kill(getpid(),SIGUSR1) && count==before);
        errno=0; CHECK(masked(mode,&empty,8,10000,0)==-1 && errno==EINTR && count==before+1 && !bad && original());
        pid_t parent=getpid(),child=fork(); CHECK(child>=0);
        if(!child) { if(sched_yield() || kill(parent,SIGUSR1)) _exit(92); _exit(17); }
        errno=0; CHECK(masked(mode,&empty,8,10000,0)==-1 && errno==EINTR && count==before+2 && !bad && original());
        int status; CHECK(waitpid(child,&status,0)==child && WIFEXITED(status) && WEXITSTATUS(status)==17);
        long timed=masked(mode,&empty,8,10,0); if(timed || !original()) { sigset_t m; sigprocmask(SIG_SETMASK,0,&m); dprintf(2,"timeout result=%ld mask1=%d mask2=%d count=%d\n",timed,sigismember(&m,SIGUSR1),sigismember(&m,SIGUSR2),count); } CHECK(timed==0 && original());
        uint64_t one=1,value=0; CHECK(write(fd,&one,8)==8);
        CHECK(masked(mode,&empty,8,10000,1)==1 && original());
        if(mode) CHECK(event.data.u64==interest.data.u64 && (event.events&EPOLLIN));
        CHECK(read(fd,&value,8)==8 && value==1);
        // Completion restores the original mask before signal selection:
        // ready data wins and a signal blocked by that mask stays pending.
        CHECK(!kill(getpid(),SIGUSR1) && write(fd,&one,8)==8);
        CHECK(masked(mode,&empty,8,0,1)==1 && count==before+2 && original());
        CHECK(read(fd,&value,8)==8 && value==1);
        CHECK(masked(mode,&empty,8,0,0)==0 && count==before+2 && original());
        CHECK(masked(mode,&empty,8,10000,0)==-1 && errno==EINTR && count==before+3 && !bad && original());
        CHECK(masked(mode,&empty,4,0,0)==-1 && errno==EINVAL && original());
        CHECK(masked(mode,(void*)1,8,0,0)==-1 && errno==EFAULT && original());
        CHECK(masked(mode,0,123,0,0)==0 && original());
        // A kernel-side argument error must also restore the original mask.
        if(mode) CHECK(syscall(mode==1 ? SYS_epoll_pwait : SYS_epoll_pwait2,-1,&event,1,0,&empty,8UL)==-1 && errno==EBADF && original());
        else CHECK(syscall(SYS_ppoll,(void*)1,1,0,&empty,8UL)==-1 && errno==EFAULT && original());
    }
    CHECK(count==9 && !bad && !close(ep) && !close(fd));
    puts("maskwait: ppoll epoll_pwait epoll_pwait2 pending and delayed signals, timeout, readiness, errors and mask restoration OK");
    return 0;
}
