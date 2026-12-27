/* SPDX-License-Identifier: GPL-2.0-or-later */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <setjmp.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/auxv.h>
#include <sys/epoll.h>
#include <sys/mman.h>
#include <sys/signalfd.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <ucontext.h>
#include <unistd.h>
#define CHECK(x) do{if(!(x)){printf("M28 FAIL line=%d errno=%d: %s\n",__LINE__,errno,#x);exit(88);}}while(0)
static volatile sig_atomic_t seen,errors,nested,depth,mode,lastpid,lastcode,laststatus;
static int delivered[4];static uintptr_t low,high,fault_address;static sigjmp_buf jump;
static void info_handler(int signal,siginfo_t* info,void* context){
 ucontext_t* uc=context;char local;sigset_t mask;stack_t stack;
 ++seen;lastpid=info->si_pid;lastcode=info->si_code;laststatus=info->si_status;
 if(info->si_signo!=signal||!uc||!uc->uc_mcontext.gregs[REG_RIP]||!uc->uc_mcontext.fpregs)errors|=1;
 if(sigprocmask(SIG_SETMASK,0,&mask)||sigaltstack(0,&stack))errors|=2;
 if(mode==1||mode==2||mode==3){if((uintptr_t)&local<low||(uintptr_t)&local>=high)errors|=4;if(mode==3){if(!(stack.ss_flags&SS_DISABLE))errors|=8;}else if(!(stack.ss_flags&SS_ONSTACK))errors|=8;stack_t disabled={.ss_flags=SS_DISABLE};errno=0;if(mode!=3&&(sigaltstack(&disabled,0)!=-1||errno!=EPERM))errors|=16;}
 if(mode==2){++depth;if(depth<3){if(kill(getpid(),SIGUSR1))errors|=32;}if(depth>nested)nested=depth;--depth;}
 if(mode==4){if(sigismember(&mask,SIGUSR1)!=1)errors|=64;uc->uc_mcontext.fpregs->_xmm[15].element[0]=0x11223344;}
 if(mode==5)siglongjmp(jump,1);
 if(mode==6)uc->uc_mcontext.gregs[REG_RSP]=1;
 if(mode==7){if(seen>4||info->si_code!=SI_QUEUE||info->si_pid!=getpid())errors|=1024;else delivered[seen-1]=info->si_value.sival_int;}
 if(signal==SIGFPE){if(info->si_code!=FPE_INTDIV||info->si_addr!=(void*)uc->uc_mcontext.gregs[REG_RIP])errors|=512;uc->uc_mcontext.gregs[REG_RIP]+=2;}
 if(signal==SIGILL){if(info->si_code!=ILL_ILLOPC||info->si_addr!=(void*)uc->uc_mcontext.gregs[REG_RIP])errors|=128;uc->uc_mcontext.gregs[REG_RIP]+=2;}
 if(signal==SIGSEGV||signal==SIGBUS){if((uintptr_t)info->si_addr!=fault_address||info->si_code!=(signal==SIGBUS?BUS_ADRERR:SEGV_ACCERR))errors|=256;uc->uc_mcontext.gregs[REG_RIP]+=3;}
}
static void action(int signal,unsigned flags){struct sigaction sa={0};sa.sa_sigaction=info_handler;sa.sa_flags=SA_SIGINFO|flags;sigemptyset(&sa.sa_mask);CHECK(!sigaction(signal,&sa,0));}
static void basics(void){
 action(SIGUSR1,SA_RESTART);seen=errors=0;CHECK(!kill(getpid(),SIGUSR1));CHECK(seen==1&&!errors&&lastpid==getpid()&&lastcode==SI_USER);
 CHECK(!syscall(SYS_tgkill,getpid(),syscall(SYS_gettid),SIGUSR1));CHECK(seen==2&&lastcode==SI_TKILL);
 mode=4;uint32_t before[4]={1,2,3,4},after[4]={0};long tid=syscall(SYS_gettid);
 __asm__ volatile("movdqu (%3),%%xmm15\n\t.global moco_m28_fp_site\nmoco_m28_fp_site:\n\tsyscall\n\tmovdqu %%xmm15,(%4)" : "=a"(tid) : "0"((long)SYS_tkill),"D"(tid),"r"(before),"r"(after),"S"((long)SIGUSR1) : "rcx","r11","xmm15","memory","cc");
 printf("M28 FP errors=%d seen=%d values=%x,%x,%x,%x\n",errors,seen,after[0],after[1],after[2],after[3]);CHECK(!errors&&after[0]==0x11223344&&after[1]==2&&after[2]==3&&after[3]==4);mode=0;
 action(SIGILL,0);__asm__ volatile("ud2":::"memory");CHECK(!errors);
 char* page=mmap(0,4096,PROT_READ,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);CHECK(page!=MAP_FAILED);fault_address=(uintptr_t)page;action(SIGSEGV,0);__asm__ volatile("movb $1,(%0)"::"a"(page):"memory");CHECK(!errors);CHECK(!munmap(page,4096));
 action(SIGFPE,0);__asm__ volatile("xor %%edx,%%edx;mov $1,%%eax;div %%ecx"::"c"(0):"rax","rdx","memory","cc");CHECK(!errors);
 int mem=memfd_create("m28-bus",MFD_CLOEXEC);CHECK(mem>=0&&!ftruncate(mem,4096));char* bus=mmap(0,4096,PROT_READ|PROT_WRITE,MAP_SHARED,mem,0);CHECK(bus!=MAP_FAILED&&!ftruncate(mem,0));fault_address=(uintptr_t)bus;action(SIGBUS,0);__asm__ volatile("movb $1,(%0)"::"a"(bus):"memory");CHECK(!errors);CHECK(!munmap(bus,4096)&&!close(mem));
 puts("M28 SA_SIGINFO sender context FP and synchronous fault recovery PASS");
}
static void queued(void){
 const int rt=SIGRTMIN;sigset_t set,old;sigemptyset(&set);sigaddset(&set,rt);sigaddset(&set,rt+1);sigaddset(&set,SIGUSR1);CHECK(!sigprocmask(SIG_BLOCK,&set,&old));union sigval v;siginfo_t info;
 v.sival_int=200;CHECK(!sigqueue(getpid(),rt+1,v));v.sival_int=100;CHECK(!sigqueue(getpid(),rt,v));v.sival_int=201;CHECK(!sigqueue(getpid(),rt+1,v));v.sival_int=101;CHECK(!sigqueue(getpid(),rt,v));
 const int numbers[]={rt,rt,rt+1,rt+1},values[]={100,101,200,201};for(int i=0;i<4;++i){CHECK(sigwaitinfo(&set,&info)==numbers[i]);CHECK(info.si_code==SI_QUEUE&&info.si_pid==getpid()&&info.si_uid==getuid()&&info.si_value.sival_int==values[i]);}
 v.sival_int=11;CHECK(!sigqueue(getpid(),SIGUSR1,v));v.sival_int=22;CHECK(!sigqueue(getpid(),SIGUSR1,v));CHECK(sigwaitinfo(&set,&info)==SIGUSR1&&info.si_value.sival_int==11);struct timespec zero={0};errno=0;CHECK(sigtimedwait(&set,&info,&zero)==-1&&errno==EAGAIN);
 for(int i=0;i<256;++i){v.sival_int=i;CHECK(!sigqueue(getpid(),rt,v));}errno=0;CHECK(sigqueue(getpid(),rt,v)==-1&&errno==EAGAIN);
 for(int i=0;i<256;++i)CHECK(sigwaitinfo(&set,&info)==rt&&info.si_value.sival_int==i);
 int fd=signalfd(-1,&set,SFD_CLOEXEC|SFD_NONBLOCK);CHECK(fd>=0);int pollfd=epoll_create1(EPOLL_CLOEXEC);CHECK(pollfd>=0);struct epoll_event event={.events=EPOLLIN,.data.u64=28};CHECK(!epoll_ctl(pollfd,EPOLL_CTL_ADD,fd,&event));
 for(int i=0;i<3;++i){v.sival_ptr=(void*)(uintptr_t)(0x1122334400000000ULL+i);CHECK(!sigqueue(getpid(),rt,v));}CHECK(epoll_wait(pollfd,&event,1,0)==1&&event.data.u64==28);
 errno=0;CHECK(syscall(SYS_read,fd,(void*)-1,128)==-1&&errno==EFAULT);struct signalfd_siginfo records[3];CHECK(read(fd,records,sizeof records)==sizeof records);for(int i=0;i<3;++i)CHECK(records[i].ssi_signo==(unsigned)rt&&records[i].ssi_code==SI_QUEUE&&records[i].ssi_pid==(unsigned)getpid()&&records[i].ssi_ptr==0x1122334400000000ULL+(unsigned)i);
 CHECK(epoll_wait(pollfd,&event,1,0)==0);CHECK(!close(fd)&&!close(pollfd));struct timespec timeout={0,10000000};errno=0;CHECK(sigtimedwait(&set,&info,&timeout)==-1&&errno==EAGAIN);
 v.sival_int=123;CHECK(!sigqueue(getpid(),rt,v));errno=0;CHECK(syscall(SYS_rt_sigtimedwait,&set,(void*)-1,&zero,8)==-1&&errno==EFAULT);CHECK(sigwaitinfo(&set,&info)==rt&&info.si_value.sival_int==123);
 errno=0;CHECK(syscall(SYS_rt_sigtimedwait,&set,&info,&zero,16)==-1&&errno==EINVAL);errno=0;CHECK(syscall(SYS_rt_sigqueueinfo,getpid(),rt,(void*)-1)==-1&&errno==EFAULT);info.si_code=SI_TKILL;errno=0;CHECK(syscall(SYS_rt_sigqueueinfo,getpid(),rt,&info)==-1&&errno==EPERM);
 sigaddset(&set,64);CHECK(!sigprocmask(SIG_BLOCK,&set,0));v.sival_int=2864;CHECK(!sigqueue(getpid(),64,v));CHECK(sigwaitinfo(&set,&info)==64&&info.si_value.sival_int==2864);
 mode=7;seen=errors=0;action(rt,0);for(int i=0;i<4;++i){v.sival_int=2800+i;CHECK(!sigqueue(getpid(),rt,v));}CHECK(!sigprocmask(SIG_SETMASK,&old,0));CHECK(seen==4&&!errors);for(int i=0;i<4;++i)CHECK(delivered[i]==2800+i);mode=0;
 puts("M28 realtime FIFO priority coalescing backpressure signalfd epoll waits and handlers PASS");
}
static void alternate(void){
 const size_t size=131072;char* memory=mmap(0,size+8192,PROT_NONE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);CHECK(memory!=MAP_FAILED&&!mprotect(memory+4096,size,PROT_READ|PROT_WRITE));low=(uintptr_t)memory+4096;high=low+size;stack_t stack={.ss_sp=(void*)low,.ss_size=size},old;CHECK(getauxval(51)>=16384);CHECK(!sigaltstack(&stack,&old)&&(old.ss_flags&SS_DISABLE));
 mode=1;seen=errors=0;action(SIGUSR1,SA_ONSTACK);CHECK(!kill(getpid(),SIGUSR1)&&seen==1&&!errors);CHECK(!sigaltstack(0,&old)&&!(old.ss_flags&SS_ONSTACK));
 mode=2;nested=depth=0;action(SIGUSR1,SA_ONSTACK|SA_NODEFER);CHECK(!kill(getpid(),SIGUSR1)&&nested==3&&!errors);
 mode=3;stack.ss_flags=(int)0x80000000U;CHECK(!sigaltstack(&stack,0));action(SIGUSR1,SA_ONSTACK);CHECK(!kill(getpid(),SIGUSR1)&&!errors);CHECK(!sigaltstack(0,&old)&&((unsigned)old.ss_flags&0x80000000U));
 mode=5;stack.ss_flags=0;CHECK(!sigaltstack(&stack,0));for(int i=0;i<20;++i)if(!sigsetjmp(jump,1)){CHECK(!kill(getpid(),SIGUSR1));CHECK(0);}mode=1;CHECK(!kill(getpid(),SIGUSR1)&&!errors);mode=0;
 mode=1;high=low+getauxval(51);stack.ss_size=getauxval(51);CHECK(!syscall(SYS_sigaltstack,&stack,0));CHECK(!kill(getpid(),SIGUSR1)&&!errors);mode=0;
 stack_t disabled={.ss_flags=SS_DISABLE};CHECK(!sigaltstack(&disabled,0));stack.ss_size=2048;errno=0;CHECK(sigaltstack(&stack,0)==-1&&errno==ENOMEM);CHECK(!munmap(memory,size+8192));puts("M28 altstack nested autodisarm siglongjmp mask and stack restoration PASS");
}
static int ready[2],release[2];static volatile int worker_tid;
static void* worker(void* unused){(void)unused;stack_t stack;CHECK(!sigaltstack(0,&stack)&&(stack.ss_flags&SS_DISABLE));worker_tid=syscall(SYS_gettid);CHECK(write(ready[1],"R",1)==1);char c;CHECK(read(release[0],&c,1)==1);sigset_t set;sigemptyset(&set);sigaddset(&set,SIGRTMIN);siginfo_t info;CHECK(sigwaitinfo(&set,&info)==SIGRTMIN&&info.si_value.sival_int==2801&&info.si_pid==getpid());return 0;}
static void threads(void){
 sigset_t set,old;sigemptyset(&set);sigaddset(&set,SIGRTMIN);CHECK(!pthread_sigmask(SIG_BLOCK,&set,&old));CHECK(!pipe(ready)&&!pipe(release));pthread_t th;CHECK(!pthread_create(&th,0,worker,0));char c;CHECK(read(ready[0],&c,1)==1);siginfo_t info={0};info.si_signo=SIGRTMIN;info.si_code=SI_QUEUE;info.si_pid=getpid();info.si_uid=getuid();info.si_value.sival_int=2801;CHECK(!syscall(SYS_rt_tgsigqueueinfo,getpid(),worker_tid,SIGRTMIN,&info));struct timespec zero={0};errno=0;CHECK(sigtimedwait(&set,0,&zero)==-1&&errno==EAGAIN);CHECK(write(release[1],"X",1)==1);CHECK(!pthread_join(th,0));close(ready[0]);close(ready[1]);close(release[0]);close(release[1]);
 union sigval value={.sival_int=282};CHECK(!sigqueue(getpid(),SIGRTMIN,value));pid_t child=fork();CHECK(child>=0);if(!child){sigset_t pending;CHECK(!sigpending(&pending)&&!sigismember(&pending,SIGRTMIN));_exit(0);}int status;CHECK(waitpid(child,&status,0)==child&&WIFEXITED(status)&&!WEXITSTATUS(status));CHECK(sigwaitinfo(&set,&info)==SIGRTMIN&&info.si_value.sival_int==282);CHECK(!pthread_sigmask(SIG_SETMASK,&old,0));
 puts("M28 directed pthread queues and fork pending isolation PASS");
}
static void waits(void){
 sigset_t set,old;sigemptyset(&set);sigaddset(&set,SIGRTMIN);CHECK(!sigprocmask(SIG_BLOCK,&set,&old));action(SIGUSR1,SA_RESTART);seen=errors=0;pid_t parent=getpid(),child=fork();CHECK(child>=0);if(!child){usleep(20000);CHECK(!kill(parent,SIGUSR1));_exit(0);}struct timespec timeout={2,0};siginfo_t info;errno=0;CHECK(syscall(SYS_rt_sigtimedwait,&set,&info,&timeout,8)==-1&&errno==EINTR);CHECK(seen==1&&!errors&&lastpid==child);sigset_t current;CHECK(!sigprocmask(SIG_SETMASK,0,&current)&&sigismember(&current,SIGRTMIN));int status;CHECK(waitpid(child,&status,0)==child&&WIFEXITED(status)&&!WEXITSTATUS(status));CHECK(!sigprocmask(SIG_SETMASK,&old,0));puts("M28 sigtimedwait interruption and mask restoration PASS");
}
static void lifecycle(void){
 sigset_t set,old;sigemptyset(&set);sigaddset(&set,SIGRTMIN);CHECK(!sigprocmask(SIG_BLOCK,&set,&old));char* memory=mmap(0,131072,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);CHECK(memory!=MAP_FAILED);stack_t stack={.ss_sp=memory,.ss_size=131072};CHECK(!sigaltstack(&stack,0));action(SIGUSR1,SA_ONSTACK);CHECK(signal(SIGUSR2,SIG_IGN)!=SIG_ERR);pid_t child=fork();CHECK(child>=0);if(!child){stack_t inherited;CHECK(!sigaltstack(0,&inherited)&&inherited.ss_sp==memory&&!(inherited.ss_flags&SS_DISABLE));union sigval value={.sival_int=2828};CHECK(!sigqueue(getpid(),SIGRTMIN,value));execl("/home/apps/m28-signals/program","m28-signals","after-exec",(char*)0);_exit(89);}int status;CHECK(waitpid(child,&status,0)==child&&WIFEXITED(status)&&!WEXITSTATUS(status));stack_t disabled={.ss_flags=SS_DISABLE};CHECK(!sigaltstack(&disabled,0)&&!munmap(memory,131072));CHECK(!sigprocmask(SIG_SETMASK,&old,0));
 child=fork();CHECK(child>=0);if(!child){mode=0;action(SIGUSR1,SA_RESETHAND);CHECK(!kill(getpid(),SIGUSR1));CHECK(!kill(getpid(),SIGUSR1));_exit(89);}CHECK(waitpid(child,&status,0)==child&&WIFSIGNALED(status)&&WTERMSIG(status)==SIGUSR1);
 child=fork();CHECK(child>=0);if(!child){mode=6;action(SIGUSR1,0);CHECK(!kill(getpid(),SIGUSR1));_exit(89);}CHECK(waitpid(child,&status,0)==child&&WIFSIGNALED(status)&&WTERMSIG(status)==SIGSEGV);
 mode=0;seen=errors=0;action(SIGCHLD,SA_RESTART);child=fork();CHECK(child>=0);if(!child)_exit(7);CHECK(waitpid(child,&status,0)==child&&WIFEXITED(status)&&WEXITSTATUS(status)==7);CHECK(seen==1&&!errors&&lastpid==child&&lastcode==CLD_EXITED&&laststatus==7);puts("M28 fork exec altstack dispositions queued pending SIGCHLD and invalid context PASS");
}
int main(int argc,char** argv){setvbuf(stdout,0,_IONBF,0);if(argc>1&&!strcmp(argv[1],"after-exec")){stack_t stack;struct sigaction sa;CHECK(!sigaltstack(0,&stack)&&(stack.ss_flags&SS_DISABLE));CHECK(!sigaction(SIGUSR1,0,&sa)&&sa.sa_handler==SIG_DFL);CHECK(!sigaction(SIGUSR2,0,&sa)&&sa.sa_handler==SIG_IGN);sigset_t set;sigemptyset(&set);sigaddset(&set,SIGRTMIN);siginfo_t info;CHECK(sigwaitinfo(&set,&info)==SIGRTMIN&&info.si_value.sival_int==2828);return 0;}
 if(argc<2||!strcmp(argv[1],"basic"))basics();if(argc<2||!strcmp(argv[1],"queue"))queued();if(argc<2||!strcmp(argv[1],"alt"))alternate();if(argc<2||!strcmp(argv[1],"threads"))threads();if(argc<2||!strcmp(argv[1],"wait"))waits();if(argc<2||!strcmp(argv[1],"lifecycle"))lifecycle();puts("M28 SIGNALS PASS");return 0;}
