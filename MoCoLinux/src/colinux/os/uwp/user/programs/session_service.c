/* SPDX-License-Identifier: GPL-2.0-or-later */
#define _GNU_SOURCE
#include "session_ipc.h"
#include "session_lifecycle.h"
#include <sys/file.h>
#include <sys/stat.h>
#include <signal.h>
#include <fcntl.h>
#include "session_checkpoint.h"
#include "session_store.h"
static volatile sig_atomic_t running=1;
static void stop(int sig) { (void)sig; running=0; }
static int store(const char *path,const char *data)
{
    return session_atomic_save(path,data,strlen(data));
}
int main(int argc,char **argv)
{
    setvbuf(stdout,NULL,_IONBF,0);
    if(argc==2 && !strcmp(argv[1],"--probe")) {
        char before[SESSION_MESSAGE],after[SESSION_MESSAGE],reply[SESSION_MESSAGE],large[1400];
        if(session_request("GET",before,sizeof before) || strncmp(before,"OK ",3)) return 20;
        const char *bad[]={"BAD","THEME bogus","THEME light\n","OPEN relative","LAUNCH unknown"};
        for(unsigned i=0;i<sizeof bad/sizeof *bad;++i) if(session_request(bad[i],reply,sizeof reply) || strncmp(reply,"ERR",3)) return 21;
        memset(large,'x',sizeof large-1);large[sizeof large-1]=0;
        if(session_request(large,reply,sizeof reply) || strncmp(reply,"ERR",3)) return 22;
        if(session_request("GET",after,sizeof after) || strcmp(before,after)) return 23;
        struct sockaddr_un address;if(session_address(&address)) return 24;
        char path[120];snprintf(path,sizeof path,"%s.lock",address.sun_path);
        int fd=open(path,O_RDWR|O_CLOEXEC);if(fd<0 || !flock(fd,LOCK_EX|LOCK_NB) || errno!=EWOULDBLOCK) return 25;close(fd);
        const char *home=getenv("HOME");char journal[600];struct stat info;
        if(!home || snprintf(journal,sizeof journal,"%s/.local/state/moco/session.log",home)>=(int)sizeof journal) return 26;
        fd=open(journal,O_WRONLY|O_CLOEXEC);if(fd<0 || ftruncate(fd,65535)) return 27;close(fd);
        if(session_request("NOTIFY journal-boundary",reply,sizeof reply) || strncmp(reply,"OK",2) || stat(journal,&info) || info.st_size>65536) return 28;
        puts("sessiond-probe: journal size bound OK");
        puts("sessiond-probe: credentials, singleton, malformed records and immutable settings OK");return 0;
    }
    if(argc==3 && !strcmp(argv[1],"--ctl")) { char reply[SESSION_MESSAGE]; if(session_request(argv[2],reply,sizeof reply)) return 1; puts(reply); return strncmp(reply,"OK",2)!=0; }
    int control=argc==2?atoi(argv[1]):-1; if(control<3) return 2;
    signal(SIGTERM,stop); signal(SIGINT,stop);
    const char *home=getenv("HOME"); if(!home || home[0]!='/') return 3;
    char config[600],journal[600],document[600],folder[600],theme[8]="dark",reply[SESSION_MESSAGE];
    const char *dirs[]={"Documents",".config",".config/moco",".local",".local/state",".local/state/moco"};
    for(unsigned i=0;i<sizeof dirs/sizeof *dirs;++i) { snprintf(folder,sizeof folder,"%s/%s",home,dirs[i]); if(mkdir(folder,0700) && errno!=EEXIST) return 4; }
    snprintf(config,sizeof config,"%s/.config/moco/session.conf",home); snprintf(journal,sizeof journal,"%s/.local/state/moco/session.log",home);
    snprintf(document,sizeof document,"%s/Documents/note.txt",home); unsigned revision=1;
    if(getenv("MOCO_RECOVER_SESSION")) {
        char path[700],data[1024];struct editor_checkpoint checkpoint;
        snprintf(path,sizeof path,"%s/.local/state/moco/editor-checkpoint",home);
        if(!session_read_text(path,data,sizeof data,NULL) && !editor_checkpoint_parse(data,home,&checkpoint))snprintf(document,sizeof document,"%s",checkpoint.path);
    }
    FILE *file=fopen(config,"r"); if(file) { char line[32]; if(fgets(line,sizeof line,file) && !strcmp(line,"light\n")) strcpy(theme,"light"); fclose(file); }
    struct sockaddr_un address; if(session_address(&address)) return 5;
    char lockpath[120]; snprintf(lockpath,sizeof lockpath,"%s.lock",address.sun_path);
    int lock=open(lockpath,O_RDWR|O_CREAT|O_CLOEXEC,0600); if(lock<0 || flock(lock,LOCK_EX|LOCK_NB)) return 6;
    unlink(address.sun_path);
    int listener=socket(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC|SOCK_NONBLOCK,0);
    if(listener<0 || bind(listener,(struct sockaddr*)&address,sizeof address) || listen(listener,8)) return 7;
    int audit=open(journal,O_WRONLY|O_CREAT|O_APPEND|O_CLOEXEC,0600); if(audit<0) return 8;
    printf("sessiond: ready theme=%s pid=%d\n",theme,getpid());
    if(send(control,"READY",5,MSG_NOSIGNAL)!=5) return 9;
    struct pollfd peers[10]; for(int i=0;i<10;++i) peers[i]=(struct pollfd){-1,POLLIN,0};
    peers[0].fd=listener; peers[1].fd=control;
    lifecycle_register(16);
    while(running) {
        const long generation=lifecycle_checkpoint(16);
        if(generation>0) {int error=fsync(audit)?-errno:0;lifecycle_ack(16,generation,error);}
        lifecycle_resumed(16);
        int result=poll(peers,10,500); if(result<0) { if(errno==EINTR) continue; break; }
        if(peers[1].revents) break; /* Supervisor EOF or shutdown. */
        if(peers[0].revents&POLLIN) {
            int fd=accept4(listener,NULL,NULL,SOCK_CLOEXEC|SOCK_NONBLOCK),slot=2;
            for(;slot<10 && peers[slot].fd>=0;++slot) {}
            if(fd>=0) { struct ucred cred; socklen_t length=sizeof cred;
                if(slot==10 || getsockopt(fd,SOL_SOCKET,SO_PEERCRED,&cred,&length) || cred.uid!=getuid()) close(fd); else peers[slot].fd=fd;
            }
        }
        for(int i=2;i<10;++i) if(peers[i].fd>=0 && peers[i].revents) {
            char request[SESSION_MESSAGE]; ssize_t size=recv(peers[i].fd,request,sizeof request-1,MSG_DONTWAIT);
            if(size<0 && (errno==EAGAIN || errno==EINTR)) continue;
            int crash=0; strcpy(reply,"ERR request");
            if(size>0 && size<(ssize_t)sizeof request-1 && !memchr(request,0,size)) {
                request[size]=0;
                if(!strcmp(request,"PING")) strcpy(reply,"OK sessiond-v1");
                else if(!strcmp(request,"GET")) snprintf(reply,sizeof reply,"OK %s %u %s",theme,revision,document);
                else if(!strncmp(request,"THEME ",6) && (!strcmp(request+6,"light") || !strcmp(request+6,"dark"))) {
                    char value[16]; snprintf(value,sizeof value,"%s\n",request+6);
                    if(!store(config,value)) { strcpy(theme,request+6); strcpy(reply,"OK saved"); printf("sessiond: settings saved %s\n",theme); }
                    else strcpy(reply,"ERR persistence");
                } else if(!strncmp(request,"OPEN ",5) && request[5]=='/' && strlen(request+5)<sizeof document && !strchr(request,'\n')) {
                    strcpy(document,request+5); ++revision; strcpy(reply,"OK opening"); send(control,"FOCUS editor",12,MSG_NOSIGNAL);
                } else if(!strcmp(request,"LAUNCH editor") || !strcmp(request,"LAUNCH terminal") || !strcmp(request,"LAUNCH files") || !strcmp(request,"LAUNCH foot") || !strcmp(request,"LOGOUT")) {
                    if(send(control,request,size,MSG_NOSIGNAL)==size) strcpy(reply,"OK requested");
                } else if(!strcmp(request,"RESTART")) { strcpy(reply,"OK restart"); crash=1; }
                else if(!strncmp(request,"NOTIFY ",7) && !strchr(request,'\n')) { strcpy(reply,"OK notified"); printf("sessiond: notification %s\n",request+7); }
                if(strcmp(request,"GET") && strcmp(request,"PING")) {
                    struct stat info;
                    int error=fstat(audit,&info);
                    if(!error && info.st_size+size+1>65536) error=ftruncate(audit,0);
                    if(error || write(audit,request,size)!=size || write(audit,"\n",1)!=1) strcpy(reply,"ERR journal");
                }
            }
            send(peers[i].fd,reply,strlen(reply),MSG_NOSIGNAL); close(peers[i].fd);peers[i].fd=-1;peers[i].revents=0;
            if(crash) { fsync(audit); _exit(75); }
        }
    }
    for(int i=2;i<10;++i) if(peers[i].fd>=0) close(peers[i].fd);
    fsync(audit);close(audit);close(listener);unlink(address.sun_path);close(lock);close(control);
    puts("sessiond: clean shutdown"); return 0;
}
