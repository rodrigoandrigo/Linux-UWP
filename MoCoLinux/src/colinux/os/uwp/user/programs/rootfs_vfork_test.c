/* SPDX-License-Identifier: GPL-2.0-or-later */
#define _GNU_SOURCE
#include <unistd.h>
#include <fcntl.h>
#include <sys/wait.h>
#include <stdio.h>
int main(void){
 int f[2];if(pipe2(f,O_CLOEXEC|O_NONBLOCK))return 91;
 pid_t p=vfork();if(p<0)return 92;if(!p){execl("/bin/true","true",(char*)0);_exit(93);}
 close(f[1]);char c;if(read(f[0],&c,1)!=0)return 94;close(f[0]);int s;
 if(waitpid(p,&s,0)!=p||!WIFEXITED(s)||WEXITSTATUS(s))return 95;
 p=vfork();if(p<0)return 96;if(!p)_exit(7);
 if(waitpid(p,&s,0)!=p||!WIFEXITED(s)||WEXITSTATUS(s)!=7)return 97;
 puts("ROOTFS_VFORK PASS parent released after exec/exit, CLOEXEC and wait status");return 0;
}
