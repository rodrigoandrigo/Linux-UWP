/* SPDX-License-Identifier: GPL-2.0-or-later */
#define _GNU_SOURCE
#include <sys/socket.h>
#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <sys/mman.h>
#include <sys/uio.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <poll.h>
#include <signal.h>
#include <pthread.h>
#include <sched.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <time.h>
#define CHECK(x) do{if(!(x)){printf("network FAIL line=%d: %s errno=%d\n",__LINE__,#x,errno);fflush(stdout);_Exit(90);}}while(0)
static socklen_t endpoint(struct sockaddr_storage *out,int family,int port) {
 memset(out,0,sizeof *out);
 if(family==AF_INET){struct sockaddr_in *a=(void*)out;a->sin_family=family;a->sin_port=htons((uint16_t)port);CHECK(inet_pton(family,"127.0.0.1",&a->sin_addr)==1);return sizeof *a;}
 struct sockaddr_in6 *a=(void*)out;a->sin6_family=family;a->sin6_port=htons((uint16_t)port);CHECK(inet_pton(family,"::1",&a->sin6_addr)==1);return sizeof *a;
}
static void receive_exact(int fd,void *data,size_t bytes) {size_t at=0;while(at<bytes){ssize_t n=recv(fd,(char*)data+at,bytes-at,0);CHECK(n>0);at+=(size_t)n;}}
static void timeout(int fd,int option,long usec){struct timeval t={usec/1000000,usec%1000000};CHECK(setsockopt(fd,SOL_SOCKET,option,&t,sizeof t)==0);}
static long milliseconds(void){struct timespec t;CHECK(clock_gettime(CLOCK_MONOTONIC,&t)==0);return t.tv_sec*1000+t.tv_nsec/1000000;}
static void tcp(int family,int port) {
 struct sockaddr_storage server,local,peer;socklen_t length=endpoint(&server,family,port);
 int fd=socket(family,SOCK_STREAM|SOCK_NONBLOCK|SOCK_CLOEXEC,0);CHECK(fd>=0);
 int value=0;socklen_t n=sizeof value;CHECK(getsockopt(fd,SOL_SOCKET,SO_DOMAIN,&value,&n)==0 && value==family);
 CHECK(fcntl(fd,F_GETFD)==FD_CLOEXEC && (fcntl(fd,F_GETFL)&O_NONBLOCK));
 int ep=epoll_create1(EPOLL_CLOEXEC);CHECK(ep>=0);struct epoll_event event={.events=EPOLLOUT|EPOLLET|EPOLLONESHOT,.data.u64=101};CHECK(epoll_ctl(ep,EPOLL_CTL_ADD,fd,&event)==0);
 int connected=connect(fd,(void*)&server,length);CHECK(connected==0 || (connected==-1 && errno==EINPROGRESS));
 CHECK(epoll_wait(ep,&event,1,3000)==1 && event.data.u64==101 && (event.events&EPOLLOUT));n=sizeof value;CHECK(getsockopt(fd,SOL_SOCKET,SO_ERROR,&value,&n)==0 && !value);
 CHECK(epoll_wait(ep,&event,1,0)==0);CHECK(fcntl(fd,F_SETFL,fcntl(fd,F_GETFL)&~O_NONBLOCK)==0);
 n=sizeof local;CHECK(getsockname(fd,(void*)&local,&n)==0 && local.ss_family==family);n=sizeof peer;CHECK(getpeername(fd,(void*)&peer,&n)==0 && peer.ss_family==family);
 value=1;CHECK(setsockopt(fd,IPPROTO_TCP,TCP_NODELAY,&value,sizeof value)==0);
 struct iovec vec[2]={{"hello",5},{"-tcp\n",5}};CHECK(writev(fd,vec,2)==10);
 event.events=EPOLLIN|EPOLLET|EPOLLONESHOT;event.data.u64=102;CHECK(epoll_ctl(ep,EPOLL_CTL_MOD,fd,&event)==0);
 CHECK(epoll_wait(ep,&event,1,3000)==1 && event.data.u64==102 && (event.events&EPOLLIN));CHECK(epoll_wait(ep,&event,1,0)==0);
 char bytes[512]={0};CHECK(recv(fd,bytes,5,MSG_PEEK)==5 && !memcmp(bytes,"hello",5));
 void *bad=mmap(0,4096,PROT_NONE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);CHECK(bad!=MAP_FAILED);errno=0;CHECK(recv(fd,bad,10,0)==-1 && errno==EFAULT);
 struct iovec readvec[2]={{bytes,3},{bytes+3,7}};ssize_t got=readv(fd,readvec,2);CHECK(got>0 && got<=10);receive_exact(fd,bytes+got,(size_t)(10-got));CHECK(!memcmp(bytes,"hello-tcp\n",10));
 timeout(fd,SO_RCVTIMEO,80000);long start=milliseconds();errno=0;CHECK(recv(fd,bytes,1,0)==-1 && errno==EAGAIN);CHECK(milliseconds()-start>=40 && milliseconds()-start<2000);timeout(fd,SO_RCVTIMEO,3000000);
 int pipefd[2];CHECK(pipe(pipefd)==0);pid_t child=fork();CHECK(child>=0);
 if(!child){CHECK(close(fd)==0 && write(pipefd[1],"r",1)==1);_Exit(0);}
 CHECK(send(fd,"delay\n",6,MSG_NOSIGNAL)==6);receive_exact(fd,bytes,6);CHECK(!memcmp(bytes,"delay\n",6));char ready;CHECK(read(pipefd[0],&ready,1)==1 && ready=='r');int status;CHECK(waitpid(child,&status,0)==child && !status);CHECK(close(pipefd[0])==0 && close(pipefd[1])==0);
 int duplicate=dup(fd);CHECK(duplicate>=0 && close(fd)==0);CHECK(write(duplicate,"dup\n",4)==4);receive_exact(duplicate,bytes,4);CHECK(!memcmp(bytes,"dup\n",4));
 sigset_t signals;sigemptyset(&signals);sigaddset(&signals,SIGPIPE);CHECK(sigprocmask(SIG_BLOCK,&signals,0)==0);
 CHECK(shutdown(duplicate,SHUT_WR)==0);errno=0;CHECK(send(duplicate,"x",1,MSG_NOSIGNAL)==-1 && errno==EPIPE);
 sigset_t pending;CHECK(sigpending(&pending)==0 && !sigismember(&pending,SIGPIPE));errno=0;CHECK(write(duplicate,"x",1)==-1 && errno==EPIPE);CHECK(sigpending(&pending)==0 && sigismember(&pending,SIGPIPE));
 CHECK(recv(duplicate,bytes,1,0)==0);
 CHECK(close(duplicate)==0 && close(ep)==0 && munmap(bad,4096)==0);
 fd=socket(family,SOCK_STREAM,0);CHECK(fd>=0 && connect(fd,(void*)&server,length)==0 && shutdown(fd,SHUT_RD)==0 && recv(fd,bytes,1,0)==0 && close(fd)==0);
 printf("network: TCP IPv%d connect, epoll ET/ONESHOT, peek, readv/writev, EFAULT rollback, timeout, fork progress, dup, shutdown and EOF OK\n",family==AF_INET?4:6);
}
static void udp(int family,int port) {
 struct sockaddr_storage server,from;socklen_t length=endpoint(&server,family,port),n=sizeof from;
 int fd=socket(family,SOCK_DGRAM|SOCK_CLOEXEC,IPPROTO_UDP);CHECK(fd>=0);timeout(fd,SO_RCVTIMEO,3000000);
 unsigned char sent[256],received[256];for(unsigned i=0;i<sizeof sent;++i)sent[i]=(unsigned char)i;
 CHECK(sendto(fd,sent,sizeof sent,MSG_NOSIGNAL,(void*)&server,length)==sizeof sent);
 struct pollfd pollfd={fd,POLLIN,0};CHECK(poll(&pollfd,1,3000)==1 && (pollfd.revents&POLLIN));
 int available=0;CHECK(ioctl(fd,FIONREAD,&available)==0 && available==256);
 CHECK(recvfrom(fd,received,16,MSG_PEEK,(void*)&from,&n)==16 && !memcmp(sent,received,16));
 struct iovec vec[2]={{received,13},{received+13,19}};struct msghdr message={.msg_name=&from,.msg_namelen=sizeof from,.msg_iov=vec,.msg_iovlen=2};
 CHECK(recvmsg(fd,&message,MSG_TRUNC)==256 && (message.msg_flags&MSG_TRUNC) && from.ss_family==family && !memcmp(sent,received,32));
 CHECK(sendto(fd,"",0,0,(void*)&server,length)==0 && recvfrom(fd,received,sizeof received,0,0,0)==0);
 CHECK(connect(fd,(void*)&server,length)==0 && write(fd,"udp",3)==3 && read(fd,received,3)==3 && !memcmp(received,"udp",3));
 CHECK(close(fd)==0);printf("network: UDP IPv%d datagrams, sender, poll, FIONREAD, peek, recvmsg truncation, zero datagram and connected read/write OK\n",family==AF_INET?4:6);
}
static void server(int family) {
 struct sockaddr_storage address;socklen_t length=endpoint(&address,family,0);int listener=socket(family,SOCK_STREAM|SOCK_CLOEXEC,0);CHECK(listener>=0);
 CHECK(bind(listener,(void*)&address,length)==0 && listen(listener,4)==0);length=sizeof address;CHECK(getsockname(listener,(void*)&address,&length)==0);
 pid_t child=fork();CHECK(child>=0);if(!child){int fd=socket(family,SOCK_STREAM,0);CHECK(fd>=0 && connect(fd,(void*)&address,length)==0 && write(fd,"client",6)==6);char data[6];receive_exact(fd,data,6);CHECK(!memcmp(data,"server",6) && close(fd)==0);_Exit(0);}
 struct sockaddr_storage remote;socklen_t n=sizeof remote;int fd=accept4(listener,(void*)&remote,&n,SOCK_CLOEXEC);CHECK(fd>=0 && remote.ss_family==family && fcntl(fd,F_GETFD)==FD_CLOEXEC);
 char data[6];receive_exact(fd,data,6);CHECK(!memcmp(data,"client",6) && write(fd,"server",6)==6);CHECK(close(fd)==0 && close(listener)==0);int status;CHECK(waitpid(child,&status,0)==child && !status);
 printf("network: TCP IPv%d bind/listen, cooperative accept4, peer address and child client OK\n",family==AF_INET?4:6);
}
static size_t query(unsigned char *q,unsigned type) {
 const unsigned char header[]={0x5a,0x31,1,0,0,1,0,0,0,0,0,0,9,'l','o','c','a','l','h','o','s','t',0,0,0,0,1};
 memcpy(q,header,sizeof header);q[sizeof header-3]=(unsigned char)type;return sizeof header;
}
static void dns(int stream) {
 int fd=socket(AF_INET,stream?SOCK_STREAM:SOCK_DGRAM,0);CHECK(fd>=0);timeout(fd,SO_RCVTIMEO,5000000);
 struct sockaddr_in address={.sin_family=AF_INET,.sin_port=htons(53)};CHECK(inet_pton(AF_INET,"127.0.0.53",&address.sin_addr)==1);
 if(stream)CHECK(connect(fd,(void*)&address,sizeof address)==0);
 for(unsigned type=1;type<=28;type+=27){unsigned char q[512],reply[4096];size_t size=query(q,type);
  if(stream){unsigned char prefix[2]={0,(unsigned char)size};struct iovec vec[2]={{prefix,2},{q,size}};CHECK(writev(fd,vec,2)==(ssize_t)(size+2));receive_exact(fd,prefix,2);size_t count=(size_t)prefix[0]*256+prefix[1];CHECK(count<=sizeof reply);receive_exact(fd,reply,count);CHECK(count>size);}
  else {CHECK(sendto(fd,q,size,0,(void*)&address,sizeof address)==(ssize_t)size);struct sockaddr_in from;socklen_t n=sizeof from;ssize_t count=recvfrom(fd,reply,sizeof reply,0,(void*)&from,&n);CHECK(count>(ssize_t)size && from.sin_addr.s_addr==address.sin_addr.s_addr && from.sin_port==address.sin_port);}
  CHECK(reply[0]==0x5a && reply[1]==0x31 && (reply[2]&0x80) && !(reply[3]&15) && (reply[6] || reply[7]));
 }
 CHECK(close(fd)==0);printf("network: DNS %s bridge, real Windows resolver A/AAAA, message IDs and source address OK\n",stream?"TCP":"UDP");
}
static void resolve(void) {
 struct addrinfo hints={.ai_family=AF_UNSPEC,.ai_socktype=SOCK_STREAM},*list=0;
 int result=getaddrinfo("example.com","80",&hints,&list);CHECK(result==0 && list);unsigned ipv4=0,ipv6=0;
 for(struct addrinfo *p=list;p;p=p->ai_next){if(p->ai_family==AF_INET)++ipv4;if(p->ai_family==AF_INET6)++ipv6;}
 CHECK(ipv4 && ipv6);freeaddrinfo(list);printf("network: musl getaddrinfo external DNS example.com A=%u AAAA=%u OK\n",ipv4,ipv6);
 list=0;result=getaddrinfo("moco-no-such-host-83914.invalid","80",&hints,&list);CHECK(result==EAI_NONAME && !list);
 puts("network: musl DNS NXDOMAIN propagation OK");
}
static int external(int family) {
 struct addrinfo hints={.ai_family=family,.ai_socktype=SOCK_STREAM},*list=0;int result=getaddrinfo("example.com","80",&hints,&list);CHECK(result==0 && list);
 int fd=-1,error=0;
 for(struct addrinfo *p=list;p;p=p->ai_next){fd=socket(family,SOCK_STREAM|SOCK_CLOEXEC,0);CHECK(fd>=0);timeout(fd,SO_SNDTIMEO,3000000);timeout(fd,SO_RCVTIMEO,3000000);if(connect(fd,p->ai_addr,p->ai_addrlen)==0)break;error=errno;CHECK(close(fd)==0);fd=-1;}
 freeaddrinfo(list);if(fd<0){printf("network: external IPv%d unavailable errno=%d\n",family==AF_INET?4:6,error);return 4;}
 const char request[]="HEAD / HTTP/1.0\r\nHost: example.com\r\nConnection: close\r\n\r\n";CHECK(send(fd,request,sizeof request-1,MSG_NOSIGNAL)==sizeof request-1);char reply[128]={0};ssize_t n=recv(fd,reply,sizeof reply-1,0);
 if(n<5){error=errno;close(fd);printf("network: external IPv%d HTTP unavailable errno=%d\n",family==AF_INET?4:6,error);return 4;}
 CHECK(!memcmp(reply,"HTTP/",5) && close(fd)==0);printf("network: external IPv%d DNS, TCP and HTTP HEAD example.com OK\n",family==AF_INET?4:6);return 0;
}
static void errors(int port) {
 errno=0;CHECK(socket(AF_INET,SOCK_STREAM,IPPROTO_UDP)==-1 && errno==EPROTONOSUPPORT);
 int fd=socket(AF_INET,SOCK_STREAM|SOCK_NONBLOCK,0);CHECK(fd>=0);
 void *bad=mmap(0,4096,PROT_NONE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);CHECK(bad!=MAP_FAILED);
 errno=0;CHECK(connect(fd,bad,16)==-1 && errno==EFAULT);struct sockaddr_storage address;socklen_t n=endpoint(&address,AF_INET,0);
 errno=0;CHECK(connect(fd,(void*)&address,4)==-1 && errno==EINVAL);
 errno=0;CHECK(setsockopt(fd,SOL_SOCKET,SO_RCVTIMEO,bad,16)==-1 && errno==EFAULT);
 int listener=socket(AF_INET,SOCK_STREAM,0);CHECK(listener>=0 && bind(listener,(void*)&address,n)==0);n=sizeof address;CHECK(getsockname(listener,(void*)&address,&n)==0 && close(listener)==0);
 int result=connect(fd,(void*)&address,n);CHECK(result==0 || (result==-1 && errno==EINPROGRESS));struct pollfd p={fd,POLLOUT,0};CHECK(poll(&p,1,3000)==1);
 int error=0;socklen_t size=4;errno=0;CHECK(getsockopt(fd,SOL_SOCKET,SO_ERROR,bad,&size)==-1 && errno==EFAULT);size=4;CHECK(getsockopt(fd,SOL_SOCKET,SO_ERROR,&error,&size)==0 && error==ECONNREFUSED);size=4;CHECK(getsockopt(fd,SOL_SOCKET,SO_ERROR,&error,&size)==0 && error==0);CHECK(close(fd)==0);
 fd=socket(AF_INET,SOCK_DGRAM,0);CHECK(fd>=0);n=endpoint(&address,AF_INET,port);
 int ep=epoll_create1(0),counter=eventfd(1,EFD_NONBLOCK|EFD_CLOEXEC);CHECK(ep>=0 && counter>=0);
 struct epoll_event event={.events=EPOLLIN,.data.u64=201};CHECK(epoll_ctl(ep,EPOLL_CTL_ADD,fd,&event)==0);event.data.u64=202;CHECK(epoll_ctl(ep,EPOLL_CTL_ADD,counter,&event)==0);
 CHECK(sendto(fd,"mixed",5,0,(void*)&address,n)==5);struct pollfd r={fd,POLLIN,0};CHECK(poll(&r,1,3000)==1);
 unsigned observed=0;for(int i=0;i<4 && observed!=3;++i){CHECK(epoll_wait(ep,&event,1,3000)==1);if(event.data.u64==201){char bytes[5];CHECK(recv(fd,bytes,5,0)==5 && !memcmp(bytes,"mixed",5));observed|=1;}else {uint64_t value;CHECK(event.data.u64==202 && read(counter,&value,8)==8 && value==1);observed|=2;}}
 CHECK(observed==3 && close(counter)==0 && close(ep)==0 && close(fd)==0 && munmap(bad,4096)==0);
 puts("network: argument validation, refused connect/SO_ERROR, EFAULT rollback and mixed native/network epoll fairness OK");
}
static void inherit(const char *self,int family,int port) {
 struct sockaddr_storage address;socklen_t n=endpoint(&address,family,port);int fd=socket(family,SOCK_STREAM,0);CHECK(fd>=0 && connect(fd,(void*)&address,n)==0);
 int duplicate=dup(fd);CHECK(duplicate>=0 && close(fd)==0);int cloexec=socket(family,SOCK_DGRAM|SOCK_CLOEXEC,0);CHECK(cloexec>=0);
 char keep[24],closed[24];snprintf(keep,sizeof keep,"%d",duplicate);snprintf(closed,sizeof closed,"%d",cloexec);
 execl(self,self,"after-exec",keep,closed,(char*)0);CHECK(0);
}
static void after_exec(int fd,int closed) {
 errno=0;CHECK(fcntl(closed,F_GETFD)==-1 && errno==EBADF);CHECK(write(fd,"exec\n",5)==5);char bytes[5];receive_exact(fd,bytes,5);CHECK(!memcmp(bytes,"exec\n",5) && close(fd)==0);
 puts("network: connected socket survives dup/native exec and socket CLOEXEC closes only its description OK");
}
static volatile sig_atomic_t delivered;
static void handler(int signal){if(signal==SIGUSR1)++delivered;}
static void interrupted(int port) {
 struct sockaddr_storage address;socklen_t n=endpoint(&address,AF_INET,port);int fd=socket(AF_INET,SOCK_STREAM,0);CHECK(fd>=0 && connect(fd,(void*)&address,n)==0);
 struct sigaction action={0};action.sa_handler=handler;CHECK(sigaction(SIGUSR1,&action,0)==0);
 pid_t child=fork();CHECK(child>=0);if(!child){usleep(30000);CHECK(kill(getppid(),SIGUSR1)==0);_Exit(0);}
 char bytes[16];errno=0;CHECK(recv(fd,bytes,sizeof bytes,0)==-1 && errno==EINTR && delivered==1);int status;CHECK(waitpid(child,&status,0)==child && !status);
 action.sa_flags=SA_RESTART;CHECK(sigaction(SIGUSR1,&action,0)==0);child=fork();CHECK(child>=0);if(!child){usleep(30000);CHECK(kill(getppid(),SIGUSR1)==0);usleep(30000);CHECK(write(fd,"restart\n",8)==8);_Exit(0);}
 receive_exact(fd,bytes,8);CHECK(!memcmp(bytes,"restart\n",8) && delivered==2 && waitpid(child,&status,0)==child && !status && close(fd)==0);
 puts("network: blocking receive signal interruption, handler delivery, SA_RESTART and child progress OK");
}
static int pinned_fd,reader_started;
static void *pinned_reader(void *unused) {
 (void)unused;__atomic_store_n(&reader_started,1,__ATOMIC_SEQ_CST);char data[5];receive_exact(pinned_fd,data,5);CHECK(!memcmp(data,"pins\n",5));return 0;
}
static void pins(int port) {
 struct sockaddr_storage address;socklen_t length=endpoint(&address,AF_INET,port);pinned_fd=socket(AF_INET,SOCK_STREAM,0);CHECK(pinned_fd>=0 && connect(pinned_fd,(void*)&address,length)==0 && write(pinned_fd,"pins\n",5)==5);
 pthread_t thread;CHECK(pthread_create(&thread,0,pinned_reader,0)==0);while(!__atomic_load_n(&reader_started,__ATOMIC_SEQ_CST))CHECK(sched_yield()==0);
 CHECK(close(pinned_fd)==0);int replacement=socket(AF_INET,SOCK_DGRAM|SOCK_NONBLOCK,0);CHECK(replacement==pinned_fd && pthread_join(thread,0)==0);
 int type=0;socklen_t n=4;CHECK(getsockopt(replacement,SOL_SOCKET,SO_TYPE,&type,&n)==0 && type==SOCK_DGRAM && close(replacement)==0);
 puts("network: blocked TCP read retains description across shared-table close/fd reuse by another pthread OK");
}
int main(int argc,char **argv){setvbuf(stdout,0,_IONBF,0);if(argc<2)return 2;
 if(argc==4 && !strcmp(argv[1],"after-exec")){after_exec(atoi(argv[2]),atoi(argv[3]));return 0;}
 int family=argc>2 && atoi(argv[2])==6?AF_INET6:AF_INET;int port=argc>3?atoi(argv[3]):0;
 if(!strcmp(argv[1],"tcp"))tcp(family,port);else if(!strcmp(argv[1],"udp"))udp(family,port);else if(!strcmp(argv[1],"server"))server(family);else if(!strcmp(argv[1],"dns"))dns(argc>2 && !strcmp(argv[2],"tcp"));else if(!strcmp(argv[1],"resolve"))resolve();else if(!strcmp(argv[1],"external"))return external(family);else if(!strcmp(argv[1],"errors"))errors(port);else if(!strcmp(argv[1],"inherit"))inherit(argv[0],family,port);else if(!strcmp(argv[1],"interrupt"))interrupted(port);else if(!strcmp(argv[1],"pins"))pins(port);else return 2;return 0;
}
