/* SPDX-License-Identifier: GPL-2.0-or-later */
#define _GNU_SOURCE
#include <stdio.h>
#include <signal.h>
#include <string.h>
#include <unistd.h>
#include <sys/syscall.h>
#include <errno.h>
#include <stdlib.h>
#include <sys/mman.h>
extern char** environ;
static volatile sig_atomic_t seen, nested, failed;
static __thread int tls_value = 73;
static void* guarded;
static volatile sig_atomic_t repaired;
static void repair(int signal) {
    if(signal!=SIGSEGV || mprotect(guarded,4096,PROT_READ|PROT_WRITE)) failed=1;
    ++repaired;
}
static void second(int signal) { if(signal!=SIGUSR2 || tls_value!=73) failed=1; ++nested; }
static void first(int signal) {
    __asm__ volatile("pxor %%xmm0,%%xmm0":::"xmm0");
    sigset_t current;
    if(signal!=SIGUSR1 || tls_value!=73 || sigprocmask(SIG_SETMASK,0,&current) || !sigismember(&current,SIGUSR1)) failed=1;
    ++seen;
    if(raise(SIGUSR2)) failed=1;
}
#define CHECK(test) do { if(!(test)) { printf("signals TEST FAIL line %d: %s errno=%d\n",__LINE__,#test,errno); fflush(stdout); return 100; } } while(0)
static int registers_survive(pid_t pid) {
    unsigned long after=0, marker=0x3ff4000000000000UL;
    register long number __asm__("rax")=SYS_kill;
    __asm__ volatile("movq %[marker],%%xmm0\n\tcall moco_libc_syscall_gate\n\tmovq %%xmm0,%[after]"
        : "+a"(number), [after]"=m"(after) : "D"((long)pid), "S"((long)SIGUSR1), [marker]"r"(marker)
        : "rcx","r11","memory","xmm0");
    return number==0 && after==marker;
}
int main(int argc,char** argv) {
    CHECK(getpid()>0 && syscall(SYS_gettid)==getpid());
    if(argc==2 && !strcmp(argv[1],"--terminate")) {
        puts("signals: default termination requested"); fflush(stdout); kill(getpid(),SIGTERM); CHECK(0);
    }
    struct sigaction action={0},old={0};
    sigset_t set,current,pending;
    if(argc==2 && !strcmp(argv[1],"--after-exec")) {
        CHECK(sigaction(SIGUSR1,0,&old)==0 && old.sa_handler==SIG_DFL);
        CHECK(sigaction(SIGUSR2,0,&old)==0 && old.sa_handler==SIG_IGN);
        CHECK(sigprocmask(SIG_SETMASK,0,&current)==0 && sigismember(&current,SIGUSR1));
        CHECK(sigpending(&pending)==0 && sigismember(&pending,SIGUSR1));
        action.sa_handler=first; sigemptyset(&action.sa_mask); CHECK(sigaction(SIGUSR1,&action,0)==0);
        sigemptyset(&set); sigaddset(&set,SIGUSR1); CHECK(sigprocmask(SIG_UNBLOCK,&set,0)==0);
        CHECK(seen==1 && nested==0 && !failed);
        puts("signals: mask pending ignore and identity survive exec OK"); CHECK(fflush(stdout)==0);
        char* next[]={"/bin/moco-terminal","--from-exec",0}; execve(next[0],next,environ); CHECK(0);
    }
    action.sa_handler=second; sigemptyset(&action.sa_mask); CHECK(sigaction(SIGUSR2,&action,0)==0);
    action.sa_handler=first; CHECK(sigaction(SIGUSR1,&action,0)==0);
    CHECK(registers_survive(getpid()) && seen==1 && nested==1 && !failed); seen=0; nested=0;
    CHECK(kill(getpid(),0)==0 && kill(getpid()+1,0)==-1 && errno==ESRCH);
    sigemptyset(&set); sigaddset(&set,SIGUSR1); CHECK(sigprocmask(SIG_BLOCK,&set,0)==0);
    CHECK(kill(getpid(),SIGUSR1)==0 && kill(getpid(),SIGUSR1)==0 && seen==0);
    CHECK(sigpending(&pending)==0 && sigismember(&pending,SIGUSR1));
    CHECK(sigprocmask(SIG_UNBLOCK,&set,0)==0 && seen==1 && nested==1 && !failed);
    CHECK(sigpending(&pending)==0 && !sigismember(&pending,SIGUSR1));
    CHECK(raise(SIGUSR1)==0 && seen==2 && nested==2 && !failed);
    CHECK(sigprocmask(SIG_SETMASK,0,&current)==0 && !sigismember(&current,SIGUSR1) && !sigismember(&current,SIGUSR2));
    puts("signals: native nested handlers mask coalescing and sigreturn OK");
    guarded=mmap(0,4096,PROT_READ,MAP_PRIVATE|MAP_ANONYMOUS,-1,0); CHECK(guarded!=MAP_FAILED);
    action.sa_handler=repair; CHECK(sigaction(SIGSEGV,&action,0)==0);
    *(volatile unsigned long*)guarded=0x123456789abcdef0UL;
    CHECK(repaired==1 && !failed && *(volatile unsigned long*)guarded==0x123456789abcdef0UL);
    CHECK(munmap(guarded,4096)==0);
    puts("signals: native protection fault repaired and instruction resumed OK");
    action.sa_handler=first; action.sa_flags=SA_RESETHAND; CHECK(sigaction(SIGUSR1,&action,0)==0 && raise(SIGUSR1)==0);
    CHECK(sigaction(SIGUSR1,0,&old)==0 && old.sa_handler==SIG_DFL && seen==3 && nested==3);
    action.sa_flags=0; CHECK(sigaction(SIGUSR1,&action,0)==0);
    sigfillset(&set); CHECK(sigprocmask(SIG_BLOCK,&set,&current)==0);
    CHECK(sigprocmask(SIG_SETMASK,0,&pending)==0 && !sigismember(&pending,SIGKILL) && !sigismember(&pending,SIGSTOP));
    CHECK(sigprocmask(SIG_SETMASK,&current,0)==0);
    CHECK(raise(SIGCHLD)==0);
    errno=0; CHECK(syscall(SYS_rt_sigaction,0,0,0,8)==-1 && errno==EINVAL);
    errno=0; CHECK(syscall(SYS_rt_sigaction,SIGUSR1,(void*)1,0,8)==-1 && errno==EFAULT);
    errno=0; CHECK(syscall(SYS_rt_sigprocmask,0,0,0,16)==-1 && errno==EINVAL);
    action.sa_flags=SA_SIGINFO; errno=0; CHECK(sigaction(SIGUSR1,&action,0)==-1 && errno==EOPNOTSUPP);
    puts("signals: reset action unmaskable bits and rejected inputs OK"); CHECK(fflush(stdout)==0);
    action.sa_flags=0; action.sa_handler=SIG_IGN; CHECK(sigaction(SIGUSR2,&action,0)==0);
    sigemptyset(&set); sigaddset(&set,SIGUSR1); CHECK(sigprocmask(SIG_BLOCK,&set,0)==0 && kill(getpid(),SIGUSR1)==0);
    char* next[]={argv[0],"--after-exec",0}; execve(next[0],next,environ); CHECK(0);
}
