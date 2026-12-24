/* SPDX-License-Identifier: GPL-2.0-or-later */
#define _GNU_SOURCE
#include <sys/wait.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <errno.h>
#define CHECK(x) do {if(!(x)){printf("capacity FAIL line=%d: %s errno=%d\n",__LINE__,#x,errno);fflush(stdout);_Exit(90);}}while(0)
int main(void) {
 setvbuf(stdout,0,_IONBF,0);
 for(int round=0;round<3;++round) {
  int ready[2],release[2];CHECK(pipe(ready)==0 && pipe(release)==0);pid_t children[16];
  for(int i=0;i<16;++i) {
   children[i]=fork();CHECK(children[i]>=0);
   if(!children[i]) {char byte='r';CHECK(write(ready[1],&byte,1)==1 && read(release[0],&byte,1)==1);_Exit(i+1);}
  }
  for(int i=0;i<16;++i){char byte;CHECK(read(ready[0],&byte,1)==1 && byte=='r');}
  CHECK(write(release[1],"123456789abcdefg",16)==16);
  for(int i=0;i<16;++i){int status;CHECK(waitpid(children[i],&status,0)==children[i] && WIFEXITED(status) && WEXITSTATUS(status)==i+1);}
  CHECK(close(ready[0])==0 && close(ready[1])==0 && close(release[0])==0 && close(release[1])==0);
 }
 puts("capacity: 16 concurrent child processes, cooperative pipe wakeups, isolated return values and 3 rounds of slot reclamation OK");return 0;
}
