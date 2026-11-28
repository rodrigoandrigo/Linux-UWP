/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <unistd.h>
#include <stdint.h>
#include <signal.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static volatile int global_value=17;
static __thread int tls_value=73;
static volatile sig_atomic_t childSignals;
static void childSignal(int value) { if(value==SIGCHLD) ++childSignals; }
#define CHECK(x) do { if(!(x)) { printf("fork TEST FAIL line=%d pid=%ld errno=%d\n",__LINE__,(long)getpid(),errno); return 90; } } while(0)
int main(int argc, char** argv) {
    (void)argv;
    if(argc>1) {
        puts("fork: invalid SIGCHLD handler requested"); CHECK(!fflush(stdout));
        CHECK(signal(SIGCHLD,(void(*)(int))(uintptr_t)2)!=SIG_ERR);
        pid_t invalid=fork(); CHECK(invalid>=0);
        if(!invalid) _exit(0);
        CHECK(!sched_yield());
        return 92;
    }
    CHECK(signal(SIGCHLD,childSignal)!=SIG_ERR);
    volatile int stack_value=44;
    int* heap=malloc(sizeof(int)); CHECK(heap); *heap=123;
    int* mapped=mmap(0,4096,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
    CHECK(mapped!=MAP_FAILED); *mapped=321;
    int fd=open("/home/fork-shared.txt",O_CREAT|O_TRUNC|O_RDWR,0600);
    CHECK(fd>=0 && write(fd,"abcdef",6)==6 && lseek(fd,0,SEEK_SET)==0);
    CHECK(!fcntl(fd,F_SETFD,FD_CLOEXEC));
    const pid_t parent=getpid();
    pid_t child=fork(); CHECK(child>=0);
    char pair[2];
    if(!child) {
        CHECK(getpid()!=parent && getppid()==parent);
        global_value=27; stack_value=54; *heap=456; *mapped=654; tls_value=83;
        CHECK(!mkdir("/fork-child",0700) && !chdir("/fork-child"));
        CHECK(read(fd,pair,2)==2 && !memcmp(pair,"ab",2));
        int* extra=mmap(0,8192,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
        CHECK(extra!=MAP_FAILED); *extra=987;
        CHECK(!sched_yield());
        CHECK(global_value==27 && stack_value==54 && *heap==456 && *mapped==654 && tls_value==83 && *extra==987);
        CHECK(read(fd,pair,2)==2 && !memcmp(pair,"ef",2));
        errno=0;
        CHECK(execl("/bin/not-installed","not-installed",(char*)0)==-1 && errno==ENOENT && fcntl(fd,F_GETFD)==FD_CLOEXEC);
        CHECK(!munmap(mapped,4096) && !munmap(extra,8192));
        puts("fork: child CPU, stack, heap, TLS, mmap and shared file offset OK");
        CHECK(!fflush(stdout));
        _exit(23);
    }
    CHECK(read(fd,pair,2)==2 && !memcmp(pair,"cd",2));
    char cwd[128]; CHECK(getcwd(cwd,sizeof(cwd)) && !strcmp(cwd,"/home"));
    CHECK(!sched_yield());
    CHECK(global_value==17 && stack_value==44 && *heap==123 && *mapped==321 && tls_value==73);
    errno=0; CHECK(syscall(SYS_wait4,child,(void*)1,0,0)==-1 && errno==EFAULT);
    int status=0; CHECK(waitpid(child,&status,0)==child && WIFEXITED(status) && WEXITSTATUS(status)==23);
    errno=0; CHECK(waitpid(child,&status,WNOHANG)==-1 && errno==ECHILD);
    child=fork(); CHECK(child>=0);
    if(!child) _exit(7);
    CHECK(waitpid(child,heap,0)==child && WIFEXITED(*heap) && WEXITSTATUS(*heap)==7);
    child=fork(); CHECK(child>=0);
    if(!child) { for(unsigned i=0;i<4;++i) CHECK(!sched_yield()); _exit(9); }
    CHECK(waitpid(child,&status,WNOHANG)==0);
    CHECK(waitpid(child,&status,0)==child && WEXITSTATUS(status)==9);
    child=fork(); CHECK(child>=0);
    if(!child) { *(volatile int*)(uintptr_t)1=99; _exit(99); }
    CHECK(waitpid(child,&status,0)==child && WIFSIGNALED(status) && WTERMSIG(status)==SIGSEGV);
    child=fork(); CHECK(child>=0);
    if(!child) {
        const pid_t self=getpid();
        pid_t grandchild=fork(); CHECK(grandchild>=0);
        if(!grandchild) { CHECK(getppid()==self); _exit(5); }
        CHECK(waitpid(grandchild,&status,0)==grandchild && WEXITSTATUS(status)==5);
        _exit(12);
    }
    CHECK(waitpid(child,&status,0)==child && WEXITSTATUS(status)==12 && childSignals>0);
    pid_t children[7];
    for(unsigned i=0;i<7;++i) {
        children[i]=fork(); CHECK(children[i]>=0);
        if(!children[i]) { for(unsigned n=0;n<64;++n) CHECK(!sched_yield()); _exit(0); }
    }
    errno=0; CHECK(fork()==-1 && errno==EAGAIN);
    for(unsigned i=0;i<7;++i) CHECK(waitpid(children[i],&status,0)==children[i] && status==0);
    CHECK(signal(SIGCHLD,SIG_IGN)!=SIG_ERR);
    child=fork(); CHECK(child>=0); if(!child) _exit(0);
    errno=0; CHECK(waitpid(child,&status,0)==-1 && errno==ECHILD);
    struct sigaction noZombie={0}; noZombie.sa_handler=SIG_DFL; noZombie.sa_flags=SA_NOCLDWAIT;
    CHECK(!sigaction(SIGCHLD,&noZombie,0));
    child=fork(); CHECK(child>=0); if(!child) _exit(0);
    errno=0; CHECK(waitpid(child,&status,0)==-1 && errno==ECHILD);
    CHECK(signal(SIGCHLD,childSignal)!=SIG_ERR);
    puts("fork: WNOHANG, child fault, process limit and slot reuse OK");
    CHECK(!close(fd) && !munmap(mapped,4096)); free(heap);
    puts("fork: parent isolation, cwd, child status, EFAULT retry and reaping OK");
    CHECK(!fflush(stdout));
    execl("/bin/moco-terminal","moco-terminal",(char*)0);
    return 91;
}
