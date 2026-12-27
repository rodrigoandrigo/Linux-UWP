#define _GNU_SOURCE
#include <sys/ipc.h>
#include <sys/sem.h>
#include <sys/msg.h>
#include <sys/shm.h>
#include <sys/wait.h>
#include <sys/syscall.h>
#include <sys/stat.h>
#include <sched.h>
#include <mqueue.h>
#include <signal.h>
#include <pthread.h>
#include <semaphore.h>
#include <fcntl.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <stdint.h>
#include <sys/socket.h>
#define CHECK(x) do{if(!(x)){printf("M30 FAIL line=%d errno=%d: %s\n",__LINE__,errno,#x);exit(90);}}while(0)
union semun{int val;struct semid_ds* buf;unsigned short* array;};
static void child_ok(pid_t p){int s;CHECK(waitpid(p,&s,0)==p&&WIFEXITED(s)&&!WEXITSTATUS(s));}
static int nsfd(void){int fd=open("/proc/self/ns/ipc",O_RDONLY|O_CLOEXEC);CHECK(fd>=0);return fd;}
static void name(char *out){ssize_t n=readlink("/proc/self/ns/ipc",out,63);CHECK(n>0);out[n]=0;}
static void namespaces(void){
 const key_t key=0x303001;int old=nsfd(),sem=semget(key,1,IPC_CREAT|IPC_EXCL|0600),msg=msgget(key,IPC_CREAT|IPC_EXCL|0600),shm=shmget(key,4096,IPC_CREAT|IPC_EXCL|0600);CHECK(sem>=0&&msg>=0&&shm>=0);union semun u={.val=2};CHECK(!semctl(sem,0,SETVAL,u));struct sembuf op={0,-1,SEM_UNDO};CHECK(!semop(sem,&op,1));int *data=shmat(shm,0,0);CHECK(data!=(void*)-1);*data=3030;
 struct mq_attr attr={.mq_maxmsg=3,.mq_msgsize=32};mqd_t q=mq_open("/m30-ns",O_CREAT|O_EXCL|O_RDWR,0600,&attr);CHECK(q>=0);char before[64],after[64];name(before);CHECK(!unshare(CLONE_NEWIPC));name(after);CHECK(strcmp(before,after));int fresh=nsfd();errno=0;CHECK(semget(key,0,0)==-1&&errno==ENOENT);errno=0;CHECK(msgget(key,0)==-1&&errno==ENOENT);errno=0;CHECK(shmget(key,0,0)==-1&&errno==ENOENT);errno=0;CHECK(mq_open("/m30-ns",O_RDWR)==-1&&errno==ENOENT);CHECK(*data==3030);
 int own=semget(key,1,IPC_CREAT|IPC_EXCL|0600);CHECK(own>=0);u.val=9;CHECK(!semctl(own,0,SETVAL,u));CHECK(!mq_send(q,"old-fd",7,0));char text[32];CHECK(mq_receive(q,text,32,0)==7&&!strcmp(text,"old-fd"));CHECK(!shmdt(data));CHECK(!setns(old,CLONE_NEWIPC));name(after);CHECK(!strcmp(before,after)&&semctl(sem,0,GETVAL)==2);struct shmid_ds stat;CHECK(!shmctl(shm,IPC_STAT,&stat)&&!stat.shm_nattch);CHECK(!semctl(sem,0,IPC_RMID)&&!msgctl(msg,IPC_RMID,0)&&!shmctl(shm,IPC_RMID,0));CHECK(!mq_unlink("/m30-ns")&&!mq_close(q));CHECK(!setns(fresh,0)&&semctl(own,0,GETVAL)==9&&!semctl(own,0,IPC_RMID));CHECK(!setns(old,0));CHECK(!close(old)&&!close(fresh));puts("M30 namespaces keys queues inherited fd SHM detach SEM_UNDO and setns PASS");
}
static void clone_namespace(void){
 const key_t key=0x303002;int sem=semget(key,1,IPC_CREAT|IPC_EXCL|0600);CHECK(sem>=0);int root=nsfd();pid_t p=syscall(SYS_clone,CLONE_NEWIPC|SIGCHLD,0,0,0,0);CHECK(p>=0);if(!p){errno=0;CHECK(semget(key,0,0)==-1&&errno==ENOENT);int own=semget(key,1,IPC_CREAT|IPC_EXCL|0600);CHECK(own>=0&&!setns(root,CLONE_NEWIPC)&&semget(key,0,0)==sem);_exit(0);}child_ok(p);CHECK(semget(key,0,0)==sem);
 p=fork();CHECK(p>=0);if(!p){CHECK(!unshare(CLONE_NEWIPC));int own=semget(key,1,IPC_CREAT|0600);union semun v={.val=30};CHECK(own>=0&&!semctl(own,0,SETVAL,v));int retained=open("/proc/self/ns/ipc",O_RDONLY);CHECK(retained>=0);char number[20],identity[64];snprintf(number,sizeof number,"%d",retained);name(identity);char* args[]={"/home/apps/m30-ipc/program","after-exec",number,identity,0};execv(args[0],args);_exit(91);}child_ok(p);
 errno=0;CHECK(unshare(CLONE_NEWNET)==-1&&errno==EINVAL);errno=0;CHECK(setns(root,CLONE_NEWNET)==-1&&errno==EINVAL);errno=0;CHECK(setns(-1,CLONE_NEWIPC)==-1&&errno==EBADF);int fd=open("/home/apps/m30-ipc/program",O_RDONLY);CHECK(fd>=0);errno=0;CHECK(setns(fd,CLONE_NEWIPC)==-1&&errno==EINVAL);CHECK(!close(fd)&&!close(root)&&!semctl(sem,0,IPC_RMID));puts("M30 raw clone CLONE_NEWIPC inheritance isolation and negative flags PASS");
}
static void handles(void){
 int root=nsfd();struct stat a,b;CHECK(!fstat(root,&a));int copy=dup(root);CHECK(copy>=0&&!unshare(CLONE_NEWIPC));int other=nsfd();CHECK(!fstat(other,&b)&&a.st_ino!=b.st_ino);CHECK(!close(root)&&!setns(copy,0));char target[64];name(target);CHECK(strstr(target,"ipc:[")==target);pid_t p=fork();CHECK(p>=0);if(!p){CHECK(!setns(other,0));char path[64];snprintf(path,sizeof path,"/proc/%d/ns/ipc",getppid());int parent=open(path,O_RDONLY);CHECK(parent>=0&&!setns(parent,0));_exit(0);}child_ok(p);CHECK(!close(other)&&!close(copy));for(int i=0;i<70;++i){CHECK(!unshare(CLONE_NEWIPC));int fd=nsfd();CHECK(!setns(fd,0)&&!close(fd));}CHECK(!unshare(CLONE_NEWIPC));int orphan=shmget(IPC_PRIVATE,4096,0600);CHECK(orphan>=0);void* mapping=shmat(orphan,0,0);CHECK(mapping!=(void*)-1&&!shmctl(orphan,IPC_RMID,0)&&!unshare(CLONE_NEWIPC)&&!shmdt(mapping));puts("M30 namespace nsfs descriptor dup inode proc PID paths lifetime stress PASS");
}
static sem_t done;static volatile int count,errors;static pid_t main_tid;static int expected_sem,rearming,target_count;static mqd_t callback_queue;static __thread int tls=71;
static void callback(union sigval value){
 if(syscall(SYS_gettid)==main_tid||tls!=71||value.sival_int!=3030)__atomic_fetch_or(&errors,1,__ATOMIC_SEQ_CST);tls=99;if(expected_sem){int s=semget(0x303003,0,0);if(s<0||semctl(s,0,GETVAL)!=expected_sem)__atomic_fetch_or(&errors,8,__ATOMIC_SEQ_CST);}sigset_t mask;pthread_sigmask(SIG_SETMASK,0,&mask);if(!sigismember(&mask,SIGUSR1))__atomic_fetch_or(&errors,2,__ATOMIC_SEQ_CST);pthread_attr_t attr;void* address;size_t size;if(pthread_getattr_np(pthread_self(),&attr)||pthread_attr_getstack(&attr,&address,&size)||size<65536)__atomic_fetch_or(&errors,4,__ATOMIC_SEQ_CST);pthread_attr_destroy(&attr);__atomic_add_fetch(&count,1,__ATOMIC_SEQ_CST);
 if(rearming){char text[32];if(mq_receive(callback_queue,text,32,0)<0)__atomic_fetch_or(&errors,16,__ATOMIC_SEQ_CST);if(count<target_count){struct sigevent e={.sigev_notify=SIGEV_THREAD,.sigev_notify_function=callback,.sigev_value.sival_int=3030};if(mq_notify(callback_queue,&e))__atomic_fetch_or(&errors,32,__ATOMIC_SEQ_CST);}}
 sem_post(&done);
}
static mqd_t create_queue(const char* name){struct mq_attr a={.mq_maxmsg=4,.mq_msgsize=32};mq_unlink(name);mqd_t q=mq_open(name,O_CREAT|O_RDWR,0600,&a);CHECK(q>=0);return q;}
static struct sigevent event(pthread_attr_t* attr){struct sigevent e={.sigev_notify=SIGEV_THREAD,.sigev_notify_function=callback,.sigev_notify_attributes=attr,.sigev_value.sival_int=3030};return e;}
static void callbacks(int stress){
 main_tid=syscall(SYS_gettid);CHECK(!sem_init(&done,0,0));int queue_ns=nsfd();mqd_t q=create_queue("/m30-thread");pthread_attr_t attr;CHECK(!pthread_attr_init(&attr)&&!pthread_attr_setstacksize(&attr,131072)&&!pthread_attr_setdetachstate(&attr,PTHREAD_CREATE_DETACHED));struct sigevent e=event(&attr);char text[32];int loops=stress?110:3;
 for(int i=0;i<loops;++i){if(!stress){CHECK(!unshare(CLONE_NEWIPC));int s=semget(0x303003,1,IPC_CREAT|0600);expected_sem=40+i;union semun v={.val=expected_sem};CHECK(s>=0&&!semctl(s,0,SETVAL,v));}if(!stress)puts("M30 register begin");CHECK(!mq_notify(q,&e));if(!stress)puts("M30 registered");CHECK(!mq_send(q,"callback",9,0));if(!stress)puts("M30 sent");CHECK(!sem_wait(&done));CHECK(count==i+1&&!errors);CHECK(mq_receive(q,text,32,0)==9);}
 CHECK(!mq_send(q,"oneshot",8,0)&&mq_receive(q,text,32,0)==8);usleep(10000);CHECK(count==loops);
 if(!stress){rearming=1;target_count=count+3;callback_queue=q;CHECK(!mq_notify(q,&e));for(int i=0;i<3;++i){CHECK(!mq_send(q,"rearm",6,0)&&!sem_wait(&done)&&!errors);}CHECK(count==target_count);rearming=0;}
 CHECK(!setns(queue_ns,CLONE_NEWIPC)&&!close(queue_ns)&&!mq_close(q)&&!mq_unlink("/m30-thread")&&!sem_destroy(&done));pthread_attr_destroy(&attr);puts(stress?"M30 110 notifications joinable helper/reaper task and fd recycling PASS":"M30 SIGEV_THREAD actual pthread TLS mask custom attributes and oneshot PASS");
}
static void cancellation(void){
 main_tid=syscall(SYS_gettid);CHECK(!sem_init(&done,0,0));mqd_t q=create_queue("/m30-cancel"),other=mq_open("/m30-cancel",O_RDWR);CHECK(other>=0);struct sigevent e=event(0);int nl=socket(AF_NETLINK,SOCK_RAW|SOCK_CLOEXEC,0);CHECK(nl>=0);struct sigevent raw={.sigev_notify=SIGEV_THREAD,.sigev_signo=nl,.sigev_value.sival_ptr=(void*)-1};errno=0;CHECK(syscall(SYS_mq_notify,q,&raw)==-1&&errno==EFAULT);CHECK(!close(nl));CHECK(!mq_notify(q,&e));errno=0;CHECK(mq_notify(other,&e)==-1&&errno==EBUSY);CHECK(!mq_notify(q,0));usleep(10000);CHECK(!count);CHECK(!mq_notify(q,&e)&&!mq_close(other));usleep(10000);CHECK(!count);CHECK(!mq_notify(q,&e));pid_t parent=getpid();(void)parent;CHECK(!mq_close(q));usleep(10000);CHECK(!count);CHECK(!mq_unlink("/m30-cancel"));
 for(int i=0;i<80;++i){errno=0;CHECK(mq_notify(-1,&e)==-1&&errno==EBADF);}CHECK(!sem_destroy(&done));puts("M30 SIGEV_THREAD EBUSY unregister close failure cleanup no callback PASS");
}
int main(int argc,char** argv){setvbuf(stdout,0,_IONBF,0);if(argc==4&&!strcmp(argv[1],"after-exec")){char actual[64];name(actual);CHECK(!strcmp(actual,argv[3]));int s=semget(0x303002,0,0);CHECK(s>=0&&semctl(s,0,GETVAL)==30&&!setns(atoi(argv[2]),0));return 0;}CHECK(argc==2);if(!strcmp(argv[1],"ns"))namespaces();else if(!strcmp(argv[1],"clone"))clone_namespace();else if(!strcmp(argv[1],"handles"))handles();else if(!strcmp(argv[1],"callback"))callbacks(0);else if(!strcmp(argv[1],"stress"))callbacks(1);else if(!strcmp(argv[1],"cancel"))cancellation();else CHECK(0);puts("M30 IPC PASS");return 0;}
