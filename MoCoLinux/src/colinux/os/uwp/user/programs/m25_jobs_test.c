#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <signal.h>
#include <errno.h>
#include <fcntl.h>
#include <termios.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#define CHECK(x) do{if(!(x)){printf("FAIL m25-jobs line=%d errno=%d\n",__LINE__,errno);fflush(stdout);return 1;}}while(0)
static volatile sig_atomic_t winch;
static void resized(int signal){(void)signal;winch=1;}
static pid_t worker(int master,int slave,int mode){
 int ready[2],go[2];if(pipe(ready)||pipe(go))return -1;pid_t child=fork();
 if(!child){close(master);close(ready[0]);close(go[1]);if(setpgid(0,0))_exit(31);
  signal(SIGINT,SIG_DFL);signal(SIGQUIT,SIG_DFL);signal(SIGTSTP,SIG_DFL);signal(SIGHUP,SIG_DFL);
  signal(SIGTTIN,SIG_DFL);signal(SIGTTOU,SIG_IGN);
  if(mode==1){struct termios attr;if(tcgetattr(slave,&attr))_exit(32);cfmakeraw(&attr);if(tcsetattr(slave,TCSANOW,&attr))_exit(33);}
  signal(SIGTTOU,SIG_DFL);
  if(mode==2 && signal(SIGWINCH,resized)==SIG_ERR)_exit(34);
  if(write(ready[1],"r",1)!=1)_exit(35);char byte;if(read(go[0],&byte,1)!=1)_exit(36);
  close(ready[1]);close(go[0]);
  if(mode==2 || mode==3){for(;;){if(mode==2 && winch)_exit(0);usleep(10000);}}
  if(mode==5)_exit(write(slave,"x",1)==1?0:40);
  ssize_t result;do{result=read(slave,&byte,1);}while(result<0 && errno==EINTR);
  if(mode==1 || mode==6)_exit(result==1 && byte==3?0:37);
  _exit(result<0?38:39);
 }
 close(ready[1]);close(go[0]);char byte;if(child<0 || setpgid(child,child) || read(ready[0],&byte,1)!=1 || ((mode!=4 && mode!=5) && tcsetpgrp(slave,child)) || write(go[1],"g",1)!=1)child=-1;
 close(ready[0]);close(go[1]);usleep(20000);return child;
}
static int run(void){
 CHECK(setsid()==getpid());signal(SIGTTOU,SIG_IGN);signal(SIGTTIN,SIG_IGN);
 int master=posix_openpt(O_RDWR|O_NOCTTY);CHECK(master>=0 && !grantpt(master) && !unlockpt(master));char path[128];CHECK(!ptsname_r(master,path,sizeof path));int slave=open(path,O_RDWR|O_NOCTTY);CHECK(slave>=0 && !ioctl(slave,TIOCSCTTY,0));
 struct termios canonical;CHECK(!tcgetattr(slave,&canonical));canonical.c_lflag|=ISIG|ICANON;canonical.c_cc[VINTR]=3;canonical.c_cc[VSUSP]=26;CHECK(!tcsetattr(slave,TCSANOW,&canonical));
 int status=0;pid_t child=worker(master,slave,0);CHECK(child>0);
 CHECK(!kill(child,SIGSTOP));CHECK(waitpid(child,&status,WUNTRACED)==child && WIFSTOPPED(status) && WSTOPSIG(status)==SIGSTOP);
 CHECK(waitpid(child,&status,WNOHANG|WUNTRACED)==0);
 CHECK(!kill(child,SIGCONT));CHECK(waitpid(child,&status,WCONTINUED)==child && WIFCONTINUED(status));
 CHECK(write(master,"\032",1)==1);CHECK(waitpid(child,&status,WUNTRACED)==child && WIFSTOPPED(status) && WSTOPSIG(status)==SIGTSTP);
 CHECK(!kill(child,SIGCONT));CHECK(waitpid(child,&status,WCONTINUED)==child && WIFCONTINUED(status));
 CHECK(write(master,"\003",1)==1);CHECK(waitpid(child,&status,0)==child && WIFSIGNALED(status) && WTERMSIG(status)==SIGINT);
 puts("m25-jobs: STOP/CONT, WUNTRACED/WCONTINUED, N_TTY Ctrl+Z/Ctrl+C and non-reaping wait OK");
 CHECK(!tcsetpgrp(slave,getpgrp()));child=worker(master,slave,4);CHECK(child>0);CHECK(waitpid(child,&status,WUNTRACED)==child && WIFSTOPPED(status) && WSTOPSIG(status)==SIGTTIN);CHECK(!tcsetpgrp(slave,child) && !kill(child,SIGCONT));CHECK(write(master,"\003",1)==1);CHECK(waitpid(child,&status,0)==child && WIFSIGNALED(status) && WTERMSIG(status)==SIGINT);puts("m25-jobs: background reader stops with SIGTTIN and resumes in foreground OK");
 CHECK(!tcsetpgrp(slave,getpgrp()));struct termios blocked=canonical;blocked.c_lflag|=TOSTOP;CHECK(!tcsetattr(slave,TCSANOW,&blocked));child=worker(master,slave,5);CHECK(child>0);CHECK(waitpid(child,&status,WUNTRACED)==child && WIFSTOPPED(status) && WSTOPSIG(status)==SIGTTOU);CHECK(!tcsetpgrp(slave,child) && !kill(child,SIGCONT));CHECK(waitpid(child,&status,0)==child && WIFEXITED(status) && !WEXITSTATUS(status));CHECK(!tcsetattr(slave,TCSANOW,&canonical));puts("m25-jobs: TOSTOP background writer stops with SIGTTOU OK");
 CHECK(!tcsetpgrp(slave,getpgrp()));canonical.c_lflag|=IEXTEN;canonical.c_cc[VLNEXT]=22;CHECK(!tcsetattr(slave,TCSANOW,&canonical));child=worker(master,slave,6);CHECK(child>0);CHECK(write(master,"\026\003\n",3)==3);CHECK(waitpid(child,&status,0)==child && WIFEXITED(status) && !WEXITSTATUS(status));CHECK(!tcflush(slave,TCIFLUSH));puts("m25-jobs: N_TTY VLNEXT quotes Ctrl+C without generating a signal OK");
 CHECK(!tcsetpgrp(slave,getpgrp()));child=worker(master,slave,1);CHECK(child>0);CHECK(write(master,"\003",1)==1);CHECK(waitpid(child,&status,0)==child && WIFEXITED(status) && !WEXITSTATUS(status));puts("m25-jobs: raw-mode Ctrl+C remains a byte OK");
 CHECK(!tcsetpgrp(slave,getpgrp()) && !tcsetattr(slave,TCSANOW,&canonical));child=worker(master,slave,2);CHECK(child>0);struct winsize size={33,87,0,0};CHECK(!ioctl(master,TIOCSWINSZ,&size));CHECK(waitpid(child,&status,0)==child && WIFEXITED(status) && !WEXITSTATUS(status));puts("m25-jobs: kernel SIGWINCH reaches the native foreground group OK");
 CHECK(!tcsetpgrp(slave,getpgrp()));child=worker(master,slave,3);CHECK(child>0 && !kill(child,SIGSTOP));CHECK(waitpid(child,&status,WUNTRACED)==child && WIFSTOPPED(status));CHECK(!kill(child,SIGKILL));CHECK(waitpid(child,&status,0)==child && WIFSIGNALED(status) && WTERMSIG(status)==SIGKILL);puts("m25-jobs: SIGKILL reaps a stopped process OK");
 CHECK(!tcsetpgrp(slave,getpgrp()));child=worker(master,slave,3);CHECK(child>0);CHECK(!close(master));CHECK(waitpid(child,&status,0)==child && WIFSIGNALED(status) && WTERMSIG(status)==SIGHUP);CHECK(!close(slave));puts("m25-jobs: closing the last PTY master delivers kernel SIGHUP OK");return 0;
}
int main(void){setvbuf(stdout,NULL,_IONBF,0);pid_t child=fork();CHECK(child>=0);if(!child)_exit(run());int status=0;CHECK(waitpid(child,&status,0)==child && WIFEXITED(status) && !WEXITSTATUS(status));puts("M25 JOBS PASS");return 0;}
