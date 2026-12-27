#define _GNU_SOURCE
#include <pthread.h>
#include <unistd.h>
#include <sys/resource.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(x) do{if(!(x)){printf("M35 FAIL line=%d %s\n",__LINE__,#x);exit(95);}}while(0)
static pthread_barrier_t barrier;static unsigned progress[3];
static void* worker(void* arg){unsigned id=(unsigned)(unsigned long)arg;int r=pthread_barrier_wait(&barrier);CHECK(!r||r==PTHREAD_BARRIER_SERIAL_THREAD);for(unsigned i=0;i<12000;++i){CHECK(getpid()>0);__atomic_store_n(progress+id,i+1,__ATOMIC_SEQ_CST);if(i==1023)for(unsigned j=0;j<3;++j)if(j!=id)CHECK(__atomic_load_n(progress+j,__ATOMIC_SEQ_CST)>0);}return 0;}
int main(void){setvbuf(stdout,0,_IONBF,0);pthread_t t[3];CHECK(!pthread_barrier_init(&barrier,0,4));for(unsigned i=0;i<3;++i)CHECK(!pthread_create(t+i,0,worker,(void*)(unsigned long)i));int r=pthread_barrier_wait(&barrier);CHECK(!r||r==PTHREAD_BARRIER_SERIAL_THREAD);for(int i=0;i<3;++i)CHECK(!pthread_join(t[i],0)&&progress[i]==12000);CHECK(!pthread_barrier_destroy(&barrier));FILE*f=fopen("/proc/self/status","r");CHECK(f);char b[4096];size_t n=fread(b,1,sizeof b-1,f);b[n]=0;CHECK(!fclose(f));CHECK(strstr(b,"MocoDispatches:")&&strstr(b,"MocoServiceCalls:"));f=fopen("/proc/moco","r");CHECK(f);n=fread(b,1,sizeof b-1,f);b[n]=0;CHECK(!fclose(f)&&strstr(b,"syscall_quantum=32")&&strstr(b,"task_limit=64"));struct rusage u;CHECK(!getrusage(RUSAGE_SELF,&u)&&u.ru_nvcsw>0);puts("M35 FAIRNESS PASS");return 0;}
