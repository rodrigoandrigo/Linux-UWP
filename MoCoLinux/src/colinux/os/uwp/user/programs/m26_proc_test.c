/* SPDX-License-Identifier: GPL-2.0-or-later */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>
#define CHECK(x) do{if(!(x)){printf("M26 FAIL line=%d errno=%d: %s\n",__LINE__,errno,#x);exit(81);}}while(0)
static int file(const char* path,char* out,size_t cap){int fd=open(path,O_RDONLY);CHECK(fd>=0);int n=read(fd,out,cap-1);CHECK(n>=0);out[n]=0;CHECK(!close(fd));return n;}
struct statrow {int pid,ppid,group,session,threads;char state;unsigned long long cpu,start,bytes,rss;};
static struct statrow statrow(const char* path){char b[4096];file(path,b,sizeof b);struct statrow r={0};r.pid=atoi(b);char* p=strrchr(b,')');CHECK(p&&p[1]==' ');p+=2;r.state=*p;char* save=0;char* tok=strtok_r(p," ",&save);int field=3;while(tok){unsigned long long v=strtoull(tok,0,10);if(field==4)r.ppid=v;if(field==5)r.group=v;if(field==6)r.session=v;if(field==14||field==15)r.cpu+=v;if(field==20)r.threads=v;if(field==22)r.start=v;if(field==23)r.bytes=v;if(field==24)r.rss=v;tok=strtok_r(0," ",&save);++field;}CHECK(field>=40);return r;}
static int haspid(const char* path,int pid){DIR* d=opendir(path);CHECK(d);int found=0;struct dirent* e;while((e=readdir(d)))if(atoi(e->d_name)==pid)found=1;CHECK(!closedir(d));return found;}
static void selfcheck(void){char b[128];int n=readlink("/proc/self",b,sizeof b-1);CHECK(n>0);b[n]=0;CHECK(atoi(b)==getpid());n=readlink("/proc/thread-self",b,sizeof b-1);CHECK(n>0);b[n]=0;char expected[128];snprintf(expected,sizeof expected,"%d/task/%ld",getpid(),syscall(SYS_gettid));CHECK(!strcmp(b,expected));struct statrow r=statrow("/proc/self/stat");CHECK(r.pid==getpid()&&r.ppid==getppid()&&r.group==getpgrp()&&r.session==getsid(0));r=statrow("/proc/thread-self/stat");CHECK(r.pid==syscall(SYS_gettid));}
static int tid,gate[2];
static void* thread(void* ignored){(void)ignored;tid=syscall(SYS_gettid);CHECK(!prctl(PR_SET_NAME,"m26-worker"));selfcheck();char ready='R';CHECK(write(gate[1],&ready,1)==1);CHECK(read(gate[0],&ready,1)==1);return (void*)26;}
int main(int argc,char** argv){
 if(argc==4 && !strcmp(argv[1],"--exec")){
  selfcheck();struct statrow r=statrow("/proc/self/stat");CHECK(r.start==strtoull(argv[2],0,10)&&r.cpu>=strtoull(argv[3],0,10));
  char comm[16];CHECK(!prctl(PR_GET_NAME,comm));CHECK(!strcmp(comm,"program"));
  char args[4096];int n=file("/proc/self/cmdline",args,sizeof args);size_t at=0;for(int i=0;i<argc;++i){CHECK(!strcmp(args+at,argv[i]));at+=strlen(argv[i])+1;}CHECK(at==(size_t)n);
  argv[0][0]='X';file("/proc/self/cmdline",args,sizeof args);CHECK(args[0]=='X');
  char exe[256];int size=readlink("/proc/self/exe",exe,sizeof exe-1);CHECK(size>0);exe[size]=0;CHECK(!strcmp(exe,"/home/apps/m26-proc/program"));
  puts("M26 exec identity live argv exe PASS");return 0;
 }
 setvbuf(stdout,0,_IONBF,0);selfcheck();CHECK(haspid("/proc",getpid()));CHECK(!haspid("/proc",1));
 struct statrow first=statrow("/proc/self/stat");CHECK(first.bytes>0&&first.rss>0&&first.threads==1);char b[4096];
 CHECK(file("/proc/self/cmdline",b,sizeof b)>0);CHECK(!prctl(PR_SET_NAME,"m26-parent"));file("/proc/self/comm",b,sizeof b);CHECK(!strcmp(b,"m26-parent\n"));
 int to[2],from[2];CHECK(!pipe(to)&&!pipe(from));pid_t child=fork();CHECK(child>=0);
 if(!child){selfcheck();CHECK(!setpgid(0,0));CHECK(!prctl(PR_SET_NAME,"m26-child"));char c='R';CHECK(write(from[1],&c,1)==1);CHECK(read(to[0],&c,1)==1);_exit(37);}
 char c;CHECK(read(from[0],&c,1)==1);char path[128];snprintf(path,sizeof path,"/proc/%d/stat",child);struct statrow r=statrow(path);CHECK(r.pid==child&&r.ppid==getpid()&&r.group==child&&r.state=='S');
 CHECK(haspid("/proc",child));CHECK(!kill(child,SIGSTOP));int status;CHECK(waitpid(child,&status,WUNTRACED)==child&&WIFSTOPPED(status));r=statrow(path);CHECK(r.state=='T');
 CHECK(!kill(child,SIGCONT));CHECK(waitpid(child,&status,WCONTINUED)==child&&WIFCONTINUED(status));
 CHECK(write(to[1],"X",1)==1);usleep(40000);r=statrow(path);CHECK(r.state=='Z'&&r.bytes==0&&r.rss==0);CHECK(waitpid(child,&status,0)==child&&WIFEXITED(status)&&WEXITSTATUS(status)==37);
 errno=0;CHECK(open(path,O_RDONLY)==-1&&errno==ENOENT);CHECK(!haspid("/proc",child));
 CHECK(!close(to[0])&&!close(to[1])&&!close(from[0])&&!close(from[1]));puts("M26 fork stop continue zombie reap PASS");
 // Separate rendezvous pipes keep the cooperative thread asleep while /task is inspected.
 int ready[2];CHECK(!pipe(gate)&&!pipe(ready));
 // Parent reads the thread's byte from gate before releasing it on ready.
 // Reuse gate descriptors in the worker with the opposite endpoints.
 int parentRead=gate[0],parentWrite=ready[1];gate[0]=ready[0];
 pthread_t th;CHECK(!pthread_create(&th,0,thread,0));CHECK(read(parentRead,&c,1)==1);CHECK(tid!=getpid());
 CHECK(haspid("/proc/self/task",tid));CHECK(!haspid("/proc",tid));r=statrow("/proc/self/stat");CHECK(r.threads==2);
 snprintf(path,sizeof path,"/proc/self/task/%d/comm",tid);file(path,b,sizeof b);CHECK(!strcmp(b,"m26-worker\n"));
 CHECK(write(parentWrite,"X",1)==1);void* returned=0;CHECK(!pthread_join(th,&returned)&&returned==(void*)26);r=statrow("/proc/self/stat");CHECK(r.threads==1);CHECK(!haspid("/proc/self/task",tid));
 close(parentRead);close(parentWrite);close(gate[0]);close(gate[1]);puts("M26 pthread self thread-self task PASS");
 const struct statrow before=statrow("/proc/self/stat");for(unsigned i=0;i<250000;++i)(void)syscall(SYS_getpid);const struct statrow after=statrow("/proc/self/stat");CHECK(after.cpu>=before.cpu&&after.start==before.start);CHECK(after.cpu>before.cpu);
 child=fork();CHECK(child>=0);if(!child){r=statrow("/proc/self/stat");char start[32],cpu[32];snprintf(start,sizeof start,"%llu",r.start);snprintf(cpu,sizeof cpu,"%llu",r.cpu);execl("/home/apps/m26-proc/program","m26-exec-view","--exec",start,cpu,(char*)0);_exit(88);}CHECK(waitpid(child,&status,0)==child&&WIFEXITED(status)&&!WEXITSTATUS(status));
 errno=0;CHECK(open("/proc/self/stat",O_WRONLY)==-1&&errno==EROFS);errno=0;CHECK(unlink("/proc/self/stat")==-1&&errno==EROFS);errno=0;CHECK(open("/proc/2147483647/stat",O_RDONLY)==-1&&errno==ENOENT);
 file("/proc/moco",b,sizeof b);CHECK(strstr(b,"scope=native-cooperative-executor"));file("/proc/stat",b,sizeof b);CHECK(strstr(b,"cpu  ")&&strstr(b,"cpu0 "));
 puts("M26 CPU memory readonly namespace PASS");puts("M26 PROC PASS");return 0;
}
