#include <signal.h>
#include <unistd.h>
#include <errno.h>
#include <stdio.h>
#include <stdint.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <sched.h>
#define CHECK(x) do { if(!(x)) { dprintf(2,"suspend FAIL line=%d errno=%d\n",__LINE__,errno); return 90; } } while(0)
static volatile sig_atomic_t count, bad;
static void handler(int n) {
    sigset_t mask;
    if(sigprocmask(SIG_SETMASK,0,&mask) || !sigismember(&mask,SIGUSR1) || sigismember(&mask,SIGUSR2)) bad=1;
    if(n!=SIGUSR1) bad=1;
    ++count;
}
int main(void) {
    struct sigaction action={0}; action.sa_handler=handler; action.sa_flags=SA_RESTART;
    CHECK(!sigaction(SIGUSR1,&action,0));
    sigset_t blocked,empty,current; sigemptyset(&blocked); sigaddset(&blocked,SIGUSR1); sigaddset(&blocked,SIGUSR2); sigemptyset(&empty);
    CHECK(!sigprocmask(SIG_SETMASK,&blocked,0));
    for(int i=0;i<20;++i) {
        CHECK(!kill(getpid(),SIGUSR1) && count==i);
        errno=0; CHECK(sigsuspend(&empty)==-1 && errno==EINTR && count==i+1 && !bad);
        CHECK(!sigprocmask(SIG_SETMASK,0,&current) && sigismember(&current,SIGUSR1) && sigismember(&current,SIGUSR2));
    }
    uint64_t all=UINT64_MAX; CHECK(syscall(SYS_rt_sigsuspend,&all,4)==-1 && errno==EINVAL);
    CHECK(syscall(SYS_rt_sigsuspend,(void*)1,8)==-1 && errno==EFAULT);
    CHECK(!sigprocmask(SIG_SETMASK,0,&current) && sigismember(&current,SIGUSR1));
    pid_t parent=getpid(),child=fork(); CHECK(child>=0);
    if(!child) { if(sched_yield() || kill(parent,SIGWINCH) || sched_yield() || kill(parent,SIGUSR1)) _exit(92); _exit(17); }
    CHECK(sigsuspend(&empty)==-1 && errno==EINTR && count==21 && !bad);
    int status; CHECK(waitpid(child,&status,0)==child && WIFEXITED(status) && WEXITSTATUS(status)==17);
    CHECK(!sigprocmask(SIG_SETMASK,&empty,0));
    child=fork(); CHECK(child>=0);
    if(!child) { if(sched_yield() || kill(parent,SIGUSR1)) _exit(93); _exit(18); }
    CHECK(pause()==-1 && errno==EINTR && count==22 && !bad);
    CHECK(waitpid(child,&status,0)==child && WIFEXITED(status) && WEXITSTATUS(status)==18);
    CHECK(!sigprocmask(SIG_SETMASK,0,&current) && !sigismember(&current,SIGUSR1));
    puts("suspend: pending and cross-process delivery, atomic mask, handler mask, restoration, pause and invalid arguments OK");
    return 0;
}
