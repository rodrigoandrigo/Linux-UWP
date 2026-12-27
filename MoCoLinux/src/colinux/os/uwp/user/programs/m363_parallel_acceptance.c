/* SPDX-License-Identifier: GPL-2.0-or-later */
#define _GNU_SOURCE
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
static pthread_barrier_t start;
static unsigned arrived[2],observed[2],counter;
static _Thread_local volatile unsigned cookie;
static void* worker(void* arg){unsigned id=(unsigned)(unsigned long)arg;cookie=0xcafe0000u+id;int e=pthread_barrier_wait(&start);if(e&&e!=PTHREAD_BARRIER_SERIAL_THREAD)abort();__atomic_store_n(arrived+id,1,__ATOMIC_SEQ_CST);for(unsigned n=0;n<100000000;++n){if(__atomic_load_n(arrived+(1-id),__ATOMIC_SEQ_CST)){observed[id]=1;break;}__asm__ __volatile__("pause":::"memory");}for(unsigned n=0;n<10000;++n)__atomic_fetch_add(&counter,1,__ATOMIC_SEQ_CST);if(cookie!=0xcafe0000u+id)abort();return 0;}
int main(void){pthread_t t[2];if(pthread_barrier_init(&start,0,3))return 98;for(unsigned i=0;i<2;++i)if(pthread_create(t+i,0,worker,(void*)(unsigned long)i))return 98;int e=pthread_barrier_wait(&start);if(e&&e!=PTHREAD_BARRIER_SERIAL_THREAD)return 98;for(unsigned i=0;i<2;++i)if(pthread_join(t[i],0))return 98;pthread_barrier_destroy(&start);int passed=observed[0]&&observed[1]&&counter==20000;printf("M36.4 non-yield rendezvous observed=%u,%u counter=%u tls=1 passed=%d\n",observed[0],observed[1],counter,passed);return passed?0:99;}
