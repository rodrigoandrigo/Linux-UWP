/* SPDX-License-Identifier: GPL-2.0-or-later */
#define _GNU_SOURCE
#include <stdlib.h>
#include <stdio.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <string.h>
#include <stdint.h>
#include <termios.h>
#include <sys/ioctl.h>
#include <sys/epoll.h>
#include <sys/wait.h>
#include <poll.h>
#define CHECK(x) do { if(!(x)) { dprintf(2,"pty FAIL line=%d errno=%d\n",__LINE__,errno); return 90; } } while(0)
static int pair(int *master,int *slave) {
    *master=posix_openpt(O_RDWR|O_NOCTTY); CHECK(*master>=0);
    int locked=0; CHECK(!ioctl(*master,TIOCGPTLCK,&locked) && locked==1);
    CHECK(ioctl(*master,TIOCGPTPEER,O_RDWR|O_NOCTTY)==-1 && errno==EIO);
    CHECK(!grantpt(*master) && !unlockpt(*master));
    char path[80]; CHECK(!ptsname_r(*master,path,sizeof(path)) && !strncmp(path,"/dev/pts/",9));
    int named=open(path,O_RDWR|O_NOCTTY|O_NONBLOCK); CHECK(named>=0 && !close(named));
    *slave=ioctl(*master,TIOCGPTPEER,O_RDWR|O_NOCTTY|O_NONBLOCK|O_CLOEXEC); CHECK(*slave>=0);
    CHECK(fcntl(*slave,F_GETFD)==FD_CLOEXEC && (fcntl(*slave,F_GETFL)&O_NONBLOCK));
    return 0;
}
int main(int argc,char **argv) {
    int master,slave; CHECK(!pair(&master,&slave));
    struct termios mode; CHECK(!tcgetattr(slave,&mode)); mode.c_lflag&=~ECHO; mode.c_lflag|=ICANON;
    mode.c_oflag|=OPOST|ONLCR; CHECK(!tcsetattr(slave,TCSANOW,&mode));
    struct winsize size={37,119,952,592},copy={0}; CHECK(!ioctl(master,TIOCSWINSZ,&size) && !ioctl(slave,TIOCGWINSZ,&copy) && !memcmp(&size,&copy,sizeof(size)));
    CHECK(ioctl(master,TIOCGWINSZ,(void*)1)==-1 && errno==EFAULT);
    CHECK(ioctl(slave,TCSETS,(void*)1)==-1 && errno==EFAULT);
    CHECK(write(master,"abc",3)==3); char bytes[128]={0}; CHECK(read(slave,bytes,sizeof(bytes))==-1 && errno==EAGAIN);
    CHECK(write(master,"\n",1)==1); struct pollfd watched={slave,POLLIN,0}; CHECK(poll(&watched,1,1000)==1 && (watched.revents&POLLIN));
    CHECK(read(slave,bytes,sizeof(bytes))==4 && !memcmp(bytes,"abc\n",4));
    CHECK(write(slave,"out\n",4)==4 && read(master,bytes,sizeof(bytes))==5 && !memcmp(bytes,"out\r\n",5));
    cfmakeraw(&mode); CHECK(!tcsetattr(slave,TCSANOW,&mode));
    struct termios unsupported=mode; unsupported.c_cc[VTIME]=1;
    CHECK(tcsetattr(slave,TCSANOW,&unsupported)==-1 && errno==EOPNOTSUPP);
    unsupported=mode; unsupported.c_cc[VMIN]=2;
    CHECK(tcsetattr(slave,TCSANOW,&unsupported)==-1 && errno==EOPNOTSUPP);
    CHECK(!tcgetattr(slave,&unsupported) && unsupported.c_cc[VTIME]==0 && unsupported.c_cc[VMIN]==1);
    const unsigned char binary[]={0,10,13,127,255}; CHECK(write(master,binary,sizeof(binary))==sizeof(binary));
    watched.revents=0; CHECK(poll(&watched,1,1000)==1 && read(slave,bytes,sizeof(bytes))==sizeof(binary) && !memcmp(bytes,binary,sizeof(binary)));
    int packet=1; CHECK(!ioctl(master,TIOCPKT,&packet)); CHECK(write(slave,"pkt",3)==3);
    CHECK(read(master,bytes,sizeof(bytes))==4 && bytes[0]==0 && !memcmp(bytes+1,"pkt",3)); packet=0; CHECK(!ioctl(master,TIOCPKT,&packet));
    CHECK(!tcflush(slave,TCIOFLUSH)); CHECK(!close(slave)); CHECK(read(master,bytes,sizeof(bytes))==-1 && errno==EIO); CHECK(!close(master));
    CHECK(!pair(&master,&slave)); CHECK(!tcgetattr(slave,&mode)); mode.c_lflag&=~ECHO; CHECK(!tcsetattr(slave,TCSANOW,&mode));
    CHECK(!fcntl(slave,F_SETFL,fcntl(slave,F_GETFL)&~O_NONBLOCK));
    pid_t child=fork(); CHECK(child>=0);
    if(!child) {
        if(dup2(slave,0)!=0 || dup2(slave,1)!=1 || dup2(slave,2)!=2 || close(master) || close(slave)) _exit(91);
        execl(argc>1 ? argv[1] : "/bin/busybox","sh","-c","read line; printf 'pty child: %s\n' \"$line\"",(char*)0); _exit(92);
    }
    CHECK(!close(slave)); int ep=epoll_create1(0); CHECK(ep>=0); struct epoll_event interest={.events=EPOLLIN,.data.u64=0x123456789abcdef0ULL},event;
    CHECK(!epoll_ctl(ep,EPOLL_CTL_ADD,master,&interest)); CHECK(write(master,"hello\n",6)==6);
    CHECK(epoll_wait(ep,&event,1,2000)==1 && event.data.u64==interest.data.u64);
    size_t used=0; for(;;) { ssize_t n=read(master,bytes+used,sizeof(bytes)-1-used); if(n<0) { CHECK(errno==EIO); break; } if(!n) break; used+=(size_t)n; CHECK(used<sizeof(bytes)-1); }
    bytes[used]=0; CHECK(strstr(bytes,"pty child: hello\r\n")!=0);
    int status; CHECK(waitpid(child,&status,0)==child && WIFEXITED(status) && WEXITSTATUS(status)==0);
    CHECK(!close(ep) && !close(master));
    puts("pty: real devpts, lock and peer descriptors, termios, canonical and raw I/O, packet mode, resize, poll/epoll, hangup and BusyBox shell exec OK");
    return 0;
}
