/* SPDX-License-Identifier: GPL-2.0-or-later */
#define _GNU_SOURCE
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <stddef.h>
#include <errno.h>
#include <time.h>
#include <fcntl.h>
#include <sys/socket.h>
#include <sys/ioctl.h>
#include <sys/un.h>
#include <sys/epoll.h>
#include <sys/wait.h>
#include <sys/syscall.h>
#define CHECK(x) do { if(!(x)) { int saved=errno; char error[200]; int size=snprintf(error,sizeof(error),"unix TEST FAIL line=%d pid=%ld errno=%d\n",__LINE__,(long)getpid(),saved); syscall(SYS_write,2,error,size); return 90; } } while(0)
int main(int argc,char** argv) {
    char buffer[64];
    if(argc==5) {
        int left=atoi(argv[2]),right=atoi(argv[3]),closed=atoi(argv[4]);
        CHECK(send(left,"exec",4,0)==4 && recv(right,buffer,sizeof(buffer),0)==4 && !memcmp(buffer,"exec",4));
        errno=0; CHECK(fcntl(closed,F_GETFD)==-1 && errno==EBADF);
        CHECK(!close(left) && !close(right));
        puts("unix: socket descriptions and CLOEXEC survived native exec OK"); return 0;
    }
    CHECK(argc==1);
    int pair[2]; CHECK(!socketpair(AF_UNIX,SOCK_STREAM|SOCK_CLOEXEC,0,pair));
    CHECK(fcntl(pair[0],F_GETFD)==FD_CLOEXEC);
    int type=0; socklen_t length=sizeof(type);
    CHECK(!getsockopt(pair[0],SOL_SOCKET,SO_TYPE,&type,&length) && type==SOCK_STREAM && length==sizeof(type));
    int bytes=32768; CHECK(!setsockopt(pair[0],SOL_SOCKET,SO_SNDBUF,&bytes,sizeof(bytes)));
    errno=0; CHECK(recv(pair[1],buffer,sizeof(buffer),MSG_DONTWAIT)==-1 && errno==EAGAIN);
    CHECK(!(fcntl(pair[1],F_GETFL)&O_NONBLOCK));
    CHECK(send(pair[0],"peek",4,0)==4 && recv(pair[1],buffer,2,MSG_PEEK)==2 && !memcmp(buffer,"pe",2));
    int queued=0; CHECK(!ioctl(pair[1],FIONREAD,&queued) && queued==4);
    CHECK(recv(pair[1],buffer,sizeof(buffer),0)==4 && !memcmp(buffer,"peek",4));
    CHECK(send(pair[0],"safe",4,0)==4);
    errno=0; CHECK(syscall(SYS_recvfrom,pair[1],(void*)1,4,0,0,0)==-1 && errno==EFAULT);
    CHECK(recv(pair[1],buffer,sizeof(buffer),0)==4 && !memcmp(buffer,"safe",4));
    int alias=dup(pair[0]); CHECK(alias>=0 && !close(pair[0]));
    CHECK(send(alias,"alias",5,0)==5 && read(pair[1],buffer,sizeof(buffer))==5);
    CHECK(!shutdown(alias,SHUT_WR) && recv(pair[1],buffer,sizeof(buffer),0)==0);
    errno=0; CHECK(send(alias,"x",1,MSG_NOSIGNAL)==-1 && errno==EPIPE);
    CHECK(!close(alias) && !close(pair[1]));
    CHECK(!socketpair(AF_UNIX,SOCK_SEQPACKET|SOCK_NONBLOCK,0,pair));
    CHECK((fcntl(pair[0],F_GETFL)&O_NONBLOCK) && (fcntl(pair[1],F_GETFL)&O_NONBLOCK));
    int nonblocking=0; CHECK(!ioctl(pair[0],FIONBIO,&nonblocking) && !(fcntl(pair[0],F_GETFL)&O_NONBLOCK));
    CHECK(send(pair[0],"packet",6,0)==6 && recv(pair[1],buffer,2,MSG_TRUNC)==6);
    errno=0; CHECK(recv(pair[1],buffer,sizeof(buffer),0)==-1 && errno==EAGAIN);
    CHECK(!close(pair[0]) && !close(pair[1]));
    CHECK(!socketpair(AF_UNIX,SOCK_STREAM,0,pair));
    bytes=4096; CHECK(!setsockopt(pair[0],SOL_SOCKET,SO_SNDBUF,&bytes,sizeof(bytes)));
    pid_t pressure=fork(); CHECK(pressure>=0);
    if(!pressure) {
        CHECK(!close(pair[0])); static char block[4096]; unsigned total=0;
        while(total<262144) {
            ssize_t received=recv(pair[1],block,sizeof(block),0); CHECK(received>0);
            for(ssize_t i=0;i<received;++i) CHECK((unsigned char)block[i]==(unsigned char)(total+(unsigned)i));
            total+=(unsigned)received;
        }
        CHECK(!close(pair[1])); _exit(0);
    }
    CHECK(!close(pair[1])); static char block[16384]; unsigned total=0;
    while(total<262144) {
        unsigned wanted=262144-total; if(wanted>sizeof(block)) wanted=sizeof(block);
        for(unsigned i=0;i<wanted;++i) block[i]=(char)(total+i);
        ssize_t sent=send(pair[0],block,wanted,MSG_NOSIGNAL); CHECK(sent>0); total+=(unsigned)sent;
    }
    int pressureStatus; CHECK(waitpid(pressure,&pressureStatus,0)==pressure && pressureStatus==0 && !close(pair[0]));
    struct sockaddr_un address={0}; address.sun_family=AF_UNIX;
    strcpy(address.sun_path,"/home/native-unix-test.sock"); unlink(address.sun_path);
    int listener=socket(AF_UNIX,SOCK_STREAM|SOCK_CLOEXEC,0); CHECK(listener>=0);
    const socklen_t addressSize=(socklen_t)(offsetof(struct sockaddr_un,sun_path)+strlen(address.sun_path)+1);
    CHECK(!bind(listener,(struct sockaddr*)&address,addressSize) && !listen(listener,4));
    struct sockaddr_un name={0}; length=sizeof(name);
    CHECK(!getsockname(listener,(struct sockaddr*)&name,&length) && name.sun_family==AF_UNIX && !strcmp(name.sun_path,address.sun_path));
    int ep=epoll_create1(EPOLL_CLOEXEC); CHECK(ep>=0);
    struct epoll_event event={.events=EPOLLIN,.data.u64=0xabcdef1234567890ULL},ready;
    CHECK(!epoll_ctl(ep,EPOLL_CTL_ADD,listener,&event));
    pid_t child=fork(); CHECK(child>=0);
    if(!child) {
        CHECK(!close(listener));
        int client=socket(AF_UNIX,SOCK_STREAM,0); CHECK(client>=0);
        CHECK(!connect(client,(struct sockaddr*)&address,addressSize));
        length=sizeof(name); CHECK(!getpeername(client,(struct sockaddr*)&name,&length) && !strcmp(name.sun_path,address.sun_path));
        CHECK(send(client,"request",7,0)==7);
        CHECK(recv(client,buffer,sizeof(buffer),0)==5 && !memcmp(buffer,"reply",5));
        CHECK(!close(client)); _exit(0);
    }
    CHECK(epoll_wait(ep,&ready,1,1000)==1 && ready.data.u64==event.data.u64);
    length=sizeof(name); errno=0;
    CHECK(syscall(SYS_accept4,listener,(void*)1,&length,SOCK_CLOEXEC)==-1 && errno==EFAULT);
    length=sizeof(name); int accepted=accept4(listener,(struct sockaddr*)&name,&length,SOCK_CLOEXEC);
    CHECK(accepted>=0 && fcntl(accepted,F_GETFD)==FD_CLOEXEC && !(fcntl(accepted,F_GETFL)&O_NONBLOCK));
    CHECK(recv(accepted,buffer,sizeof(buffer),0)==7 && !memcmp(buffer,"request",7));
    CHECK(send(accepted,"reply",5,0)==5);
    int status; CHECK(waitpid(child,&status,0)==child && status==0);
    CHECK(recv(accepted,buffer,sizeof(buffer),0)==0 && !close(accepted) && !close(ep));
    child=fork(); CHECK(child>=0);
    if(!child) {
        CHECK(!close(listener)); struct timespec delay={0,20000000}; CHECK(!nanosleep(&delay,0));
        int client=socket(AF_UNIX,SOCK_STREAM,0); CHECK(client>=0);
        CHECK(!connect(client,(struct sockaddr*)&address,addressSize) && send(client,"ok",2,0)==2 && !close(client)); _exit(0);
    }
    accepted=accept(listener,0,0); CHECK(accepted>=0 && !(fcntl(accepted,F_GETFL)&O_NONBLOCK));
    CHECK(recv(accepted,buffer,sizeof(buffer),0)==2 && !memcmp(buffer,"ok",2));
    CHECK(waitpid(child,&status,0)==child && status==0 && !close(accepted) && !close(listener));
    CHECK(!unlink(address.sun_path));
    // Abstract namespace datagrams preserve source addresses and record boundaries.
    int sender=socket(AF_UNIX,SOCK_DGRAM,0), receiver=socket(AF_UNIX,SOCK_DGRAM,0); CHECK(sender>=0 && receiver>=0);
    struct sockaddr_un source={0},destination={0}; source.sun_family=destination.sun_family=AF_UNIX;
    memcpy(source.sun_path+1,"moco-native-source",18); memcpy(destination.sun_path+1,"moco-native-dest",16);
    socklen_t sourceSize=21,destinationSize=19;
    CHECK(!bind(sender,(struct sockaddr*)&source,sourceSize) && !bind(receiver,(struct sockaddr*)&destination,destinationSize));
    CHECK(sendto(sender,"datagram",8,0,(struct sockaddr*)&destination,destinationSize)==8);
    memset(&name,0,sizeof(name)); length=sizeof(name);
    CHECK(recvfrom(receiver,buffer,sizeof(buffer),0,(struct sockaddr*)&name,&length)==8 && !memcmp(buffer,"datagram",8));
    CHECK(length==sourceSize && !memcmp(&name,&source,sourceSize));
    CHECK(!close(sender) && !close(receiver));
    puts("unix: real stream/seqpacket/datagram, fork blocking I/O, epoll, addresses, peek/truncation and shutdown OK"); CHECK(!fflush(stdout));
    CHECK(!socketpair(AF_UNIX,SOCK_STREAM,0,pair));
    int closed=socket(AF_UNIX,SOCK_STREAM|SOCK_CLOEXEC,0); CHECK(closed>=0);
    char a[20],b[20],c[20]; snprintf(a,sizeof(a),"%d",pair[0]); snprintf(b,sizeof(b),"%d",pair[1]); snprintf(c,sizeof(c),"%d",closed);
    char* args[]={argv[0],"--exec",a,b,c,0}; execv(argv[0],args); CHECK(0);
}
