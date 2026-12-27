#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#define CHECK(x) do{if(!(x)){printf("FAIL m25-exec line=%d errno=%d\n",__LINE__,errno);return 1;}}while(0)
static int save(const char *path,const char *text,mode_t mode){int fd=open(path,O_CREAT|O_TRUNC|O_WRONLY,mode);if(fd<0)return -1;size_t bytes=strlen(text);int result=write(fd,text,bytes)==(ssize_t)bytes?fchmod(fd,mode):-1;close(fd);return result;}
static int invoke(const char *path,int expected){pid_t child=fork();if(child<0)return 0;if(!child){execl(path,"ignored-original-argv-zero","argument",NULL);_exit(errno==expected && expected?0:90);}int status=0;return waitpid(child,&status,0)==child && WIFEXITED(status) && !WEXITSTATUS(status);}
int main(void){setvbuf(stdout,NULL,_IONBF,0);CHECK(!save("/home/m25-script","#!/bin/sh\ntest \"$0\" = /home/m25-script && test \"$1\" = argument || exit 41\necho m25-exec-direct-shebang-ok\n",0755));CHECK(invoke("/home/m25-script",0));
 CHECK(!save("/home/m25-optional","#!/bin/busybox sh\ntest \"$1\" = argument || exit 42\necho m25-exec-optional-argument-ok\n",0755));CHECK(invoke("/home/m25-optional",0));
 CHECK(!save("/home/m25-inner","#!/bin/sh\ntest \"$1\" = /home/m25-nested && test \"$2\" = argument || exit 43\necho m25-exec-nested-arguments-ok\n",0755));
 CHECK(!save("/home/m25-nested","#!/home/m25-inner\n",0755));CHECK(invoke("/home/m25-nested",0));
 CHECK(!save("/home/m25-loop","#!/home/m25-loop\n",0755));CHECK(invoke("/home/m25-loop",ELOOP));
 CHECK(!save("/home/m25-missing","#!/bin/no-such-interpreter\n",0755));CHECK(invoke("/home/m25-missing",ENOENT));
 CHECK(!save("/home/m25-permission","#!/bin/sh\nexit 0\n",0644));CHECK(invoke("/home/m25-permission",EACCES));
 CHECK(!save("/home/m25-text","echo unprofiled\n",0755));CHECK(invoke("/home/m25-text",ENOEXEC));
 char longline[300];memset(longline,'x',sizeof longline);longline[0]='#';longline[1]='!';longline[2]='/';longline[sizeof longline-1]=0;CHECK(!save("/home/m25-long",longline,0755));CHECK(invoke("/home/m25-long",ENOEXEC));
 char *args[34];args[0]="discard";for(int i=1;i<32;i++)args[i]="arg";args[32]=NULL;execv("/home/m25-script",args);CHECK(errno==E2BIG);puts("m25-exec: script recursion/missing/permission/format/length/E2BIG rejection preserves caller OK");
 pid_t child=fork();CHECK(child>=0);if(!child){execl("/bin/echo","echo","m25-exec-profiled-alias-ok",NULL);_exit(91);}int status=0;CHECK(waitpid(child,&status,0)==child && WIFEXITED(status) && !WEXITSTATUS(status));puts("M25 EXEC PASS");return 0;}
