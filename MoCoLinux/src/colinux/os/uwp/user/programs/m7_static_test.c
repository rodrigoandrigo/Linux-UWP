/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <pthread.h>
#include <sched.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#define CHECK(x) do { if(!(x)) { fprintf(stderr,"M7 static FAIL line=%d\n",__LINE__); _Exit(92); } } while(0)
static __thread unsigned tls_value=37;
static __thread unsigned tls_zero;
static __thread unsigned aligned_value __attribute__((aligned(64)))=71;
static uintptr_t addresses[3];
static unsigned ready;
static void *worker(void *arg) {
    unsigned index=(unsigned)(uintptr_t)arg;
    CHECK(tls_value==37 && tls_zero==0 && aligned_value==71);
    addresses[index]=(uintptr_t)&aligned_value;
    CHECK(!(addresses[index]&63));tls_value=100+index;tls_zero=200+index;aligned_value=300+index;
    __atomic_fetch_add(&ready,1,__ATOMIC_SEQ_CST);
    while(__atomic_load_n(&ready,__ATOMIC_SEQ_CST)!=2) CHECK(sched_yield()==0);
    CHECK(tls_value==100+index && tls_zero==200+index && aligned_value==300+index);
    return (void *)(uintptr_t)(400+index);
}
int main(void) {
    setvbuf(stdout,0,_IONBF,0);puts("M7 static_tls begin");
    CHECK(__builtin_thread_pointer() && tls_value==37 && tls_zero==0 && aligned_value==71);
    addresses[2]=(uintptr_t)&aligned_value;CHECK(!(addresses[2]&63));
    puts("M7 static_tls pass");puts("M7 pthreads begin");
    pthread_t threads[2];
    for(unsigned i=0;i<2;++i) CHECK(pthread_create(&threads[i],0,worker,(void *)(uintptr_t)i)==0);
    for(unsigned i=0;i<2;++i) { void *result=0;CHECK(pthread_join(threads[i],&result)==0 && result==(void *)(uintptr_t)(400+i)); }
    CHECK(addresses[0]!=addresses[1] && addresses[0]!=addresses[2] && addresses[1]!=addresses[2]);
    CHECK(tls_value==37 && tls_zero==0 && aligned_value==71);
    puts("M7 pthreads pass");puts("M7 musl_loader begin");
    char *argv[]={"/bin/m7-dynamic",0};execv(argv[0],argv);
    CHECK(0);return 92;
}
