/* SPDX-License-Identifier: GPL-2.0-or-later */
#define _GNU_SOURCE
#include <pthread.h>
#include <unistd.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <termios.h>
#include <time.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/uio.h>
#define CHECK(x) do{if(!(x)){printf("M32 FAIL line=%d errno=%d: %s\n",__LINE__,errno,#x);exit(92);}}while(0)
static int master,slave;static pthread_t reader;static volatile sig_atomic_t caught;
static void sleep_ms(int n){struct timespec t={n/1000,(n%1000)*1000000L};while(nanosleep(&t,&t))CHECK(errno==EINTR);}
static long now(void){struct timespec t;CHECK(!clock_gettime(CLOCK_MONOTONIC,&t));return t.tv_sec*1000L+t.tv_nsec/1000000;}
static void mode(int min,int time){struct termios t;CHECK(!tcgetattr(slave,&t));cfmakeraw(&t);t.c_cc[VMIN]=min;t.c_cc[VTIME]=time;CHECK(!tcsetattr(slave,TCSANOW,&t));struct termios c;CHECK(!tcgetattr(slave,&c)&&c.c_cc[VMIN]==min&&c.c_cc[VTIME]==time);}
static void pair(void){master=posix_openpt(O_RDWR|O_NOCTTY);CHECK(master>=0&&!grantpt(master)&&!unlockpt(master));slave=ioctl(master,TIOCGPTPEER,O_RDWR|O_NOCTTY);CHECK(slave>=0);reader=pthread_self();}
static void handler(int sig){(void)sig;++caught;}
static void signals(int restart){struct sigaction a={.sa_handler=handler,.sa_flags=restart?SA_RESTART:0};sigemptyset(&a.sa_mask);CHECK(!sigaction(SIGUSR1,&a,0));}
static void* writer(void* p){const char* what=p;sleep_ms(!strcmp(what,"restart-fill")?240:!strcmp(what,"first-late")?350:80);
 if(!strcmp(what,"signal-empty")){CHECK(!pthread_kill(reader,SIGUSR1));return 0;}
 if(!strcmp(what,"hangup-empty")){CHECK(!close(master));master=-1;return 0;}
 if(!strcmp(what,"change")){mode(0,1);return 0;}
 if(!strcmp(what,"flags")){CHECK(!fcntl(slave,F_SETFL,fcntl(slave,F_GETFL)|O_NONBLOCK));return 0;}
 if(!strcmp(what,"canonical")){struct termios t;CHECK(!tcgetattr(slave,&t));t.c_lflag|=ICANON;CHECK(!tcsetattr(slave,TCSANOW,&t)&&write(master,"line\n",5)==5);return 0;}
 if(!strcmp(what,"pin")){int old=slave;CHECK(!close(old));int f=open("/home/m32-reused",O_RDWR|O_CREAT|O_TRUNC,0600);CHECK(f>=0);if(f!=old){CHECK(dup2(f,old)==old&&!close(f));}CHECK(write(master,"pin",3)==3);return 0;}
 CHECK(write(master,"a",1)==1);
 if(!strcmp(what,"first")||!strcmp(what,"first-late"))return 0;
 sleep_ms(!strcmp(what,"gap")?350:120);
 if(!strcmp(what,"partial-signal")||!strcmp(what,"restart")){CHECK(!pthread_kill(reader,SIGUSR1));if(!strcmp(what,"partial-signal"))return 0;sleep_ms(80);}
 if(!strcmp(what,"hangup")){CHECK(!close(master));master=-1;return 0;}
 if(!strcmp(what,"interbyte"))return 0;
 CHECK(write(master,"bc",2)==2);return 0;
}
static pthread_t start(const char* what){pthread_t t;CHECK(!pthread_create(&t,0,writer,(void*)what));return t;}
static void join(pthread_t t){CHECK(!pthread_join(t,0));}
static void basic(void){char b[16];mode(0,0);long t=now();CHECK(read(slave,b,sizeof(b))==0&&now()-t<150);CHECK(write(master,"abc",3)==3&&read(slave,b,sizeof(b))==3&&!memcmp(b,"abc",3));CHECK(!read(slave,b,0));
 mode(0,2);t=now();CHECK(read(slave,b,sizeof(b))==0&&now()-t>=150&&now()-t<2500);
 pthread_t w=start("first");t=now();CHECK(read(slave,b,sizeof(b))==1&&b[0]=='a'&&now()-t>=50&&now()-t<1500);join(w);
 mode(3,0);w=start("threshold");t=now();CHECK(read(slave,b,sizeof(b))==3&&!memcmp(b,"abc",3)&&now()-t>=170);join(w);
 mode(255,0);CHECK(write(master,"xy",2)==2&&read(slave,b,2)==2&&!memcmp(b,"xy",2));
 puts("M32 four-mode immediate/total timer/first-byte/threshold and capacity PASS");}
static void interbyte(void){char b[16];mode(4,2);pthread_t w=start("interbyte");long t=now();CHECK(read(slave,b,sizeof(b))==1&&b[0]=='a'&&now()-t>=240&&now()-t<2500);join(w);
 mode(4,2);w=start("threshold");t=now();CHECK(read(slave,b,sizeof(b))==3&&!memcmp(b,"abc",3)&&now()-t>=340&&now()-t<2500);join(w);
 mode(3,1);w=start("gap");CHECK(read(slave,b,sizeof(b))==1&&b[0]=='a');join(w);CHECK(read(slave,b,sizeof(b))==2&&!memcmp(b,"bc",2));puts("M32 interbyte timer resets, partial timeout and next read PASS");}
static void vectors(void){mode(3,0);char a=0,b[5]={0};struct iovec v[]={{&a,1},{b,0},{b,4}};pthread_t w=start("threshold");CHECK(readv(slave,v,3)==3&&a=='a'&&!memcmp(b,"bc",2));join(w);mode(0,1);CHECK(!readv(slave,v,0));long t=now();CHECK(!readv(slave,v,3)&&now()-t>=70);
 mode(2,0);CHECK(readv(slave,(void*)1,1)==-1&&errno==EFAULT);CHECK(write(master,"ok",2)==2&&read(slave,b,2)==2&&!memcmp(b,"ok",2));puts("M32 readv combined capacity, zero vectors and EFAULT PASS");}
static void nonblock(void){char b[8];mode(5,9);int f=fcntl(slave,F_GETFL);CHECK(f>=0&&!fcntl(slave,F_SETFL,f|O_NONBLOCK));long t=now();CHECK(read(slave,b,sizeof(b))==-1&&errno==EAGAIN&&now()-t<150);CHECK(write(master,"x",1)==1&&read(slave,b,sizeof(b))==1&&b[0]=='x');CHECK(!fcntl(slave,F_SETFL,f));
 struct pollfd p={slave,POLLIN,0};mode(3,0);CHECK(write(master,"a",1)==1&&poll(&p,1,30)==0);CHECK(write(master,"bc",2)==2&&poll(&p,1,500)==1&&read(slave,b,sizeof(b))==3);puts("M32 O_NONBLOCK priority and kernel poll VMIN threshold PASS");}
static void interruption(const char* name){char b[16]={0};signals(!strcmp(name,"restart"));mode(3,0);pthread_t w=start(name);long t=now();ssize_t n=read(slave,b,sizeof(b));
 if(!strcmp(name,"signal-empty"))CHECK(n==-1&&errno==EINTR);
 else if(!strcmp(name,"partial-signal"))CHECK(n==1&&b[0]=='a');
 else CHECK(n==1&&b[0]=='a'); // SA_RESTART never hides bytes already received
 CHECK(caught==1&&now()-t>=50);join(w);if(!strcmp(name,"restart"))CHECK(read(slave,b,2)==2&&!memcmp(b,"bc",2));puts("M32 signal interruption preserves partial data PASS");}
static void restart_empty(void){char b[8];signals(1);mode(3,0);pthread_t w=start("signal-empty");/* another writer satisfies the restarted read */pthread_t v=start("restart-fill");CHECK(read(slave,b,sizeof(b))==3&&!memcmp(b,"abc",3)&&caught==1);join(w);join(v);puts("M32 SA_RESTART before first byte PASS");}
static void hangup(const char* name){char b[8];mode(3,0);pthread_t w=start(name);ssize_t n=read(slave,b,sizeof(b));CHECK(!strcmp(name,"hangup-empty")?n==0:n==1&&b[0]=='a');join(w);CHECK(read(slave,b,sizeof(b))==0);puts("M32 hangup empty/partial completion PASS");}
static void change(void){mode(5,0);char b[8];pthread_t w=start("change");long t=now();CHECK(read(slave,b,sizeof(b))==0&&now()-t>=150&&now()-t<2500);join(w);puts("M32 blocked termios change wakes reader PASS");}
static void pin(void){mode(3,0);char b[8];pthread_t w=start("pin");CHECK(read(slave,b,sizeof(b))==3&&!memcmp(b,"pin",3));join(w);CHECK(read(slave,b,sizeof(b))==0);puts("M32 pending read survives descriptor close/reuse PASS");}
static void firstwait(void){mode(3,1);char b[8];pthread_t w=start("first-late");long t=now();CHECK(read(slave,b,sizeof(b))==1&&b[0]=='a'&&now()-t>=420&&now()-t<3000);join(w);puts("M32 interbyte timer waits indefinitely for first byte PASS");}
static void vector_signal(void){mode(3,0);signals(1);char a=0,b[8]={0};struct iovec v[]={{&a,1},{b,8}};pthread_t w=start("partial-signal");CHECK(readv(slave,v,2)==1&&a=='a'&&!b[0]&&caught==1);join(w);puts("M32 SA_RESTART readv partial signal scatter PASS");}
static void flags(void){mode(5,2);char b[8];pthread_t w=start("flags");CHECK(read(slave,b,sizeof(b))==-1&&errno==EAGAIN);join(w);puts("M32 O_NONBLOCK change wakes pending read PASS");}
static void canonical(void){mode(5,0);char b[8];pthread_t w=start("canonical");CHECK(read(slave,b,sizeof(b))==5&&!memcmp(b,"line\n",5));join(w);puts("M32 canonical mode change preserves N_TTY line reading PASS");}
int main(int argc,char** argv){setvbuf(stdout,0,_IONBF,0);CHECK(argc==2);pair();const char* n=argv[1];if(!strcmp(n,"basic"))basic();else if(!strcmp(n,"interbyte"))interbyte();else if(!strcmp(n,"vectors"))vectors();else if(!strcmp(n,"nonblock"))nonblock();else if(!strcmp(n,"signal-empty")||!strcmp(n,"partial-signal")||!strcmp(n,"restart"))interruption(n);else if(!strcmp(n,"restart-empty"))restart_empty();else if(!strcmp(n,"hangup")||!strcmp(n,"hangup-empty"))hangup(n);else if(!strcmp(n,"change"))change();else if(!strcmp(n,"pin"))pin();else if(!strcmp(n,"firstwait"))firstwait();else if(!strcmp(n,"vectors-signal"))vector_signal();else if(!strcmp(n,"flags"))flags();else if(!strcmp(n,"canonical"))canonical();else CHECK(0);CHECK(!close(slave));if(master>=0)CHECK(!close(master));puts("M32 READ PASS");return 0;}
