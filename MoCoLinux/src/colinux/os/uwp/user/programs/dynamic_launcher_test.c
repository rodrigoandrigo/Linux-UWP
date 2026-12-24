/* SPDX-License-Identifier: GPL-2.0-or-later */
#define _GNU_SOURCE
#include <unistd.h>
#include <sys/wait.h>
#include <stdio.h>
#include <stdlib.h>
#include <errno.h>
#include <fcntl.h>
#define CHECK(x) do { if(!(x)) { printf("dynamic-launch FAIL line=%d errno=%d\n",__LINE__,errno); return 91; } } while(0)
static int rejection(void) {
    char *args[]={"/home/apps/dynamic/program","M3",0}; char *env[]={"DYNAMIC=M3",0};
    int fd=open("/home/m3-rollback",O_CREAT|O_RDWR|O_CLOEXEC,0600); CHECK(fd>=0);
    errno=0; CHECK(execve(args[0],args,env)==-1 && errno==ENOEXEC);
    CHECK(fcntl(fd,F_GETFD)&FD_CLOEXEC); CHECK(close(fd)==0); return 0;
}
int main(int argc,char **argv) {
    char *args[]={"/home/apps/dynamic/program","M3",0}; char *env[]={"DYNAMIC=M3",0};
    if(argc>1 && argv[1][0]=='e') {
        int expected=atoi(argv[1]+1),fd=open("/home/m3-rollback",O_CREAT|O_RDWR|O_CLOEXEC,0600); CHECK(fd>=0);
        errno=0; CHECK(execve(args[0],args,env)==-1 && errno==expected);
        CHECK(fcntl(fd,F_GETFD)&FD_CLOEXEC); CHECK(close(fd)==0);
        puts("dynamic-launch: rejected image preserves process and CLOEXEC OK"); return 0;
    }
    for(int i=0;i<4;++i) {
        if(i==2) { CHECK(chdir("/home/apps/dynamic")==0); args[0]="./program"; }
        if(i==3) args[0]="/home/apps/dyn-fixed/program";
        pid_t child=fork(); CHECK(child>=0);
        if(!child) { execve(args[0],args,env); _Exit(92); }
        int status=0; CHECK(waitpid(child,&status,0)==child && WIFEXITED(status) && WEXITSTATUS(status)==0);
    }
    puts("dynamic-launch: three dynamic execs, fork/wait and parent continuation OK");
    puts("dynamic-launch: fixed ET_EXEC with dynamic dependencies OK");
    CHECK(chdir("/")==0);
    puts("dynamic-launch: relative executable origin OK");
    const char *profile="/home/apps/dynamic/libleaf.so.moco";
    unsigned char original[64],bad;
    int fd=open(profile,O_RDWR); CHECK(fd>=0 && read(fd,original,64)==64);
    bad=original[24]^1; CHECK(pwrite(fd,&bad,1,24)==1 && rejection()==0);
    CHECK(pwrite(fd,original+24,1,24)==1 && unlink(profile)==0 && rejection()==0 && close(fd)==0);
    fd=open(profile,O_CREAT|O_EXCL|O_WRONLY,0644); CHECK(fd>=0 && write(fd,original,64)==64 && close(fd)==0);
    puts("dynamic-launch: missing/mismatched module profiles preserve process and CLOEXEC OK"); return 0;
}
