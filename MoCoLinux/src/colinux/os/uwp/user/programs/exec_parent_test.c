/* SPDX-License-Identifier: GPL-2.0-or-later */
#define _GNU_SOURCE
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/wait.h>
static volatile int image_value=111;
static __thread int tls_value=333;
static void handler(int value) { (void)value; }
#define CHECK(x) do { if(!(x)) { printf("exec-parent TEST FAIL line=%d pid=%ld errno=%d\n",__LINE__,(long)getpid(),errno); fflush(stdout); return 90; } } while(0)
int main(int argc,char** argv) {
    CHECK(argc==2);
    volatile int stack_value=222;
    int fd=open("/home/child-exec.txt",O_CREAT|O_TRUNC|O_RDWR,0600);
    int clo=open("/home/exec-clo.txt",O_CREAT|O_TRUNC|O_RDWR|O_CLOEXEC,0600);
    CHECK(fd>=0 && clo>=0 && write(fd,"child-exec",10)==10 && lseek(fd,0,SEEK_SET)==0);
    void* rootCollision=mmap((void*)0x34080000,65536,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS|MAP_FIXED_NOREPLACE,-1,0);
    CHECK(rootCollision==(void*)0x34080000);
    errno=0; execl(argv[1],"exec-child",(char*)0);
    CHECK(errno==ENOMEM && fcntl(clo,F_GETFD)==FD_CLOEXEC && image_value==111 && stack_value==222 && tls_value==333);
    CHECK(!munmap(rootCollision,65536));
    puts("exec: failed root replacement preserved image and CLOEXEC"); CHECK(!fflush(stdout));
    pid_t child=fork(); CHECK(child>=0);
    if(!child) {
        void* collision=mmap((void*)0x34080000,65536,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS|MAP_FIXED_NOREPLACE,-1,0);
        CHECK(collision==(void*)0x34080000);
        errno=0; execl(argv[1],"exec-child",(char*)0);
        CHECK(errno==ENOMEM && fcntl(clo,F_GETFD)==FD_CLOEXEC && image_value==111 && stack_value==222 && tls_value==333);
        puts("exec: failed native allocation preserved old CPU image, TLS and CLOEXEC"); CHECK(!fflush(stdout));
        _exit(19);
    }
    int status=0; CHECK(waitpid(child,&status,0)==child && WEXITSTATUS(status)==19);
    CHECK(signal(SIGUSR1,handler)!=SIG_ERR && signal(SIGUSR2,SIG_IGN)!=SIG_ERR);
    sigset_t mask; sigemptyset(&mask); sigaddset(&mask,SIGUSR1); CHECK(!sigprocmask(SIG_BLOCK,&mask,0));
    char fdArg[16],cloArg[16],pidArg[16];
    snprintf(fdArg,sizeof(fdArg),"%d",fd); snprintf(cloArg,sizeof(cloArg),"%d",clo); snprintf(pidArg,sizeof(pidArg),"%ld",(long)getpid());
    child=fork(); CHECK(child>=0);
    if(!child) {
        CHECK(!chdir("/"));
        char* values[]={"exec-child",fdArg,cloArg,pidArg,0}; char* env[]={"EXEC_TEST=child-image","HOME=/",0};
        execve(argv[1],values,env); CHECK(0);
    }
    image_value=234; stack_value=456; tls_value=345;
    CHECK(waitpid(child,&status,0)==child && WIFEXITED(status) && WEXITSTATUS(status)==23);
    void* reclaimed=mmap((void*)0x34080000,65536,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS|MAP_FIXED_NOREPLACE,-1,0);
    CHECK(reclaimed==(void*)0x34080000 && !*(unsigned char*)reclaimed && !munmap(reclaimed,65536));
    CHECK(image_value==234 && stack_value==456 && tls_value==345 && fcntl(clo,F_GETFD)==FD_CLOEXEC);
    char cwd[128],data[11]; CHECK(getcwd(cwd,sizeof(cwd)) && !strcmp(cwd,"/home"));
    CHECK(lseek(fd,0,SEEK_SET)==0 && read(fd,data,sizeof(data))==11 && !memcmp(data,"child-exec!",11));
    CHECK(!close(fd) && !close(clo));
    puts("exec: child replacement and parent continuation, descriptors and cwd OK"); CHECK(!fflush(stdout));
    return 0;
}
