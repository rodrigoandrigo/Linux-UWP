/* SPDX-License-Identifier: GPL-2.0-or-later */
#define _GNU_SOURCE
#include <stdio.h>
#include <unistd.h>
#include <errno.h>
#include <stdint.h>
#include <signal.h>
#include <sys/syscall.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <sys/eventfd.h>
#include <time.h>
#define CHECK(x) do { if(!(x)) { dprintf(2,"futex FAIL line=%d pid=%ld errno=%d\n",__LINE__,(long)getpid(),errno); return 90; } } while(0)
static long futex(volatile uint32_t *p,int op,uint32_t value,const struct timespec *time,uint32_t bits) { return syscall(SYS_futex,p,(long)op,(unsigned long)value,time,0UL,(unsigned long)bits); }
static int put(int fd) { uint64_t one=1; return write(fd,&one,8)==8; }
static int take(int fd) { uint64_t one=0; return read(fd,&one,8)==8 && one==1; }
static int reap(pid_t child,int expected) { int status; return waitpid(child,&status,0)==child && WIFEXITED(status) && WEXITSTATUS(status)==expected; }
static int killed(pid_t child) { int status; return waitpid(child,&status,0)==child && WIFSIGNALED(status) && WTERMSIG(status)==SIGKILL; }
static volatile sig_atomic_t handled;
static void handler(int n) { if(n==SIGUSR1) ++handled; }
int main(void) {
    volatile uint32_t *word=mmap(0,4096,PROT_READ|PROT_WRITE,MAP_SHARED|MAP_ANONYMOUS,-1,0); CHECK(word!=MAP_FAILED);
    int ready=eventfd(0,EFD_SEMAPHORE),go=eventfd(0,EFD_SEMAPHORE); CHECK(ready>=0 && go>=0);
    struct timespec shortWait={0,20000000},longWait={5,0},zero={0,0},invalid={0,1000000000};
    CHECK(futex(word,0,1,0,0)==-1 && errno==EAGAIN);
    CHECK(futex((void*)((uintptr_t)word+1),1,1,0,0)==-1 && errno==EINVAL);
    CHECK(futex((void*)4,0,0,0,0)==-1 && errno==EFAULT);
    CHECK(futex((void*)4,129,1,0,0)==0); // private wake keys do not dereference the word
    CHECK(futex((void*)4,1,1,0,0)==-1 && errno==EFAULT);
    CHECK(futex(word,257,1,0,0)==-1 && errno==ENOSYS);
    CHECK(futex(word,9,0,0,0)==-1 && errno==EINVAL);
    CHECK(futex(word,0,0,&invalid,0)==-1 && errno==EINVAL);
    CHECK(futex(word,0,0,(void*)1,0)==-1 && errno==EFAULT);
    CHECK(futex(word,0,0,&zero,0)==-1 && errno==ETIMEDOUT);
    CHECK(futex(word,128,0,&zero,0)==-1 && errno==ETIMEDOUT);
    CHECK(futex(word,0,0,&shortWait,0)==-1 && errno==ETIMEDOUT);
    for(int clock=0;clock<2;++clock) {
        struct timespec until; CHECK(!clock_gettime(clock ? CLOCK_REALTIME : CLOCK_MONOTONIC,&until));
        until.tv_nsec+=10000000; if(until.tv_nsec>=1000000000) { ++until.tv_sec; until.tv_nsec-=1000000000; }
        CHECK(futex(word,9|(clock ? 256 : 0),0,&until,1)==-1 && errno==ETIMEDOUT);
    }
    CHECK(futex(word,1,1,0,0)==0);
    CHECK(!mprotect((void*)word,4096,PROT_READ) && futex(word,1,1,0,0)==0);
    CHECK(!mprotect((void*)word,4096,PROT_NONE) && futex(word,1,1,0,0)==-1 && errno==EFAULT);
    CHECK(!mprotect((void*)word,4096,PROT_READ|PROT_WRITE));
    pid_t child=fork(); CHECK(child>=0);
    if(!child) { CHECK(put(ready) && futex(word,0,0,&longWait,0)==0 && word[0]==1); word[1]=41; return 17; }
    CHECK(take(ready)); word[0]=1; CHECK(futex(word,1,1,0,0)==1 && reap(child,17) && word[1]==41); word[0]=0;
    pid_t children[2];
    for(int i=0;i<2;++i) {
        children[i]=fork(); CHECK(children[i]>=0);
        if(!children[i]) { CHECK(put(ready) && futex(word,9,0,0,1u<<i)==0); word[2+i]=1; return 18+i; }
        CHECK(take(ready));
    }
    CHECK(futex(word,10,1,0,2)==1 && reap(children[1],19) && word[3]==1 && word[2]==0);
    CHECK(futex(word,10,1,0,1)==1 && reap(children[0],18) && word[2]==1);
    // Ordinary wake is FIFO, including the legacy wake-count-zero behavior.
    for(int i=0;i<2;++i) {
        children[i]=fork(); CHECK(children[i]>=0);
        if(!children[i]) { CHECK(put(ready) && futex(word,0,0,&longWait,0)==0); return 20+i; }
        CHECK(take(ready));
    }
    CHECK(futex(word,1,0,0,0)==1 && reap(children[0],20)); CHECK(futex(word,1,1,0,0)==1 && reap(children[1],21));
    child=fork(); CHECK(child>=0);
    if(!child) { CHECK(put(ready)); futex(word,128,0,&longWait,0); return 91; }
    CHECK(take(ready) && futex(word,129,1,0,0)==0 && futex(word,1,1,0,0)==0 && !kill(child,SIGKILL) && killed(child));
    child=fork(); CHECK(child>=0);
    if(!child) { CHECK(put(ready)); futex(word,0,0,&longWait,0); return 91; }
    CHECK(take(ready)); uintptr_t address=(uintptr_t)word; CHECK(!munmap((void*)word,4096));
    word=mmap((void*)address,4096,PROT_READ|PROT_WRITE,MAP_SHARED|MAP_ANONYMOUS|MAP_FIXED_NOREPLACE,-1,0);
    CHECK((uintptr_t)word==address && futex(word,1,1,0,0)==0 && !kill(child,SIGKILL) && killed(child));
    volatile uint32_t *tid=word+4;
    child=syscall(SYS_clone,17UL|0x01000000UL|0x00200000UL,0UL,0UL,tid,0UL); CHECK(child>=0);
    if(!child) { CHECK(take(go)); return 23; }
    CHECK(*tid==(uint32_t)child && put(go) && futex(tid,0,(uint32_t)child,&longWait,0)==0 && *tid==0 && reap(child,23));
    child=syscall(SYS_clone,17UL|0x01000000UL|0x00200000UL,0UL,0UL,tid,0UL); CHECK(child>=0);
    if(!child) { CHECK(put(ready)); futex(word,0,0,0,0); return 91; }
    CHECK(take(ready)); pid_t target=child,killer=fork(); CHECK(killer>=0);
    if(!killer) { CHECK(take(go) && !kill(target,SIGKILL)); return 25; }
    CHECK(put(go) && futex(tid,0,(uint32_t)target,&longWait,0)==0 && *tid==0);
    CHECK(killed(target) && reap(killer,25));
    struct sigaction action={0}; action.sa_handler=handler;
    for(int restart=0;restart<3;++restart) {
        action.sa_flags=restart ? SA_RESTART : 0; CHECK(!sigaction(SIGUSR1,&action,0));
        pid_t parent=getpid(); child=fork(); CHECK(child>=0);
        if(!child) { CHECK(take(go) && !kill(parent,SIGUSR1)); CHECK(futex(word,1,1,0,0)==(restart==1 ? 1 : 0)); return 24; }
        CHECK(put(go)); long result=futex(word,0,0,restart==2 ? &longWait : 0,0);
        if(restart==1) CHECK(result==0); else CHECK(result==-1 && errno==EINTR);
        CHECK(handled==restart+1 && reap(child,24));
    }
    child=fork(); CHECK(child>=0);
    if(!child) { CHECK(put(ready)); futex(word,0,0,0,0); return 91; }
    CHECK(take(ready) && !kill(child,SIGKILL)); int status; CHECK(waitpid(child,&status,0)==child && WIFSIGNALED(status) && WTERMSIG(status)==SIGKILL && futex(word,1,1,0,0)==0);
    CHECK(!close(ready) && !close(go) && !munmap((void*)word,4096));
    puts("futex: shared wait/wake, FIFO and bitsets, relative and absolute clocks, private/remap isolation, clear-TID wake, signals and cancellation OK");
    return 0;
}
