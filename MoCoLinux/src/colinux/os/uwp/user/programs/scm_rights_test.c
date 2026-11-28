/* SPDX-License-Identifier: GPL-2.0-or-later */
#define _GNU_SOURCE
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/socket.h>
#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <sys/wait.h>
#include <sys/syscall.h>
#define CHECK(x) do { if(!(x)) { int error=errno; char text[180]; int n=snprintf(text,sizeof(text),"scm TEST FAIL line=%d pid=%ld errno=%d\n",__LINE__,(long)getpid(),error); write(2,text,n); return 90; } } while(0)
static ssize_t sendfds(int socket,const int* fds,unsigned count) {
    char first[]="hello",second[]="world"; struct iovec v[2]={{first,5},{second,5}};
    unsigned char control[CMSG_SPACE(4*sizeof(int))]={0};
    struct msghdr msg={0}; msg.msg_iov=v; msg.msg_iovlen=2;
    if(count) {
        msg.msg_control=control; msg.msg_controllen=CMSG_SPACE(count*sizeof(int));
        struct cmsghdr* c=CMSG_FIRSTHDR(&msg); c->cmsg_len=CMSG_LEN(count*sizeof(int)); c->cmsg_level=SOL_SOCKET; c->cmsg_type=SCM_RIGHTS;
        memcpy(CMSG_DATA(c),fds,count*sizeof(int));
    }
    return sendmsg(socket,&msg,MSG_NOSIGNAL);
}
static ssize_t receivefds(int socket,int* fds,unsigned* count,int flags,int* messageFlags) {
    char first[3],second[7]; struct iovec v[2]={{first,3},{second,7}};
    unsigned char control[CMSG_SPACE(4*sizeof(int))]={0}; struct msghdr msg={0};
    msg.msg_iov=v; msg.msg_iovlen=2; msg.msg_control=control; msg.msg_controllen=sizeof(control);
    ssize_t result=recvmsg(socket,&msg,flags); if(result<0) return result;
    if(result!=10 || memcmp(first,"hel",3) || memcmp(second,"loworld",7)) { errno=EIO; return -1; }
    *count=0; *messageFlags=msg.msg_flags;
    for(struct cmsghdr* c=CMSG_FIRSTHDR(&msg);c;) {
        if(c->cmsg_level!=SOL_SOCKET || c->cmsg_type!=SCM_RIGHTS || c->cmsg_len<CMSG_LEN(0)) { errno=EIO; return -1; }
        unsigned n=(unsigned)((c->cmsg_len-CMSG_LEN(0))/sizeof(int));
        if(n>4-*count) { errno=EIO; return -1; } memcpy(fds+*count,CMSG_DATA(c),n*sizeof(int)); *count+=n;
        size_t step=CMSG_ALIGN(c->cmsg_len); unsigned char* next=(unsigned char*)c+step;
        c=next+sizeof(*c)<=control+msg.msg_controllen ? (struct cmsghdr*)next : 0;
    }
    return result;
}
int main(int argc,char** argv) {
    if(argc==4) {
        int keep=atoi(argv[2]),closed=atoi(argv[3]); char byte;
        CHECK(read(keep,&byte,1)==1 && byte=='A');
        errno=0; CHECK(fcntl(closed,F_GETFD)==-1 && errno==EBADF && !close(keep));
        puts("scm: received descriptors and MSG_CMSG_CLOEXEC survived native exec correctly"); return 0;
    }
    CHECK(argc==1);
    int pair[2],fds[4],received[4],messageFlags; unsigned count;
    CHECK(!socketpair(AF_UNIX,SOCK_SEQPACKET,0,pair));
    int file=open("/home/scm-shared.txt",O_CREAT|O_TRUNC|O_RDWR,0600); CHECK(file>=0);
    CHECK(write(file,"ABCDE",5)==5 && lseek(file,1,SEEK_SET)==1);
    int event=eventfd(7,EFD_NONBLOCK),ep=epoll_create1(0); CHECK(event>=0 && ep>=0);
    struct epoll_event interest={.events=EPOLLIN,.data.u64=0x123456789abcdef0ULL},ready;
    CHECK(!epoll_ctl(ep,EPOLL_CTL_ADD,event,&interest));
    fds[0]=file; fds[1]=file; fds[2]=event; fds[3]=ep;
    CHECK(sendfds(pair[0],fds,4)==10 && !close(file) && !close(event) && !close(ep));
    pid_t child=fork(); CHECK(child>=0);
    if(!child) {
        CHECK(!close(pair[0]));
        CHECK(receivefds(pair[1],received,&count,MSG_CMSG_CLOEXEC,&messageFlags)==10 && count==4 && !(messageFlags&MSG_CTRUNC));
        for(unsigned i=0;i<count;++i) CHECK(fcntl(received[i],F_GETFD)==FD_CLOEXEC);
        char ch; CHECK(read(received[0],&ch,1)==1 && ch=='B' && read(received[1],&ch,1)==1 && ch=='C');
        CHECK(lseek(received[1],4,SEEK_SET)==4 && read(received[0],&ch,1)==1 && ch=='E');
        CHECK(epoll_wait(received[3],&ready,1,0)==1 && ready.data.u64==interest.data.u64);
        uint64_t value; CHECK(read(received[2],&value,8)==8 && value==7);
        for(unsigned i=0;i<count;++i) CHECK(!close(received[i]));
        CHECK(!close(pair[1])); _exit(0);
    }
    int status; CHECK(waitpid(child,&status,0)==child && status==0);
    file=open("/home/scm-shared.txt",O_RDONLY); CHECK(file>=0); fds[0]=file;
    CHECK(sendfds(pair[0],fds,1)==10);
    CHECK(receivefds(pair[1],received,&count,MSG_PEEK,&messageFlags)==10 && count==1);
    char ch; CHECK(read(received[0],&ch,1)==1 && ch=='A' && !close(received[0]));
    CHECK(receivefds(pair[1],received,&count,0,&messageFlags)==10 && count==1);
    CHECK(fcntl(received[0],F_GETFD)==0 && read(received[0],&ch,1)==1 && ch=='B' && !close(received[0]));
    CHECK(sendfds(pair[0],fds,1)==10);
    char payload[10]; struct iovec vector={payload,sizeof(payload)}; unsigned char control[32];
    struct msghdr msg={0}; msg.msg_iov=&vector; msg.msg_iovlen=1; msg.msg_control=(void*)1; msg.msg_controllen=32;
    errno=0; CHECK(recvmsg(pair[1],&msg,0)==-1 && errno==EFAULT);
    CHECK(receivefds(pair[1],received,&count,0,&messageFlags)==10 && count==1 && !close(received[0]) && !close(file));
    // Hidden transit references must disappear when control data is discarded.
    int pipefd[2]; CHECK(!pipe2(pipefd,O_NONBLOCK)); fds[0]=pipefd[1];
    CHECK(sendfds(pair[0],fds,1)==10 && !close(pipefd[1]));
    errno=0; CHECK(read(pipefd[0],&ch,1)==-1 && errno==EAGAIN);
    msg.msg_control=0; msg.msg_controllen=0;
    CHECK(recvmsg(pair[1],&msg,0)==10 && (msg.msg_flags&MSG_CTRUNC));
    CHECK(read(pipefd[0],&ch,1)==0 && !close(pipefd[0]));
    // A full guest descriptor table truncates rights without consuming slots.
    event=eventfd(3,EFD_NONBLOCK); CHECK(event>=0); fds[0]=event;
    CHECK(sendfds(pair[0],fds,1)==10 && !close(event));
    int fill[64],filled=0;
    for(;;) { int fd=dup(pair[0]); if(fd<0) break; fill[filled++]=fd; }
    CHECK(errno==EMFILE); msg.msg_control=control; msg.msg_controllen=sizeof(control);
    CHECK(recvmsg(pair[1],&msg,0)==10 && msg.msg_controllen==0 && (msg.msg_flags&MSG_CTRUNC));
    for(int i=0;i<filled;++i) CHECK(!close(fill[i]));
    event=eventfd(9,0); CHECK(event>=0); fds[0]=fds[1]=fds[2]=event;
    CHECK(sendfds(pair[0],fds,3)==10 && !close(event));
    msg.msg_control=control; msg.msg_controllen=CMSG_LEN(sizeof(int));
    CHECK(recvmsg(pair[1],&msg,0)==10 && (msg.msg_flags&MSG_CTRUNC));
    struct cmsghdr* c=CMSG_FIRSTHDR(&msg); CHECK(c && c->cmsg_len==CMSG_LEN(sizeof(int)));
    int one; memcpy(&one,CMSG_DATA(c),sizeof(one)); uint64_t value;
    CHECK(read(one,&value,8)==8 && value==9 && !close(one));
    CHECK(sendfds(pair[0],0,0)==10); vector.iov_len=3; msg.msg_control=0; msg.msg_controllen=0;
    CHECK(recvmsg(pair[1],&msg,MSG_TRUNC)==10 && (msg.msg_flags&MSG_TRUNC) && !memcmp(payload,"hel",3));
    vector.iov_len=sizeof(payload);
    // More than the registry's 256-entry bound detects leaked transit records.
    for(int i=0;i<300;++i) {
        event=eventfd(1,0); CHECK(event>=0); fds[0]=event;
        CHECK(sendfds(pair[0],fds,1)==10 && !close(event));
        msg.msg_control=0; msg.msg_controllen=0; CHECK(recvmsg(pair[1],&msg,0)==10 && (msg.msg_flags&MSG_CTRUNC));
    }
    errno=0; msg.msg_control=control; msg.msg_controllen=sizeof(control);
    CHECK(recvmsg(pair[1],&msg,MSG_DONTWAIT)==-1 && errno==EAGAIN);
    child=fork(); CHECK(child>=0);
    if(!child) { CHECK(!close(pair[1]) && sendfds(pair[0],0,0)==10 && !close(pair[0])); _exit(0); }
    CHECK(receivefds(pair[1],received,&count,0,&messageFlags)==10 && count==0);
    CHECK(waitpid(child,&status,0)==child && status==0);
    file=open("/home/scm-shared.txt",O_RDONLY); CHECK(file>=0); fds[0]=file;
    CHECK(sendfds(pair[0],fds,1)==10 && sendfds(pair[0],fds,1)==10 && !close(file));
    CHECK(receivefds(pair[1],received,&count,0,&messageFlags)==10 && count==1); int keep=received[0];
    CHECK(receivefds(pair[1],received,&count,MSG_CMSG_CLOEXEC,&messageFlags)==10 && count==1); int closed=received[0];
    CHECK(!close(pair[0]) && !close(pair[1]));
    puts("scm: native scatter/gather, SCM_RIGHTS across fork, shared offsets/epoll, peek/CLOEXEC, EFAULT, truncation and 300 reference cleanups OK");
    CHECK(!fflush(stdout)); char a[20],b[20]; snprintf(a,sizeof(a),"%d",keep); snprintf(b,sizeof(b),"%d",closed);
    char* args[]={argv[0],"--exec",a,b,0}; execv(argv[0],args); CHECK(0);
}
