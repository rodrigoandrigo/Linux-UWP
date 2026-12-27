/* SPDX-License-Identifier: GPL-2.0-or-later */
#define _GNU_SOURCE
#include <sys/ipc.h>
#include <sys/sem.h>
#include <sys/msg.h>
#include <sys/shm.h>
#include <sys/wait.h>
#include <sys/epoll.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <mqueue.h>
#include <signal.h>
#include <pthread.h>
#include <fcntl.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <time.h>
#define CHECK(x) do{if(!(x)){printf("M29 FAIL line=%d errno=%d: %s\n",__LINE__,errno,#x);exit(89);}}while(0)
union semun{int val;struct semid_ds* buf;unsigned short* array;};
static volatile sig_atomic_t received;static void handler(int sig){received=sig;}
static void child_ok(pid_t child){int status;CHECK(waitpid(child,&status,0)==child&&WIFEXITED(status)&&WEXITSTATUS(status)==0);}
static void signal_setup(void){struct sigaction sa={0};sa.sa_handler=handler;sigemptyset(&sa.sa_mask);CHECK(!sigaction(SIGUSR1,&sa,0));}
static struct timespec deadline(int ms){struct timespec t;CHECK(!clock_gettime(CLOCK_REALTIME,&t));t.tv_nsec+=(long)ms*1000000;while(t.tv_nsec>=1000000000){++t.tv_sec;t.tv_nsec-=1000000000;}return t;}
static int thread_sem;
static void* undo_worker(void* unused){(void)unused;struct sembuf op={0,-1,SEM_UNDO};CHECK(!semop(thread_sem,&op,1));return 0;}
static void semaphores(void){
 int sem=semget(IPC_PRIVATE,2,0600);CHECK(sem>=0);unsigned short values[2]={2,0},got[2]={0};union semun u={.array=values};CHECK(!semctl(sem,0,SETALL,u));u.array=got;CHECK(!semctl(sem,0,GETALL,u)&&got[0]==2&&got[1]==0);struct semid_ds stat;u.buf=&stat;CHECK(!semctl(sem,0,IPC_STAT,u)&&stat.sem_nsems==2&&stat.sem_perm.uid==getuid());
 struct sembuf atomic[2]={{0,-1,IPC_NOWAIT},{1,-1,IPC_NOWAIT}};errno=0;CHECK(semop(sem,atomic,2)==-1&&errno==EAGAIN&&semctl(sem,0,GETVAL)==2);struct timespec shortwait={0,1000000};struct sembuf op={1,-1,0};errno=0;CHECK(semtimedop(sem,&op,1,&shortwait)==-1&&errno==EAGAIN);
 pid_t child=fork();CHECK(child>=0);if(!child){struct sembuf undo={0,-1,SEM_UNDO};CHECK(!semop(sem,&undo,1)&&semctl(sem,0,GETVAL)==1);_exit(0);}child_ok(child);CHECK(semctl(sem,0,GETVAL)==2);
 child=fork();CHECK(child>=0);if(!child){thread_sem=sem;pthread_t worker;CHECK(!pthread_create(&worker,0,undo_worker,0)&&!pthread_join(worker,0));CHECK(semctl(sem,0,GETVAL)==1);_exit(0);}child_ok(child);CHECK(semctl(sem,0,GETVAL)==2);
 child=fork();CHECK(child>=0);if(!child){struct sembuf undo={0,-1,SEM_UNDO};CHECK(!semop(sem,&undo,1));union semun value={.val=3};CHECK(!semctl(sem,0,SETVAL,value));_exit(0);}child_ok(child);CHECK(semctl(sem,0,GETVAL)==3);
 child=fork();CHECK(child>=0);if(!child){usleep(20000);CHECK(semctl(sem,1,GETNCNT)==1);struct sembuf post={1,1,0};CHECK(!semop(sem,&post,1));_exit(0);}CHECK(!semop(sem,&op,1));CHECK(semctl(sem,1,GETPID)==getpid());child_ok(child);
 int undo_id=semget(IPC_PRIVATE,2,0600),ready[2],release[2];union semun initial={.val=2};CHECK(undo_id>=0&&!semctl(undo_id,0,SETVAL,initial)&&!pipe(ready)&&!pipe(release));child=fork();CHECK(child>=0);if(!child){struct sembuf adjust={0,-1,SEM_UNDO};struct sembuf cancel[2]={{1,1,SEM_UNDO},{1,-1,SEM_UNDO}};CHECK(!semop(undo_id,&adjust,1)&&!semop(undo_id,cancel,2)&&write(ready[1],"R",1)==1);char c;CHECK(read(release[0],&c,1)==1);_exit(0);}char c;CHECK(read(ready[0],&c,1)==1);struct sembuf post[2]={{0,1,0},{1,0,0}};CHECK(!semop(undo_id,post,2)&&write(release[1],"X",1)==1);child_ok(child);CHECK(semctl(undo_id,0,GETVAL)==3&&semctl(undo_id,0,GETPID)==child&&semctl(undo_id,1,GETPID)==getpid());CHECK(!semctl(undo_id,0,IPC_RMID));close(ready[0]);close(ready[1]);close(release[0]);close(release[1]);
 signal_setup();pid_t parent=getpid();child=fork();CHECK(child>=0);if(!child){usleep(20000);CHECK(!kill(parent,SIGUSR1));_exit(0);}received=0;errno=0;CHECK(semop(sem,&op,1)==-1&&errno==EINTR&&received==SIGUSR1);child_ok(child);
 child=fork();CHECK(child>=0);if(!child){usleep(20000);CHECK(!semctl(sem,0,IPC_RMID));_exit(0);}errno=0;CHECK(semop(sem,&op,1)==-1&&errno==EIDRM);child_ok(child);puts("M29 semaphores atomic ABI undo waiting timeout signals and removal PASS");
}
struct message{long type;char text[32];};
static void messages(void){
 int q=msgget(IPC_PRIVATE,0600);CHECK(q>=0);struct message m={.type=4,.text="four"},r;CHECK(!msgsnd(q,&m,5,0));m.type=2;strcpy(m.text,"two");CHECK(!msgsnd(q,&m,4,0));CHECK(msgrcv(q,&r,32,-4,IPC_NOWAIT)==4&&r.type==2&&!strcmp(r.text,"two"));errno=0;CHECK(msgrcv(q,&r,1,0,IPC_NOWAIT)==-1&&errno==E2BIG);CHECK(msgrcv(q,&r,1,0,IPC_NOWAIT|MSG_NOERROR)==1&&r.type==4&&r.text[0]=='f');errno=0;CHECK(msgrcv(q,&r,32,0,IPC_NOWAIT)==-1&&errno==ENOMSG);
 pid_t child=fork();CHECK(child>=0);if(!child){usleep(20000);m.type=7;strcpy(m.text,"child");CHECK(!msgsnd(q,&m,6,0));_exit(0);}CHECK(msgrcv(q,&r,32,7,0)==6&&!strcmp(r.text,"child"));struct msqid_ds stat;CHECK(!msgctl(q,IPC_STAT,&stat)&&stat.msg_lspid==child&&stat.msg_lrpid==getpid()&&stat.msg_qnum==0);child_ok(child);
 CHECK(!msgctl(q,IPC_STAT,&stat));stat.msg_qbytes=8;CHECK(!msgctl(q,IPC_SET,&stat));m.type=1;memset(m.text,'x',8);CHECK(!msgsnd(q,&m,8,0));child=fork();CHECK(child>=0);if(!child){usleep(20000);CHECK(msgrcv(q,&r,32,0,0)==8);_exit(0);}CHECK(!msgsnd(q,&m,8,0));child_ok(child);CHECK(msgrcv(q,&r,32,0,IPC_NOWAIT)==8);
 errno=0;CHECK(msgsnd(q,(void*)-1,4,IPC_NOWAIT)==-1&&errno==EFAULT);signal_setup();pid_t parent=getpid();child=fork();CHECK(child>=0);if(!child){usleep(20000);CHECK(!kill(parent,SIGUSR1));_exit(0);}received=0;errno=0;CHECK(msgrcv(q,&r,32,0,0)==-1&&errno==EINTR&&received==SIGUSR1);child_ok(child);CHECK(!msgctl(q,IPC_RMID,0));puts("M29 messages type selection truncation native PIDs wait and EINTR PASS");
}
static int* shared;static void* shm_worker(void* p){(void)p;shared[1]=2902;return 0;}
static void readonly_fault(int sig){_exit(sig==SIGSEGV?0:1);}
static void shared_memory(void){
 int id=shmget(IPC_PRIVATE,8192,0600);CHECK(id>=0);shared=shmat(id,0,0);CHECK(shared!=(void*)-1&&shared[0]==0);shared[0]=2901;struct shmid_ds stat;CHECK(!shmctl(id,IPC_STAT,&stat)&&stat.shm_segsz==8192&&stat.shm_nattch==1&&stat.shm_cpid==getpid());
 pthread_t th;CHECK(!pthread_create(&th,0,shm_worker,0)&&!pthread_join(th,0)&&shared[1]==2902);
 pid_t child=fork();CHECK(child>=0);if(!child){CHECK(shared[0]==2901);CHECK(!shmctl(id,IPC_STAT,&stat)&&stat.shm_nattch==2);shared[0]=2903;CHECK(!shmdt(shared));_exit(0);}child_ok(child);CHECK(shared[0]==2903&&!shmctl(id,IPC_STAT,&stat)&&stat.shm_nattch==1);
 child=fork();CHECK(child>=0);if(!child)_exit(0);child_ok(child);CHECK(!shmctl(id,IPC_STAT,&stat)&&stat.shm_nattch==1&&stat.shm_lpid==child);
 child=fork();CHECK(child>=0);if(!child){int* ro=shmat(id,0,SHM_RDONLY);CHECK(ro!=(void*)-1&&ro[0]==2903);struct sigaction sa={0};sa.sa_handler=readonly_fault;CHECK(!sigaction(SIGSEGV,&sa,0));*ro=1;_exit(3);}child_ok(child);
 CHECK(!shmctl(id,IPC_RMID,0));int* second=shmat(id,0,0);CHECK(second!=(void*)-1&&second[0]==2903);CHECK(!shmdt(second)&&!shmdt(shared));errno=0;CHECK(shmctl(id,IPC_STAT,&stat)==-1&&(errno==EINVAL||errno==EIDRM));puts("M29 SHM real backing pthread fork counts readonly RMID and detach PASS");
}
static void mq_queues(void){
 struct mq_attr attr={.mq_maxmsg=3,.mq_msgsize=32},got;mq_unlink("/m29-queue");mqd_t q=mq_open("/m29-queue",O_CREAT|O_EXCL|O_RDWR|O_NONBLOCK,0600,&attr);CHECK(q>=0);errno=0;CHECK(mq_open("/m29-queue",O_CREAT|O_EXCL|O_RDWR,0600,&attr)==-1&&errno==EEXIST);CHECK(!mq_getattr(q,&got)&&got.mq_maxmsg==3&&got.mq_msgsize==32&&got.mq_flags==O_NONBLOCK);
 int ep=epoll_create1(0);struct epoll_event e={.events=EPOLLIN,.data.u64=29};CHECK(ep>=0&&!epoll_ctl(ep,EPOLL_CTL_ADD,q,&e)&&!epoll_wait(ep,&e,1,0));CHECK(!mq_send(q,"low",4,1)&&!mq_send(q,"first",6,8)&&!mq_send(q,"second",7,8));errno=0;CHECK(mq_send(q,"full",5,1)==-1&&errno==EAGAIN);CHECK(epoll_wait(ep,&e,1,0)==1&&e.data.u64==29);char text[32];unsigned priority;errno=0;CHECK(syscall(SYS_mq_timedreceive,q,(void*)-1,32,&priority,0)==-1&&errno==EFAULT);CHECK(mq_receive(q,text,32,&priority)==6&&!strcmp(text,"first")&&priority==8);CHECK(mq_receive(q,text,32,&priority)==7&&!strcmp(text,"second"));CHECK(mq_receive(q,text,32,&priority)==4&&!strcmp(text,"low")&&priority==1);errno=0;CHECK(mq_receive(q,text,32,0)==-1&&errno==EAGAIN);
 attr.mq_flags=0;CHECK(!mq_setattr(q,&attr,&got)&&got.mq_flags==O_NONBLOCK);struct timespec t=deadline(5);errno=0;CHECK(mq_timedreceive(q,text,32,0,&t)==-1&&errno==ETIMEDOUT);
 pid_t child=fork();CHECK(child>=0);if(!child){usleep(20000);CHECK(!mq_send(q,"wakeup",7,3));_exit(0);}CHECK(mq_receive(q,text,32,&priority)==7&&!strcmp(text,"wakeup"));child_ok(child);
 for(int i=0;i<3;++i)CHECK(!mq_send(q,"fill",5,0));child=fork();CHECK(child>=0);if(!child){usleep(20000);CHECK(mq_receive(q,text,32,0)==5);_exit(0);}CHECK(!mq_send(q,"sender",7,0));child_ok(child);for(int i=0;i<3;++i)CHECK(mq_receive(q,text,32,0)>0);
 signal_setup();pid_t parent=getpid();child=fork();CHECK(child>=0);if(!child){usleep(20000);CHECK(!kill(parent,SIGUSR1));_exit(0);}received=0;errno=0;CHECK(mq_receive(q,text,32,0)==-1&&errno==EINTR&&received==SIGUSR1);child_ok(child);
 CHECK(!mq_unlink("/m29-queue"));errno=0;CHECK(mq_open("/m29-queue",O_RDWR)==-1&&errno==ENOENT);CHECK(!mq_send(q,"unlinked",9,0)&&mq_receive(q,text,32,0)==9);CHECK(!mq_close(q)&&!close(ep));puts("M29 POSIX queues priorities FIFO attributes nonblock epoll deadlines fork unlink PASS");
}
static void notifications(void){
 mq_unlink("/m29-notify");struct mq_attr attr={.mq_maxmsg=3,.mq_msgsize=32};mqd_t q=mq_open("/m29-notify",O_CREAT|O_RDWR,0600,&attr),other=mq_open("/m29-notify",O_RDWR);CHECK(q>=0&&other>=0);sigset_t set,old;sigemptyset(&set);sigaddset(&set,SIGRTMIN);CHECK(!sigprocmask(SIG_BLOCK,&set,&old));struct sigevent event={.sigev_notify=SIGEV_SIGNAL,.sigev_signo=SIGRTMIN,.sigev_value.sival_int=2929};CHECK(!mq_notify(q,&event));errno=0;CHECK(mq_notify(other,&event)==-1&&errno==EBUSY);CHECK(!mq_send(other,"notify",7,0));siginfo_t info;CHECK(sigwaitinfo(&set,&info)==SIGRTMIN&&info.si_code==SI_MESGQ&&info.si_value.sival_int==2929&&info.si_pid==getpid());char text[32];CHECK(mq_receive(q,text,32,0)==7);
 CHECK(!mq_notify(q,&event));pid_t child=fork();CHECK(child>=0);if(!child){usleep(20000);CHECK(!mq_send(other,"reader",7,0));_exit(0);}CHECK(mq_receive(q,text,32,0)==7);child_ok(child);struct timespec zero={0};errno=0;CHECK(sigtimedwait(&set,&info,&zero)==-1&&errno==EAGAIN);CHECK(!mq_send(other,"next",5,0));CHECK(sigwaitinfo(&set,&info)==SIGRTMIN&&info.si_code==SI_MESGQ);CHECK(mq_receive(q,text,32,0)==5);
 CHECK(!mq_notify(q,&event)&&!mq_notify(q,0)&&!mq_notify(other,&event));CHECK(!mq_close(q));CHECK(!mq_notify(other,&event));CHECK(!mq_notify(other,0));CHECK(!mq_close(other)&&!mq_unlink("/m29-notify"));CHECK(!sigprocmask(SIG_SETMASK,&old,0));puts("M29 native POSIX queue signal notification ownership oneshot close cancellation PASS");
}
static void lifecycle(void){
 mq_unlink("/m29-exec");struct mq_attr attr={.mq_maxmsg=2,.mq_msgsize=32};mqd_t q=mq_open("/m29-exec",O_CREAT|O_RDWR,0600,&attr);int id=shmget(IPC_PRIVATE,4096,0600),sem=semget(IPC_PRIVATE,1,0600);CHECK(q>=0&&id>=0&&sem>=0);void* address=shmat(id,0,0);CHECK(address!=(void*)-1);union semun u={.val=1};CHECK(!semctl(sem,0,SETVAL,u));pid_t child=fork();CHECK(child>=0);if(!child){struct sembuf undo={0,-1,SEM_UNDO};CHECK(!semop(sem,&undo,1));char a[20],b[20],c[20];snprintf(a,sizeof a,"%d",q);snprintf(b,sizeof b,"%d",id);snprintf(c,sizeof c,"%d",sem);char* args[]={"/home/apps/m29-ipc/program","after-exec",a,b,c,0};execv(args[0],args);_exit(90);}child_ok(child);CHECK(semctl(sem,0,GETVAL)==1);struct shmid_ds stat;CHECK(!shmctl(id,IPC_STAT,&stat)&&stat.shm_nattch==1);CHECK(!shmdt(address)&&!shmctl(id,IPC_RMID,0)&&!semctl(sem,0,IPC_RMID)&&!mq_close(q)&&!mq_unlink("/m29-exec"));puts("M29 exec detaches SHM closes mqueue and retains SEM_UNDO until exit PASS");
}
int main(int argc,char** argv){setvbuf(stdout,0,_IONBF,0);if(argc>1&&!strcmp(argv[1],"after-exec")){struct mq_attr attr;struct shmid_ds stat;errno=0;CHECK(mq_getattr(atoi(argv[2]),&attr)==-1&&errno==EBADF);CHECK(!shmctl(atoi(argv[3]),IPC_STAT,&stat)&&stat.shm_nattch==1);CHECK(semctl(atoi(argv[4]),0,GETVAL)==0);return 0;}CHECK(argc==2);if(!strcmp(argv[1],"sem"))semaphores();else if(!strcmp(argv[1],"msg"))messages();else if(!strcmp(argv[1],"shm"))shared_memory();else if(!strcmp(argv[1],"mq"))mq_queues();else if(!strcmp(argv[1],"notify"))notifications();else if(!strcmp(argv[1],"lifecycle"))lifecycle();else CHECK(0);puts("M29 IPC PASS");return 0;}
