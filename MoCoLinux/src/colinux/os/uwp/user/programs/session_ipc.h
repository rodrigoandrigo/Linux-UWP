/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include <sys/socket.h>
#include <sys/un.h>
#include <poll.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#define SESSION_MESSAGE 1024
static inline int session_address(struct sockaddr_un *address)
{
    const char *runtime=getenv("XDG_RUNTIME_DIR"); if(!runtime) { errno=ENOENT; return -1; }
    memset(address,0,sizeof *address); address->sun_family=AF_UNIX;
    int n=snprintf(address->sun_path,sizeof address->sun_path,"%s/moco-session",runtime);
    if(n<0 || n>=(int)sizeof address->sun_path) { errno=ENAMETOOLONG; return -1; } return 0;
}
static inline int session_request(const char *request,char *reply,size_t capacity)
{
    struct sockaddr_un address; if(session_address(&address)<0) return -1;
    int fd=socket(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC|SOCK_NONBLOCK,0); if(fd<0) return -1;
    int result=-1; struct ucred peer; socklen_t length=sizeof peer;
    if(connect(fd,(struct sockaddr*)&address,sizeof address)<0) goto done;
    if(getsockopt(fd,SOL_SOCKET,SO_PEERCRED,&peer,&length)<0 || peer.uid!=getuid()) { errno=EACCES; goto done; }
    if(send(fd,request,strlen(request),MSG_NOSIGNAL)!=(ssize_t)strlen(request)) goto done;
    struct pollfd ready={fd,POLLIN,0};
    if(poll(&ready,1,1000)<=0) { errno=ETIMEDOUT; goto done; }
    ssize_t n=recv(fd,reply,capacity-1,0); if(n<0) goto done;
    reply[n]=0; result=0;
done: { int error=errno; close(fd); errno=error; } return result;
}
