/* SPDX-License-Identifier: GPL-2.0-or-later */
#define _GNU_SOURCE
#include <pthread.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>
#include <signal.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <errno.h>
#include <stdint.h>
#include <fcntl.h>
#include <string.h>
#include <time.h>

#define CHECK(x) do { if (!(x)) { printf("threads FAIL line=%d: %s errno=%d\n",__LINE__,#x,errno); fflush(stdout); _Exit(90); } } while(0)
static pthread_mutex_t lock=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t condition=PTHREAD_COND_INITIALIZER;
static int ready,go,total,destructors;
static __thread int tls=73;
static pthread_key_t key;
static pid_t process, tids[8];
static volatile sig_atomic_t signal_tid;
static volatile sig_atomic_t child_signals;
static int shared_fd=-1;
static int *private_page,*new_page,*heap_value,*parent_stack;
static int source_futex,destination_futex,requeue_ready;
static void handler(int signal) {
    if(signal==SIGUSR1) signal_tid=(sig_atomic_t)syscall(SYS_gettid);
    if(signal==SIGCHLD) ++child_signals;
}
static void destructor(void *value) { if(value) ++destructors; }
static void *worker(void *arg) {
    int id=(int)(intptr_t)arg;
    int local=id+100;
    CHECK(tls==73); tls=id+900; errno=100+id;
    tids[id]=(pid_t)syscall(SYS_gettid);
    CHECK(getpid()==process && tids[id]!=process);
    CHECK(pthread_setspecific(key,(void *)1)==0);
    CHECK(pthread_mutex_lock(&lock)==0);
    ++ready; CHECK(pthread_cond_broadcast(&condition)==0);
    while(!go) CHECK(pthread_cond_wait(&condition,&lock)==0);
    CHECK(local==id+100 && tls==id+900 && errno==100+id);
    *heap_value+=id+1; *parent_stack+=id+1; private_page[id]=id+10;
    if(!id) {
        shared_fd=open("/home/thread-shared-fd",O_CREAT|O_TRUNC|O_RDWR,0600);
        CHECK(shared_fd>=0 && write(shared_fd,"ab",2)==2 && chdir("/")==0);
        new_page=mmap(0,4096,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
        CHECK(new_page!=MAP_FAILED); *new_page=12345;
        CHECK(mprotect(new_page,4096,PROT_READ)==0);
    }
    for(int i=0;i<100;++i) ++total;
    CHECK(pthread_mutex_unlock(&lock)==0);
    CHECK(pthread_getspecific(key)==(void *)1);
    return (void *)(intptr_t)(id+42);
}
static void *short_worker(void *arg) { CHECK(tls==73); tls=99; return arg; }
static void *parked(void *arg) {
    CHECK(pthread_mutex_lock(&lock)==0);
    while(!go) CHECK(pthread_cond_wait(&condition,&lock)==0);
    CHECK(pthread_mutex_unlock(&lock)==0); return arg;
}
static void *survivor(void *arg) {
    (void)arg;
    CHECK(getpid()==process && syscall(SYS_gettid)!=process);
    CHECK(kill(getpid(),0)==0);
    puts("threads: initial thread exited, remaining thread completed"); fflush(stdout);
    return 0;
}
static void *group_exit(void *arg) { (void)arg; puts("threads: exit_group requested"); fflush(stdout); syscall(SYS_exit_group,29); return 0; }
static void *guard_fault(void *arg) { *(volatile int *)arg=1; return 0; }
static void *signal_group(void *arg) { (void)arg; puts("threads: process signal requested"); fflush(stdout); CHECK(kill(getpid(),SIGTERM)==0); CHECK(0); return 0; }
static void *requeue_waiter(void *arg) {
    __atomic_fetch_add(&requeue_ready,1,__ATOMIC_SEQ_CST);
    CHECK(syscall(SYS_futex,&source_futex,128,0,0,0,0)==0);
    return arg;
}
static void *pending_signal(void *arg) {
    (void)arg; __atomic_store_n(&ready,1,__ATOMIC_SEQ_CST);
    while(!__atomic_load_n(&go,__ATOMIC_SEQ_CST)) CHECK(sched_yield()==0);
    sigset_t mask; sigemptyset(&mask); sigaddset(&mask,SIGUSR1);
    CHECK(pthread_sigmask(SIG_UNBLOCK,&mask,0)==0);
    CHECK(signal_tid==syscall(SYS_gettid));
    return 0;
}
int main(int argc,char **argv) {
    process=getpid(); CHECK(syscall(SYS_gettid)==process);
    pthread_t threads[64];
    if(argc>1 && !strcmp(argv[1],"pending")) {
        struct sigaction action={0}; action.sa_handler=handler; CHECK(sigaction(SIGUSR1,&action,0)==0);
        sigset_t mask,pending; sigemptyset(&mask); sigaddset(&mask,SIGUSR1);
        CHECK(pthread_sigmask(SIG_BLOCK,&mask,0)==0);
        CHECK(pthread_create(&threads[0],0,pending_signal,0)==0);
        while(!__atomic_load_n(&ready,__ATOMIC_SEQ_CST)) CHECK(sched_yield()==0);
        CHECK(kill(getpid(),SIGUSR1)==0);
        CHECK(sigpending(&pending)==0 && sigismember(&pending,SIGUSR1));
        __atomic_store_n(&go,1,__ATOMIC_SEQ_CST);
        CHECK(pthread_join(threads[0],0)==0);
        CHECK(sigpending(&pending)==0 && !sigismember(&pending,SIGUSR1));
        CHECK(pthread_sigmask(SIG_UNBLOCK,&mask,0)==0);
        puts("threads: process pending signal consumed by the unblocking thread OK"); return 0;
    }
    if(argc>1 && !strcmp(argv[1],"leader-exit")) {
        CHECK(pthread_create(&threads[0],0,survivor,0)==0); pthread_exit(0);
    }
    if(argc>1 && !strcmp(argv[1],"exit-group")) {
        CHECK(pthread_create(&threads[0],0,group_exit,0)==0); pthread_join(threads[0],0); CHECK(0);
    }
    if(argc>1 && !strcmp(argv[1],"guard")) {
        void *guard=mmap(0,4096+256*1024,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0); CHECK(guard!=MAP_FAILED);
        CHECK(mprotect(guard,4096,PROT_NONE)==0);
        pthread_attr_t attr; CHECK(pthread_attr_init(&attr)==0);
        CHECK(pthread_attr_setstack(&attr,(char *)guard+4096,256*1024)==0);
        CHECK(pthread_create(&threads[0],&attr,guard_fault,guard)==0); pthread_join(threads[0],0); CHECK(0);
    }
    if(argc>1 && !strcmp(argv[1],"signal-group")) {
        CHECK(pthread_create(&threads[0],0,signal_group,0)==0); pthread_join(threads[0],0); CHECK(0);
    }
    CHECK(pthread_key_create(&key,destructor)==0);
    pthread_attr_t detached; CHECK(pthread_attr_init(&detached)==0);
    CHECK(pthread_attr_setdetachstate(&detached,PTHREAD_CREATE_DETACHED)==0);
    CHECK(pthread_create(&threads[0],&detached,short_worker,0)==ENOTSUP);
    CHECK(pthread_attr_destroy(&detached)==0);
    struct sigaction action={0}; action.sa_handler=handler; CHECK(sigaction(SIGUSR1,&action,0)==0);
    CHECK(sigaction(SIGCHLD,&action,0)==0);
    int local=10; parent_stack=&local;
    heap_value=malloc(sizeof(int)); CHECK(heap_value); *heap_value=20;
    private_page=mmap(0,4096,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0); CHECK(private_page!=MAP_FAILED);
    for(int i=0;i<2;++i) CHECK(pthread_create(&threads[i],0,worker,(void *)(intptr_t)i)==0);
    CHECK(pthread_detach(threads[0])==ENOTSUP);
    CHECK(pthread_mutex_lock(&lock)==0);
    while(ready!=2) CHECK(pthread_cond_wait(&condition,&lock)==0);
    CHECK(tids[0]!=tids[1]);
    pid_t forked=syscall(SYS_fork);CHECK(forked>=0);if(!forked)_exit(0);int fork_status;CHECK(waitpid(forked,&fork_status,0)==forked&&WIFEXITED(fork_status)&&!WEXITSTATUS(fork_status));CHECK(child_signals==1);child_signals=0;
    errno=0; CHECK(syscall(SYS_execve,"/missing",0,0)==-1 && errno==ENOENT);
    errno=0; CHECK(syscall(SYS_clone,0x10900,0x10000,0,0,0)==-1 && errno==EFAULT);
    errno=0; CHECK(syscall(SYS_clone,0x10000,0,0,0,0)==-1 && errno==EINVAL);
    CHECK(syscall(SYS_tgkill,process,tids[0],SIGUSR1)==0);
    CHECK(sched_yield()==0); CHECK(signal_tid==tids[0]);
    struct timespec until; CHECK(clock_gettime(CLOCK_REALTIME,&until)==0);
    until.tv_nsec+=5000000; if(until.tv_nsec>=1000000000){++until.tv_sec;until.tv_nsec-=1000000000;}
    CHECK(pthread_cond_timedwait(&condition,&lock,&until)==ETIMEDOUT);
    errno=E2BIG; go=1; CHECK(pthread_cond_broadcast(&condition)==0); CHECK(pthread_mutex_unlock(&lock)==0);
    for(int i=0;i<2;++i) { void *value=0; CHECK(pthread_join(threads[i],&value)==0 && value==(void *)(intptr_t)(i+42)); }
    CHECK(local==13 && *heap_value==23 && private_page[0]==10 && private_page[1]==11 && total==200);
    CHECK(new_page && *new_page==12345 && tls==73 && errno==E2BIG && destructors==2);
    char cwd[32],bytes[4]; CHECK(getcwd(cwd,sizeof(cwd)) && !strcmp(cwd,"/"));
    CHECK(write(shared_fd,"cd",2)==2 && lseek(shared_fd,0,SEEK_SET)==0 && read(shared_fd,bytes,4)==4 && !memcmp(bytes,"abcd",4));
    CHECK(close(shared_fd)==0 && unlink("/home/thread-shared-fd")==0 && chdir("/home")==0);
    CHECK(mprotect(new_page,4096,PROT_READ|PROT_WRITE)==0); *new_page=99;
    CHECK(munmap(new_page,4096)==0 && munmap(private_page,4096)==0); free(heap_value);
    puts("threads: shared globals, heap, parent stack, private mmap, protections, TIDs, TLS, signals, mutex, condition and timed wait OK");
    for(int i=0;i<128;++i) {
        void *value=0; CHECK(pthread_create(&threads[0],0,short_worker,(void *)(intptr_t)(i+1))==0);
        CHECK(pthread_join(threads[0],&value)==0 && value==(void *)(intptr_t)(i+1));
    }
    puts("threads: 128 create/join cycles, return values, TLS reset and slot reuse OK");
    for(int i=0;i<2;++i) CHECK(pthread_create(&threads[i],0,requeue_waiter,(void *)(intptr_t)(i+1))==0);
    while(__atomic_load_n(&requeue_ready,__ATOMIC_SEQ_CST)!=2) CHECK(sched_yield()==0);
    errno=0; CHECK(syscall(SYS_futex,&source_futex,132,0,2,&destination_futex,1)==-1 && errno==EAGAIN);
    errno=0; CHECK(syscall(SYS_futex,&source_futex,131,-1,2,&destination_futex,0)==-1 && errno==EINVAL);
    CHECK(syscall(SYS_futex,&source_futex,132,0,2,&destination_futex,0)==2);
    CHECK(syscall(SYS_futex,&source_futex,129,2,0,0,0)==0);
    CHECK(syscall(SYS_futex,&destination_futex,129,2,0,0,0)==2);
    for(int i=0;i<2;++i) CHECK(pthread_join(threads[i],0)==0);
    puts("threads: futex requeue, compare failure, invalid counts and destination wake OK");
    go=0;
    for(int i=0;i<63;++i) CHECK(pthread_create(&threads[i],0,parked,0)==0);
    CHECK(pthread_create(&threads[63],0,parked,0)==EAGAIN);
    CHECK(pthread_mutex_lock(&lock)==0); go=1; CHECK(pthread_cond_broadcast(&condition)==0); CHECK(pthread_mutex_unlock(&lock)==0);
    for(int i=0;i<63;++i) CHECK(pthread_join(threads[i],0)==0);
    CHECK(pthread_create(&threads[0],0,short_worker,0)==0 && pthread_join(threads[0],0)==0);
    puts("threads: bounded task exhaustion, failure rollback and recovery OK");
    CHECK(child_signals==0);
    pid_t child=fork(); CHECK(child>=0); if(!child) _Exit(17);
    int status=0; CHECK(waitpid(child,&status,0)==child && WIFEXITED(status) && WEXITSTATUS(status)==17 && child_signals==1);
    puts("threads: fork after last join preserves process isolation and wait OK");
    pthread_key_delete(key); return 0;
}
