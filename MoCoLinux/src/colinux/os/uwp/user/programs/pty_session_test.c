#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#define CHECK(x) do{if(!(x)){printf("FAIL pty-session line=%d errno=%d\n",__LINE__,errno);fflush(stdout);return 1;}}while(0)
static int child(void){
 CHECK(setsid()==getpid());int master=posix_openpt(O_RDWR|O_NOCTTY);CHECK(master>=0);CHECK(!grantpt(master) && !unlockpt(master));char path[128];CHECK(!ptsname_r(master,path,sizeof path));
 int slave=open(path,O_RDWR|O_NOCTTY);CHECK(slave>=0);CHECK(!ioctl(slave,TIOCSCTTY,0));
 pid_t sid=0;CHECK(!ioctl(slave,TIOCGSID,&sid) && sid==getpid());CHECK(tcgetpgrp(slave)==getpgrp());CHECK(tcgetpgrp(master)==getpgrp());CHECK(!tcsetpgrp(slave,getpgrp()));
 errno=0;CHECK(tcsetpgrp(slave,123456)==-1 && errno==EPERM);
 int regular=open("/home/pty-control.txt",O_CREAT|O_RDWR,0600);CHECK(regular>=0);errno=0;CHECK(ioctl(regular,TIOCSCTTY,0)==-1 && errno==ENOTTY);CHECK(!close(regular));
 pid_t next=fork();CHECK(next>=0);if(!next){if(tcgetpgrp(slave)!=getpgrp())_exit(3);if(ioctl(slave,TIOCNOTTY,0))_exit(4);errno=0;if(tcgetpgrp(slave)!=-1 || errno!=ENOTTY)_exit(5);_exit(0);}
 int status=0;CHECK(waitpid(next,&status,0)==next && WIFEXITED(status) && !WEXITSTATUS(status));CHECK(tcgetpgrp(slave)==getpgrp());
 /* M25 now transports the real kernel hangup to this foreground group. */
 CHECK(signal(SIGHUP,SIG_IGN)!=SIG_ERR);
 CHECK(!close(slave) && !close(master));puts("pty-session: controlling terminal, native SID/pgrp, master query, fork isolation and invalid targets OK");fflush(stdout);return 0;
}
int main(void){pid_t pid=fork();CHECK(pid>=0);if(!pid)_exit(child());int status=0;CHECK(waitpid(pid,&status,0)==pid && WIFEXITED(status) && !WEXITSTATUS(status));return 0;}
