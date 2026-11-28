/* SPDX-License-Identifier: GPL-2.0-or-later */
#define _GNU_SOURCE
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <sched.h>
static volatile unsigned char large_bss[1024*1024];
static __thread int tls_value=222;
#define CHECK(x) do { if(!(x)) { printf("exec-child TEST FAIL line=%d pid=%ld errno=%d\n",__LINE__,(long)getpid(),errno); fflush(stdout); return 91; } } while(0)
int main(int argc,char** argv) {
    CHECK(argc==4 && getenv("EXEC_TEST") && !strcmp(getenv("EXEC_TEST"),"child-image"));
    CHECK(getppid()==atoi(argv[3]) && getpid()!=getppid() && tls_value==222);
    CHECK(!large_bss[0] && !large_bss[sizeof(large_bss)-1]); large_bss[sizeof(large_bss)-1]=77;
    const int fd=atoi(argv[1]),clo=atoi(argv[2]); char text[10],cwd[128];
    errno=0; CHECK(fcntl(clo,F_GETFD)==-1 && errno==EBADF);
    CHECK(read(fd,text,sizeof(text))==10 && !memcmp(text,"child-exec",10) && write(fd,"!",1)==1);
    CHECK(getcwd(cwd,sizeof(cwd)) && !strcmp(cwd,"/"));
    struct sigaction action; sigset_t mask;
    CHECK(!sigaction(SIGUSR1,0,&action) && action.sa_handler==SIG_DFL);
    CHECK(!sigaction(SIGUSR2,0,&action) && action.sa_handler==SIG_IGN);
    CHECK(!sigprocmask(SIG_SETMASK,0,&mask) && sigismember(&mask,SIGUSR1));
    CHECK(!sched_yield() && tls_value==222 && large_bss[sizeof(large_bss)-1]==77);
    puts("exec: new ELF, argv/env, TLS, BSS, signals and inherited file OK"); CHECK(!fflush(stdout));
    return 23;
}
