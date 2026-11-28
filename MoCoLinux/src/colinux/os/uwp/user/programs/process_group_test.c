/* SPDX-License-Identifier: GPL-2.0-or-later */
/* SPDX-License-Identifier: GPL-2.0-or-later */
#define _GNU_SOURCE
#include <unistd.h>
#include <signal.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <sys/eventfd.h>
#include <sys/wait.h>
#define CHECK(x) do { if(!(x)) { dprintf(2,"groups FAIL line=%d pid=%ld errno=%d\n",__LINE__,(long)getpid(),errno); return 90; } } while(0)
static volatile sig_atomic_t handled;
static void handler(int n) { if(n==SIGUSR1) ++handled; }
static int put(int fd,uint64_t n) { return write(fd,&n,8)==8; }
static int take(int fd) { uint64_t n=0; return read(fd,&n,8)==8 && n==1; }
static int reap(pid_t pid,int code) { int status; pid_t got=waitpid(pid,&status,0); return got>0 && WIFEXITED(status) && WEXITSTATUS(status)==code ? got : -1; }
int main(int argc,char **argv) {
    if(argc==6) {
        CHECK(getpgrp()==atoi(argv[4]) && getsid(0)==atoi(argv[5]));
        CHECK(put(atoi(argv[2]),1) && take(atoi(argv[3]))); return 23;
    }
    pid_t self=getpid(),sid=getsid(0),group=getpgrp(); CHECK(sid==self && group==self && getpgid(0)==group);
    CHECK(setsid()==-1 && errno==EPERM); CHECK(setpgid(0,0)==-1 && errno==EPERM);
    CHECK(setpgid(0,-1)==-1 && errno==EINVAL);
    CHECK(getpgid(999999)==-1 && errno==ESRCH && getsid(-1)==-1 && errno==ESRCH);
    struct sigaction action={0}; action.sa_handler=handler; action.sa_flags=SA_RESTART; CHECK(!sigaction(SIGUSR1,&action,0));
    int gate=eventfd(0,EFD_SEMAPHORE),ready=eventfd(0,EFD_SEMAPHORE); CHECK(gate>=0 && ready>=0);
    pid_t a=fork(); CHECK(a>=0);
    if(!a) { CHECK(take(gate) && handled==1 && getpgrp()==getpid() && getsid(0)==sid); CHECK(setsid()==-1 && errno==EPERM); CHECK(setpgid(getppid(),0)==-1 && errno==ESRCH); return 17; }
    CHECK(!setpgid(a,a) && getpgid(a)==a && getsid(a)==sid);
    pid_t b=fork(); CHECK(b>=0);
    if(!b) { CHECK(take(gate) && handled==1 && getpgrp()==a && getsid(0)==sid); return 18; }
    CHECK(!setpgid(b,a) && getpgid(b)==a);
    int status; CHECK(waitpid(0,&status,WNOHANG)==-1 && errno==ECHILD);
    CHECK(kill(-a,0)==0 && kill(-1,0)==0 && !kill(-a,SIGUSR1) && handled==0 && put(gate,2));
    unsigned seen=0;
    for(int i=0;i<2;++i) {
        pid_t got=waitpid(-a,&status,0); CHECK(got==a || got==b);
        CHECK(WIFEXITED(status) && WEXITSTATUS(status)==(got==a ? 17 : 18));
        unsigned bit=got==a ? 1u : 2u; CHECK(!(seen&bit)); seen|=bit;
    }
    CHECK(seen==3);
    CHECK(kill(-a,0)==-1 && errno==ESRCH && getpgid(a)==-1 && errno==ESRCH);
    pid_t c=fork(); CHECK(c>=0);
    if(!c) {
        CHECK(setsid()==getpid() && getpgrp()==getpid() && getsid(0)==getpid());
        CHECK(setsid()==-1 && errno==EPERM && setpgid(0,0)==-1 && errno==EPERM);
        CHECK(put(ready,1) && take(gate) && handled==1); return 19;
    }
    CHECK(take(ready) && getsid(c)==c && getpgid(c)==c);
    CHECK(setpgid(c,c)==-1 && errno==EPERM && !kill(-c,SIGUSR1) && handled==0 && put(gate,1));
    CHECK(reap(-c,19)==c);
    pid_t d=fork(); CHECK(d>=0);
    if(!d) { CHECK(take(gate) && handled==1 && getpgrp()==group); return 20; }
    CHECK(!kill(0,SIGUSR1) && handled==1 && put(gate,1) && reap(0,20)==d);
    pid_t e=fork(); CHECK(e>=0);
    if(!e) {
        CHECK(take(gate)); char r[20],g[20],p[20],s[20]; snprintf(r,sizeof(r),"%d",ready); snprintf(g,sizeof(g),"%d",gate);
        snprintf(p,sizeof(p),"%ld",(long)getpid()); snprintf(s,sizeof(s),"%ld",(long)sid);
        execl(argv[0],argv[0],"--exec",r,g,p,s,(char*)0); return 91;
    }
    CHECK(!setpgid(e,e) && put(gate,1) && take(ready));
    CHECK(getpgid(e)==e && getsid(e)==sid && setpgid(e,e)==-1 && errno==EACCES);
    CHECK(put(gate,1) && reap(-e,23)==e);
    CHECK(kill(-2147483647-1,0)==-1 && errno==ESRCH);
    CHECK(!close(gate) && !close(ready));
    puts("groups: native sessions and process groups, inheritance and exec, group signals and group waitpid OK");
    return 0;
}
