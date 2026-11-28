/* SPDX-License-Identifier: GPL-2.0-or-later */
#define _GNU_SOURCE
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <sched.h>
#include <signal.h>
#include <sys/eventfd.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <sys/stat.h>
#define CHECK(x) do { if(!(x)) { int error=errno; char text[180]; int n=snprintf(text,sizeof(text),"clone-fs TEST FAIL line=%d pid=%ld errno=%d\n",__LINE__,(long)getpid(),error); write(2,text,n); return 90; } } while(0)
static int put(int fd,uint64_t value) { return write(fd,&value,8)==8; }
static uint64_t get(int fd) { uint64_t value=0; return read(fd,&value,8)==8 ? value : UINT64_MAX; }
static int cwd(const char* expected) { char actual[512]; return getcwd(actual,sizeof(actual)) && !strcmp(expected,actual); }
static int masked(const char* name,mode_t expected) {
    int fd=open(name,O_CREAT|O_EXCL|O_WRONLY,0666); CHECK(fd>=0 && !close(fd));
    struct stat info; CHECK(!stat(name,&info) && (info.st_mode&0777)==expected); return 0;
}
int main(int argc,char** argv) {
    char root[256],a[300],b[300],moved[300];
    if(argc==5) {
        snprintf(b,sizeof(b),"%s/b",argv[2]); snprintf(moved,sizeof(moved),"%s/moved",argv[2]);
        int ack=atoi(argv[3]),gate=atoi(argv[4]);
        CHECK(cwd(b) && umask(077)==017 && !chdir(moved));
        CHECK(put(ack,1) && get(gate)==1);
        puts("clone-fs: shared cwd and umask persisted through native exec and child exit OK"); return 33;
    }
    CHECK(argc==1);
    char original[512]; CHECK(getcwd(original,sizeof(original))!=0); mode_t originalMask=umask(022);
    CHECK(umask(01777)==022 && umask(022)==0777);
    CHECK(snprintf(root,sizeof(root),"%s.fs",argv[0])>0);
    snprintf(a,sizeof(a),"%s/a",root); snprintf(b,sizeof(b),"%s/b",root); snprintf(moved,sizeof(moved),"%s/moved",root);
    CHECK(!mkdir(root,0700) && !mkdir(a,0700) && !mkdir(b,0700) && !chdir(a));
    int dir=open(a,O_PATH|O_DIRECTORY),ack=eventfd(0,0),gate=eventfd(0,0); CHECK(dir>=0 && ack>=0 && gate>=0);
    pid_t child=(pid_t)syscall(SYS_clone,SIGCHLD|CLONE_FS,0,0,0,0); CHECK(child>=0);
    if(!child) {
        CHECK(!chdir(b) && umask(027)==022 && put(ack,1) && get(gate)==1 && cwd(a));
        errno=0; CHECK(chdir("/no-such-native-fs-directory")==-1 && errno==ENOENT && cwd(a));
        CHECK(put(ack,2) && get(gate)==1 && cwd(moved)); _exit(21);
    }
    CHECK(get(ack)==1 && cwd(b) && umask(027)==027 && !masked("masked.txt",0640));
    struct stat info; CHECK(!mkdir("masked-dir",0777) && !stat("masked-dir",&info) && (info.st_mode&0777)==0750);
    CHECK(!fchdir(dir) && put(gate,1) && get(ack)==2 && !rename(a,moved) && cwd(moved) && put(gate,1));
    int status; CHECK(waitpid(child,&status,0)==child && WIFEXITED(status) && WEXITSTATUS(status)==21 && cwd(moved));
    pid_t copied=fork(); CHECK(copied>=0);
    if(!copied) { CHECK(!chdir(b) && umask(077)==027 && put(ack,1)); _exit(25); }
    CHECK(get(ack)==1 && cwd(moved) && umask(027)==027);
    CHECK(waitpid(copied,&status,0)==copied && WIFEXITED(status) && WEXITSTATUS(status)==25);
    uint64_t args[11]={0}; args[0]=CLONE_FS|CLONE_FILES; args[4]=SIGCHLD;
    child=(pid_t)syscall(SYS_clone3,args,sizeof(args)); CHECK(child>=0);
    if(!child) {
        char* missing[]={"missing",0}; errno=0;
        CHECK(execv("/home/no-such-fs-program",missing)==-1 && errno==ENOENT);
        CHECK(!chdir(b) && umask(017)==027 && put(ack,1) && get(gate)==1);
        char x[20],y[20]; snprintf(x,sizeof(x),"%d",ack); snprintf(y,sizeof(y),"%d",gate);
        char* next[]={argv[0],"--exec",root,x,y,0}; execv(argv[0],next); CHECK(0);
    }
    CHECK(get(ack)==1 && cwd(b) && umask(017)==017 && put(gate,1));
    CHECK(get(ack)==1 && cwd(moved) && umask(077)==077 && !masked("exec-masked.txt",0600) && put(gate,1));
    CHECK(waitpid(child,&status,0)==child && WIFEXITED(status) && WEXITSTATUS(status)==33);
    CHECK(cwd(moved) && umask(originalMask)==077 && !chdir(original));
    CHECK(!close(dir) && !close(ack) && !close(gate));
    puts("clone-fs: shared chdir/fchdir, rename, real creation masks, private fork and combined CLONE_FILES OK"); return 0;
}
