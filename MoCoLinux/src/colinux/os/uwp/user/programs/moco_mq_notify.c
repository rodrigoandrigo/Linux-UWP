/* Source-port integration for musl 1.2.6 mq_notify: Linux netlink cookies,
 * joinable helper collection, and the existing musl fork hook sequence. */
#include <mqueue.h>
#include <pthread.h>
#include <errno.h>
#include <sys/socket.h>
#include <signal.h>
#include <unistd.h>
#include <semaphore.h>
#include <stdlib.h>
#include "syscall.h"
struct moco_notify {
 sem_t sem,launch;int sock,err,refs; mqd_t mqd; pthread_t thread;
 void (*func)(union sigval);union sigval value;
 struct moco_notify *next,*all_next;
};
static pthread_mutex_t lock=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t changed=PTHREAD_COND_INITIALIZER;
static struct moco_notify *finished,*all;
static pthread_t reaper;
static int started;
static void release(struct moco_notify *a){if(__atomic_sub_fetch(&a->refs,1,__ATOMIC_ACQ_REL)==0)free(a);}
static void *reap(void *unused){
 (void)unused;
 for(;;){pthread_mutex_lock(&lock);while(!finished)pthread_cond_wait(&changed,&lock);struct moco_notify *a=finished;finished=a->next;pthread_mutex_unlock(&lock);pthread_join(a->thread,0);
 pthread_mutex_lock(&lock);struct moco_notify **p=&all;while(*p&&*p!=a)p=&(*p)->all_next;if(*p)*p=a->all_next;pthread_mutex_unlock(&lock);release(a);}
 return 0;
}
/* Called by fork.c beside its allocator/loader hooks. No state is reset in
 * the parent. Child cleanup affects only its private snapshot and fd table. */
__attribute__((visibility("hidden"))) void __mq_notify_atfork(int who){
 if(who<0){pthread_mutex_lock(&lock);return;}
 if(!who){pthread_mutex_unlock(&lock);return;}
 struct moco_notify *keep=0,*a=all;pthread_t self=pthread_self();
 while(a){struct moco_notify *next=a->all_next;
  if(a->thread==self){a->refs=1;a->next=a->all_next=0;keep=a;}
  else {if(a->sock>=0)__syscall(SYS_close,a->sock);free(a);}
  a=next;
 }
 all=keep;finished=0;started=0;reaper=0;
 lock=(pthread_mutex_t)PTHREAD_MUTEX_INITIALIZER;changed=(pthread_cond_t)PTHREAD_COND_INITIALIZER;
}
static void *start(void *p){
 struct moco_notify *a=p;while(sem_wait(&a->launch)&&errno==EINTR){}char bytes[32];static const char cookie[32];struct sigevent event={0};
 event.sigev_notify=SIGEV_THREAD;event.sigev_signo=a->sock;event.sigev_value.sival_ptr=(void*)cookie;
 a->err=-__syscall(SYS_mq_notify,a->mqd,&event);sem_post(&a->sem);
 /* A netlink cookie is one atomic datagram, not a stream MSG_WAITALL read. */
 if(!a->err){ssize_t n;do n=recv(a->sock,bytes,sizeof bytes,MSG_NOSIGNAL);while(n<0&&errno==EINTR);if(n==sizeof bytes&&bytes[31]==1){
 pthread_mutex_lock(&lock);close(a->sock);a->sock=-1;pthread_mutex_unlock(&lock);a->func(a->value);}}
 pthread_mutex_lock(&lock);if(a->sock>=0){close(a->sock);a->sock=-1;}a->next=finished;finished=a;pthread_cond_signal(&changed);pthread_mutex_unlock(&lock);return 0;
}
int mq_notify(mqd_t mqd,const struct sigevent *event){
 if(!event||event->sigev_notify!=SIGEV_THREAD)return syscall(SYS_mq_notify,mqd,event);
 if(!event->sigev_notify_function){errno=EINVAL;return -1;}
 struct moco_notify *a=calloc(1,sizeof *a);if(!a)return -1;
 a->mqd=mqd;a->func=event->sigev_notify_function;a->value=event->sigev_value;a->refs=2;sem_init(&a->sem,0,0);sem_init(&a->launch,0,0);
 pthread_attr_t attr;if(event->sigev_notify_attributes)attr=*event->sigev_notify_attributes;else pthread_attr_init(&attr);pthread_attr_setdetachstate(&attr,PTHREAD_CREATE_JOINABLE);
 sigset_t mask,old;sigfillset(&mask);pthread_sigmask(SIG_BLOCK,&mask,&old);
 pthread_mutex_lock(&lock);a->sock=socket(AF_NETLINK,SOCK_RAW|SOCK_CLOEXEC,0);int error=a->sock<0?errno:0;
 if(!error&&!started){error=pthread_create(&reaper,0,reap,0);if(!error)started=1;}
 if(!error){a->all_next=all;all=a;error=pthread_create(&a->thread,&attr,start,a);if(error)all=a->all_next;}
 if(error&&a->sock>=0){close(a->sock);a->sock=-1;}
 pthread_mutex_unlock(&lock);pthread_sigmask(SIG_SETMASK,&old,0);
 if(error){if(a->sock>=0)close(a->sock);sem_destroy(&a->sem);sem_destroy(&a->launch);free(a);errno=error;return -1;}
 sem_post(&a->launch);
 int cs;pthread_setcancelstate(PTHREAD_CANCEL_DISABLE,&cs);while(sem_wait(&a->sem)&&errno==EINTR){}
 error=a->err;sem_destroy(&a->sem);sem_destroy(&a->launch);release(a);pthread_setcancelstate(cs,0);if(error){errno=error;return -1;}return 0;
}
