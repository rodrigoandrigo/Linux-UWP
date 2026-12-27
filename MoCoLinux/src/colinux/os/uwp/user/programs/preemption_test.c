/* SPDX-License-Identifier: GPL-2.0-or-later */
#define _GNU_SOURCE
#include <pthread.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <dlfcn.h>
static pthread_barrier_t barrier;
static unsigned arrived,done;
static _Thread_local volatile unsigned cookie;
static int (*module_spin)(unsigned *);
static void *compute(void *arg){
 unsigned id=(unsigned)(unsigned long)arg;cookie=0xa500u+id;
 int e=pthread_barrier_wait(&barrier);if(e&&e!=PTHREAD_BARRIER_SERIAL_THREAD)abort();
 uint64_t marker=0x123456789abc0000ULL+id,restored;
 __asm__ __volatile__("movq %0, %%xmm15"::"r"(marker):"xmm15");
 // Three unbounded userspace spinners on two guest workers. No syscall/yield
 // can release either worker: the third task needs actual timed preemption.
 if(module_spin){if(module_spin(&arrived)!=77)abort();}
 else{__atomic_fetch_add(&arrived,1,__ATOMIC_SEQ_CST);while(__atomic_load_n(&arrived,__ATOMIC_SEQ_CST)!=3)__asm__ __volatile__("pause":::"memory");}
 __asm__ __volatile__("movq %%xmm15, %0":"=r"(restored));
 if(cookie!=0xa500u+id||(!module_spin&&restored!=marker))abort();__atomic_fetch_add(&done,1,__ATOMIC_SEQ_CST);return 0;
}
static volatile sig_atomic_t caught;
static void handler(int sig){(void)sig;caught=1;}
static void *signal_compute(void *arg){(void)arg;__atomic_store_n(&arrived,1,__ATOMIC_SEQ_CST);while(!caught)__asm__ __volatile__("pause":::"memory");return 0;}
int main(int argc,char **argv){
 void *module=0;
 if(argc>1&&!strcmp(argv[1],"module")){module=dlopen("/home/apps/preemption/libspin.so",RTLD_NOW|RTLD_LOCAL);if(!module)return 90;module_spin=dlsym(module,"preempt_spin");if(!module_spin)return 90;}
 if(argc>1&&!strcmp(argv[1],"fork")){
  unsigned *p=mmap(0,4096,PROT_READ|PROT_WRITE,MAP_SHARED|MAP_ANONYMOUS,-1,0);if(p==MAP_FAILED)return 91;
  pid_t pid=fork();if(pid<0)return 92;
  if(!pid){__atomic_store_n(p,1,__ATOMIC_SEQ_CST);while(!__atomic_load_n(p+1,__ATOMIC_SEQ_CST))__asm__ __volatile__("pause":::"memory");_exit(0);}
  while(!__atomic_load_n(p,__ATOMIC_SEQ_CST))__asm__ __volatile__("pause":::"memory");
  __atomic_store_n(p+1,1,__ATOMIC_SEQ_CST);int status;if(waitpid(pid,&status,0)!=pid||status)return 93;munmap(p,4096);
  puts("PREEMPT PASS fork shared mapping and CPU-only wait");return 0;
 }
 if(argc>1&&!strcmp(argv[1],"signal")){
  struct sigaction a={0};a.sa_handler=handler;if(sigaction(SIGUSR1,&a,0))return 94;pthread_t t;
  if(pthread_create(&t,0,signal_compute,0))return 95;
  while(!__atomic_load_n(&arrived,__ATOMIC_SEQ_CST))__asm__ __volatile__("pause":::"memory");
  if(pthread_kill(t,SIGUSR1)||pthread_join(t,0)||!caught)return 96;puts("PREEMPT PASS signal delivered to CPU-only task");return 0;
 }
 pthread_t t[3];if(pthread_barrier_init(&barrier,0,4))return 97;
 for(unsigned i=0;i<3;++i)if(pthread_create(t+i,0,compute,(void*)(unsigned long)i))return 98;
 int e=pthread_barrier_wait(&barrier);if(e&&e!=PTHREAD_BARRIER_SERIAL_THREAD)return 99;
 for(unsigned i=0;i<3;++i)if(pthread_join(t[i],0))return 100;
 pthread_barrier_destroy(&barrier);if(done!=3)return 101;
 if(module&&dlclose(module))return 102;
 puts("PREEMPT PASS three CPU-only tasks on two workers, private TLS intact");return 0;
}
