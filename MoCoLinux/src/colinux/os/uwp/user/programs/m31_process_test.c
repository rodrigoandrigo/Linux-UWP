#define _GNU_SOURCE
#include <pthread.h>
#include <semaphore.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <signal.h>
#include <sched.h>
#include <mqueue.h>
#include <dlfcn.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#define CHECK(x) do{if(!(x)){printf("M31 FAIL line=%d errno=%d: %s\n",__LINE__,errno,#x);exit(91);}}while(0)
#define PROGRAM "/home/apps/m31-process/program"
static __thread int tls=71;
extern int needed_access(int) __attribute__((weak));
int plugin_ctor_count;
static int (*late_access)(int);
static int threads(void){DIR*d=opendir("/proc/self/task");CHECK(d);int n=0;struct dirent*e;while((e=readdir(d)))if(e->d_name[0]!='.')++n;CHECK(!closedir(d));return n;}
static void child_ok(pid_t p,int code){int s;CHECK(waitpid(p,&s,0)==p&&WIFEXITED(s)&&WEXITSTATUS(s)==code);}
static pthread_mutex_t mutex=PTHREAD_MUTEX_INITIALIZER,atlock=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t changed=PTHREAD_COND_INITIALIZER;
static int ready,stop,prepared,parent_hooks,child_hooks;
static volatile int progress;
static sem_t entered,release_sem;
static void prepare(void){CHECK(!pthread_mutex_lock(&atlock));++prepared;}
static void parent_hook(void){++parent_hooks;CHECK(!pthread_mutex_unlock(&atlock));}
static void child_hook(void){++child_hooks;CHECK(!pthread_mutex_unlock(&atlock));}
static void* waiting_worker(void* unused){(void)unused;tls=99;CHECK(!pthread_mutex_lock(&mutex));++ready;CHECK(!pthread_cond_broadcast(&changed));while(!stop)CHECK(!pthread_cond_wait(&changed,&mutex));CHECK(tls==99);CHECK(!pthread_mutex_unlock(&mutex));return 0;}
static void launch(pthread_t* t){for(int i=0;i<2;++i)CHECK(!pthread_create(t+i,0,waiting_worker,0));CHECK(!pthread_mutex_lock(&mutex));while(ready!=2)CHECK(!pthread_cond_wait(&changed,&mutex));CHECK(!pthread_mutex_unlock(&mutex));}
static void finish(pthread_t* t){CHECK(!pthread_mutex_lock(&mutex));stop=1;CHECK(!pthread_cond_broadcast(&changed)&&!pthread_mutex_unlock(&mutex));for(int i=0;i<2;++i)CHECK(!pthread_join(t[i],0));}
static void* fresh(void* value){CHECK(tls==71);return value;}
static void fresh_thread(void){pthread_t t;void* result;CHECK(!pthread_create(&t,0,fresh,(void*)31)&&!pthread_join(t,&result)&&result==(void*)31);}
static void fork_main(void){
 CHECK(!pthread_atfork(prepare,parent_hook,child_hook));pthread_t t[2];launch(t);int* shared=mmap(0,4096,PROT_READ|PROT_WRITE,MAP_SHARED|MAP_ANONYMOUS,-1,0);CHECK(shared!=MAP_FAILED);*shared=0;
 if(needed_access){CHECK(needed_access(131)==31);void*h=dlopen("/home/apps/m31-process/liblate.so",RTLD_NOW|RTLD_LOCAL);CHECK(h);late_access=dlsym(h,"plugin_access");CHECK(late_access&&late_access(231)==71);}
 pid_t parent=getpid();for(int i=0;i<5;++i){pid_t p=fork();CHECK(p>=0);if(!p){CHECK(getpid()==syscall(SYS_gettid)&&getppid()==parent&&threads()==1&&tls==71&&child_hooks==1);CHECK(!pthread_mutex_lock(&atlock)&&!pthread_mutex_unlock(&atlock));char* text=malloc(4096);CHECK(text);memset(text,31,4096);free(text);if(needed_access){CHECK(needed_access(999)==131&&late_access(999)==231);}fresh_thread();++*shared;_exit(0);}child_ok(p,0);CHECK(parent_hooks==i+1&&prepared==i+1&&*shared==i+1&&tls==71&&threads()==3);if(needed_access)CHECK(needed_access(-1)==131&&late_access(-1)==231);}
 finish(t);CHECK(threads()==1&&!munmap(shared,4096));puts("M31 leader fork atfork allocator pthread/TLS private/shared snapshots PASS");
}
static pid_t worker_child,parent_pid;static void* fork_worker(void* unused){(void)unused;tls=731;sigset_t set;sigemptyset(&set);sigaddset(&set,SIGUSR2);CHECK(!pthread_sigmask(SIG_BLOCK,&set,0));pid_t p=fork();CHECK(p>=0);if(!p){sigset_t mask;CHECK(tls==731&&getppid()==parent_pid&&getpid()==syscall(SYS_gettid)&&threads()==1);CHECK(!pthread_sigmask(SIG_SETMASK,0,&mask)&&sigismember(&mask,SIGUSR2));fresh_thread();_exit(7);}worker_child=p;CHECK(!sem_post(&entered)&&!sem_wait(&release_sem));return 0;}
static void fork_secondary(void){parent_pid=getpid();CHECK(!sem_init(&entered,0,0)&&!sem_init(&release_sem,0,0));pthread_t t;CHECK(!pthread_create(&t,0,fork_worker,0)&&!sem_wait(&entered));child_ok(worker_child,7);CHECK(!sem_post(&release_sem)&&!pthread_join(t,0)&&tls==71&&threads()==1);puts("M31 worker fork sole survivor inherited mask TLS group PPID and cross-thread wait PASS");}
static int keep_fd,closed_fd,exec_pid,exec_parent,pipefd[2];static char expected_ns[64];
static void namespace_name(char* out){ssize_t n=readlink("/proc/self/ns/ipc",out,63);CHECK(n>0);out[n]=0;}
static void signal_handler(int n){(void)n;}
static void setup_exec(void){exec_pid=getpid();exec_parent=getppid();namespace_name(expected_ns);CHECK(!pipe(pipefd));keep_fd=open("/home/m31-retained",O_CREAT|O_TRUNC|O_RDWR,0600);closed_fd=open("/home/m31-cloexec",O_CREAT|O_TRUNC|O_RDWR|O_CLOEXEC,0600);CHECK(keep_fd>=0&&closed_fd>=0&&write(keep_fd,"retained",8)==8);struct sigaction sa={0};sa.sa_handler=signal_handler;CHECK(!sigaction(SIGUSR1,&sa,0));sa.sa_handler=SIG_IGN;CHECK(!sigaction(SIGWINCH,&sa,0));sigset_t set;sigemptyset(&set);sigaddset(&set,SIGUSR2);sigaddset(&set,SIGRTMIN);CHECK(!sigprocmask(SIG_BLOCK,&set,0));union sigval v={.sival_int=3131};CHECK(!sigqueue(getpid(),SIGRTMIN,v));}
static void exec_now(void){char pid[24],parent[24],kept[24],closed[24];snprintf(pid,sizeof pid,"%d",exec_pid);snprintf(parent,sizeof parent,"%d",exec_parent);snprintf(kept,sizeof kept,"%d",keep_fd);snprintf(closed,sizeof closed,"%d",closed_fd);char* args[]={PROGRAM,"after-exec",pid,parent,kept,closed,expected_ns,0};execv(PROGRAM,args);CHECK(0);}
static void* exec_worker(void* unused){(void)unused;tls=999;CHECK(!sem_wait(&release_sem));CHECK(!unshare(CLONE_NEWIPC));namespace_name(expected_ns);exec_now();return 0;}
static void* pipe_worker(void* unused){(void)unused;char c;CHECK(read(pipefd[0],&c,1)==1);return 0;}
static void exec_group(int worker,int deadleader){setup_exec();CHECK(!sem_init(&release_sem,0,0));pthread_t a,b;CHECK(!pthread_create(&b,0,pipe_worker,0));if(worker){CHECK(!pthread_create(&a,0,exec_worker,0)&&!sem_post(&release_sem));if(deadleader)pthread_exit(0);char c;CHECK(read(pipefd[0],&c,1)==1);}else{CHECK(!pthread_create(&a,0,waiting_worker,0));exec_now();}CHECK(0);}
static void after_exec(char** argv){char actual_ns[64];namespace_name(actual_ns);CHECK(!strcmp(actual_ns,argv[6]));CHECK(getpid()==atoi(argv[2])&&syscall(SYS_gettid)==getpid()&&getppid()==atoi(argv[3])&&threads()==1&&tls==71);int kept=atoi(argv[4]),closed=atoi(argv[5]);CHECK(fcntl(kept,F_GETFD)>=0);errno=0;CHECK(fcntl(closed,F_GETFD)==-1&&errno==EBADF);char text[9]={0};CHECK(pread(kept,text,8,0)==8&&!strcmp(text,"retained"));struct sigaction sa;CHECK(!sigaction(SIGUSR1,0,&sa)&&sa.sa_handler==SIG_DFL);CHECK(!sigaction(SIGWINCH,0,&sa)&&sa.sa_handler==SIG_IGN);sigset_t mask,set;CHECK(!sigprocmask(SIG_SETMASK,0,&mask)&&sigismember(&mask,SIGUSR2));sigemptyset(&set);sigaddset(&set,SIGRTMIN);siginfo_t info;CHECK(sigwaitinfo(&set,&info)==SIGRTMIN&&info.si_value.sival_int==3131);fresh_thread();CHECK(threads()==1);puts("M31 exec one thread original PID PPID descriptors mask signals TLS and new pthread PASS");puts("M31 PROCESS PASS");}
static void exec_secondary(void){pid_t p=fork();CHECK(p>=0);if(!p)exec_group(1,0);child_ok(p,0);exec_group(1,0);}
static void* spin(void* unused){(void)unused;for(int i=0;i<60;++i){__atomic_add_fetch(&progress,1,__ATOMIC_SEQ_CST);CHECK(!sched_yield());}return 0;}
static void failed_exec(void){pthread_t t[2];for(int i=0;i<2;++i)CHECK(!pthread_create(t+i,0,spin,0));errno=0;char* args[]={"/missing",0};CHECK(execv(args[0],args)==-1&&errno==ENOENT);errno=0;CHECK(syscall(SYS_execve,PROGRAM,(void*)-1,0)==-1&&errno==EFAULT);char* many[40];for(int i=0;i<39;++i)many[i]="x";many[39]=0;errno=0;CHECK(execv(PROGRAM,many)==-1&&errno==E2BIG);for(int i=0;i<2;++i)CHECK(!pthread_join(t[i],0));CHECK(progress==120&&threads()==1);puts("M31 failed exec preserves sibling execution and process state PASS");}
static sem_t notified;static volatile int callback_count;static int callback_forks;
static void notify(union sigval v){CHECK(v.sival_int==31&&tls==71);if(callback_forks){pid_t p=fork();CHECK(p>=0);if(!p){CHECK(getpid()==syscall(SYS_gettid)&&threads()==1);_exit(23);}child_ok(p,23);}++callback_count;sem_post(&notified);}
static mqd_t queue(const char* name){struct mq_attr a={.mq_maxmsg=2,.mq_msgsize=32};mq_unlink(name);mqd_t q=mq_open(name,O_CREAT|O_RDWR,0600,&a);CHECK(q>=0);return q;}
static struct sigevent event(void){struct sigevent e={.sigev_notify=SIGEV_THREAD,.sigev_notify_function=notify,.sigev_value.sival_int=31};return e;}
static void mq_fork(int from_callback){CHECK(!sem_init(&notified,0,0));mqd_t q=queue("/m31-parent");struct sigevent e=event();CHECK(!mq_notify(q,&e));char text[32];if(!from_callback){for(int i=0;i<3;++i){pid_t p=fork();CHECK(p>=0);if(!p){CHECK(threads()==1&&callback_count==i);mqd_t local=queue("/m31-child");CHECK(!mq_notify(local,&e)&&!mq_send(local,"child",6,0)&&!sem_wait(&notified)&&callback_count==i+1);CHECK(mq_receive(local,text,32,0)==6&&!mq_close(local)&&!mq_unlink("/m31-child"));_exit(0);}child_ok(p,0);CHECK(!mq_send(q,"parent",7,0)&&!sem_wait(&notified)&&callback_count==i+1&&mq_receive(q,text,32,0)==7);if(i<2)CHECK(!mq_notify(q,&e));}}else{callback_forks=1;CHECK(!mq_send(q,"fork",5,0)&&!sem_wait(&notified)&&callback_count==1&&mq_receive(q,text,32,0)==5);}CHECK(!mq_close(q)&&!mq_unlink("/m31-parent"));puts(from_callback?"M31 fork inside SIGEV_THREAD callback worker PASS":"M31 fork with live collector/notification and independent child mq callbacks PASS");}
int main(int argc,char** argv){setvbuf(stdout,0,_IONBF,0);if(argc==7&&!strcmp(argv[1],"after-exec")){after_exec(argv);return 0;}CHECK(argc==2);if(!strcmp(argv[1],"fork-main"))fork_main();else if(!strcmp(argv[1],"fork-worker"))fork_secondary();else if(!strcmp(argv[1],"exec-main"))exec_group(0,0);else if(!strcmp(argv[1],"exec-worker"))exec_secondary();else if(!strcmp(argv[1],"dead-leader"))exec_group(1,1);else if(!strcmp(argv[1],"exec-fail"))failed_exec();else if(!strcmp(argv[1],"mq-fork"))mq_fork(0);else if(!strcmp(argv[1],"callback-fork"))mq_fork(1);else CHECK(0);puts("M31 PROCESS PASS");return 0;}
