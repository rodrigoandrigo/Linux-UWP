/* SPDX-License-Identifier: GPL-2.0-or-later */
#define _GNU_SOURCE
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/ioctl.h>
#include <sys/uio.h>
#include <netinet/in.h>
#include <pthread.h>
#include <signal.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#define CHECK(x) do{if(!(x)){printf("M33 FAIL line=%d errno=%d: %s\n",__LINE__,errno,#x);exit(93);}}while(0)
static int rx,tx,test_family;static pthread_t reader;static volatile sig_atomic_t caught;
static void pause_ms(int n){struct timespec t={n/1000,(n%1000)*1000000L};while(nanosleep(&t,&t))CHECK(errno==EINTR);}
static long now(void){struct timespec t;CHECK(!clock_gettime(CLOCK_MONOTONIC,&t));return t.tv_sec*1000L+t.tv_nsec/1000000;}
static void pair(int family,int type){test_family=family;int f[2];if(family==AF_UNIX){CHECK(!socketpair(family,type,0,f));rx=f[0];tx=f[1];return;}
 struct sockaddr_storage a={0};socklen_t n=family==AF_INET?sizeof(struct sockaddr_in):sizeof(struct sockaddr_in6);
 if(family==AF_INET){struct sockaddr_in* p=(void*)&a;p->sin_family=family;p->sin_addr.s_addr=htonl(INADDR_LOOPBACK);}else{struct sockaddr_in6* p=(void*)&a;p->sin6_family=family;p->sin6_addr=in6addr_loopback;}
 int listener=socket(family,type,0);CHECK(listener>=0&&!bind(listener,(void*)&a,n)&&!getsockname(listener,(void*)&a,&n));
 if(type==SOCK_STREAM){CHECK(!listen(listener,4));rx=socket(family,type,0);CHECK(rx>=0&&!connect(rx,(void*)&a,n));tx=accept(listener,0,0);CHECK(tx>=0&&!close(listener));}
 else{rx=listener;tx=socket(family,type,0);CHECK(tx>=0&&!connect(tx,(void*)&a,n));struct sockaddr_storage b={0};socklen_t z=sizeof b;CHECK(!getsockname(tx,(void*)&b,&z)&&!connect(rx,(void*)&b,z));}
}
static void timeout(void){struct timeval t={0,200000};CHECK(!setsockopt(rx,SOL_SOCKET,SO_RCVTIMEO,&t,sizeof t));}
static void handler(int n){(void)n;++caught;}
static void signals(int restart){struct sigaction a={.sa_handler=handler,.sa_flags=restart?SA_RESTART:0};sigemptyset(&a.sa_mask);CHECK(!sigaction(SIGUSR1,&a,0));}
static void* writer(void* p){const char* kind=p;pause_ms(80);
 if(!strcmp(kind,"empty-signal")||!strcmp(kind,"restart")){CHECK(!pthread_kill(reader,SIGUSR1));if(!strcmp(kind,"empty-signal"))return 0;pause_ms(240);CHECK(send(tx,"abcdef",6,0)==6);return 0;}
 if(!strcmp(kind,"pins")){int old=rx;CHECK(!close(old));int f=open("/home/m33-reused",O_RDWR|O_CREAT|O_TRUNC,0600);CHECK(f>=0);if(f!=old)CHECK(dup2(f,old)==old&&!close(f));}
 CHECK(send(tx,"ab",2,0)==2);pause_ms(240);
 if(!strcmp(kind,"signal")){CHECK(!pthread_kill(reader,SIGUSR1));return 0;}
 if(!strcmp(kind,"eof")||!strcmp(kind,"peek-eof")){CHECK(!shutdown(tx,SHUT_WR));return 0;}
 if(!strcmp(kind,"timeout")||!strcmp(kind,"peek-timeout"))return 0;
 CHECK(send(tx,"cdef",4,0)==4);return 0;
}
static pthread_t start(const char* what){pthread_t t;reader=pthread_self();CHECK(!pthread_create(&t,0,writer,(void*)what));return t;}
static void join(pthread_t t){CHECK(!pthread_join(t,0));}
static ssize_t message(char* a,char* b,int flags,int control){struct iovec v[]={{a,2},{b,0},{b,4}};char ancillary[128]={0};struct sockaddr_storage from={0};struct msghdr m={.msg_name=&from,.msg_namelen=sizeof from,.msg_iov=v,.msg_iovlen=3,.msg_control=control?ancillary:0,.msg_controllen=control?sizeof ancillary:0};ssize_t n=recvmsg(rx,&m,flags);if(n>=0){CHECK(!m.msg_controllen&&!m.msg_flags);if(test_family!=AF_UNIX)CHECK(from.ss_family==test_family&&m.msg_namelen>0);}return n;}
static void receive(const char* requested){int use_message=!strcmp(requested,"recvmsg")||!strncmp(requested,"msg-",4);int address=!strncmp(requested,"addr-",5);const char* kind=address?requested+5:!strncmp(requested,"msg-",4)?requested+4:requested;char b[16]={0};int discard=!strcmp(kind,"truncate");if(discard)memset(b,0x5a,sizeof b);int peek=!strncmp(kind,"peek",4),timed=strstr(kind,"timeout")!=0;
 if(timed)timeout();if(!strcmp(kind,"empty-timeout")||!strcmp(kind,"plain-timeout")){long t=now();CHECK(recv(rx,b,6,!strcmp(kind,"plain-timeout")?0:MSG_WAITALL)==-1&&errno==EAGAIN&&now()-t>=150);return;}
 if(!strcmp(kind,"empty-signal")||!strcmp(kind,"signal")||!strcmp(kind,"restart"))signals(!strcmp(kind,"restart")||!strcmp(kind,"signal"));
 struct sockaddr_storage from={0};socklen_t from_length=sizeof from;pthread_t w=start(kind);long t=now();ssize_t n=use_message?message(b,b+2,MSG_WAITALL|(peek?MSG_PEEK:0)|(discard?MSG_TRUNC:0),1):address?recvfrom(rx,b,6,MSG_WAITALL, (void*)&from,&from_length):recv(rx,b,6,MSG_WAITALL|(peek?MSG_PEEK:0)|(discard?MSG_TRUNC:0));
 if(address&&n>0&&test_family!=AF_UNIX)CHECK(from.ss_family==test_family&&from_length>0);
 if(!strcmp(kind,"empty-signal"))CHECK(n==-1&&errno==EINTR&&caught==1);
 else if(!strcmp(kind,"signal")||!strcmp(kind,"eof")||!strcmp(kind,"peek-eof")||!strcmp(kind,"timeout")||!strcmp(kind,"peek-timeout"))CHECK(n==2&&!memcmp(b,"ab",2)&&now()-t>=150);
 else if(discard){CHECK(n==6&&now()-t>=250);for(int i=0;i<16;++i)CHECK(b[i]==0x5a);}
 else CHECK(n==6&&!memcmp(b,"abcdef",6)&&now()-t>=250);
 join(w);if(!strcmp(kind,"signal"))CHECK(caught==1);
 if(peek){int available=0;CHECK(!ioctl(rx,FIONREAD,&available)&&available>=n);char copy[16]={0};CHECK(recv(rx,copy,(size_t)n,MSG_WAITALL)==n&&!memcmp(copy,b,(size_t)n));}
 if(!strcmp(kind,"eof")||!strcmp(kind,"peek-eof"))CHECK(recv(rx,b,6,MSG_WAITALL)==0);
 if(!strcmp(kind,"pins"))CHECK(read(rx,b,sizeof b)==0);
}
static void nonblock(void){char b[8];CHECK(recv(rx,b,6,MSG_WAITALL|MSG_DONTWAIT)==-1&&errno==EAGAIN);CHECK(send(tx,"ab",2,0)==2);/* TCP delivery can lag the send */struct timeval t={1,0};CHECK(!setsockopt(rx,SOL_SOCKET,SO_RCVTIMEO,&t,sizeof t));
 CHECK(recv(rx,b,2,MSG_PEEK|MSG_WAITALL)==2);CHECK(recv(rx,b,6,MSG_DONTWAIT|MSG_WAITALL)==2&&!memcmp(b,"ab",2));int f=fcntl(rx,F_GETFL);CHECK(f>=0&&!fcntl(rx,F_SETFL,f|O_NONBLOCK));CHECK(recv(rx,b,6,MSG_WAITALL)==-1&&errno==EAGAIN);CHECK(!fcntl(rx,F_SETFL,f));}
static void datagram(void){char a[8]={0},b[8]={0};CHECK(send(tx,"ab",2,0)==2&&send(tx,"cdef",4,0)==4);timeout();CHECK(recv(rx,a,6,MSG_WAITALL)==2&&!memcmp(a,"ab",2));struct iovec v={b,sizeof b};struct msghdr m={.msg_iov=&v,.msg_iovlen=1};CHECK(recvmsg(rx,&m,MSG_WAITALL)==4&&!memcmp(b,"cdef",4));}
static void rights(void){int f=open("/home/m33-rights",O_RDWR|O_CREAT|O_TRUNC,0600);CHECK(f>=0&&write(f,"kept",4)==4);char control[CMSG_SPACE(sizeof(int))]={0};struct iovec v={(void*)"ab",2};struct msghdr m={.msg_iov=&v,.msg_iovlen=1,.msg_control=control,.msg_controllen=sizeof control};struct cmsghdr* c=CMSG_FIRSTHDR(&m);c->cmsg_level=SOL_SOCKET;c->cmsg_type=SCM_RIGHTS;c->cmsg_len=CMSG_LEN(sizeof(int));memcpy(CMSG_DATA(c),&f,sizeof f);CHECK(sendmsg(tx,&m,0)==2);char b[8]={0};v.iov_base=b;v.iov_len=6;memset(control,0,sizeof control);m.msg_controllen=sizeof control;CHECK(recvmsg(rx,&m,MSG_WAITALL|MSG_CMSG_CLOEXEC)==2&&!memcmp(b,"ab",2));c=CMSG_FIRSTHDR(&m);CHECK(c&&c->cmsg_level==SOL_SOCKET&&c->cmsg_type==SCM_RIGHTS);int received;memcpy(&received,CMSG_DATA(c),4);CHECK(fcntl(received,F_GETFD)==FD_CLOEXEC);CHECK(pread(received,b,4,0)==4&&!memcmp(b,"kept",4));CHECK(!close(received)&&!close(f));}
static void zero(void){char b[8];CHECK(!recv(rx,b,0,MSG_WAITALL));struct msghdr m={0};CHECK(!recvmsg(rx,&m,MSG_WAITALL));CHECK(recv(rx,(void*)1,6,MSG_WAITALL)==-1&&errno==EFAULT);CHECK(send(tx,"abcdef",6,0)==6&&recv(rx,b,6,MSG_WAITALL)==6&&!memcmp(b,"abcdef",6));}
int main(int argc,char** argv){setvbuf(stdout,0,_IONBF,0);CHECK(argc==3);const char* kind=argv[1];int family=atoi(argv[2]);pair(family,!strcmp(kind,"datagram")?SOCK_DGRAM:SOCK_STREAM);
 if(!strcmp(kind,"nonblock"))nonblock();else if(!strcmp(kind,"datagram"))datagram();else if(!strcmp(kind,"rights"))rights();else if(!strcmp(kind,"zero"))zero();else receive(kind);CHECK(!close(rx)&&!close(tx));printf("M33 WAITALL PASS %s family=%d\n",kind,family);return 0;}
