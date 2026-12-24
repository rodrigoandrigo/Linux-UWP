/* SPDX-License-Identifier: GPL-2.0-or-later */
#define _GNU_SOURCE
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <sys/syscall.h>
#include <fcntl.h>
#include <unistd.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <errno.h>

#define CHECK(x) do { if(!(x)) { printf("file-mmap FAIL line=%d: %s errno=%d\n",__LINE__,#x,errno); fflush(stdout); _Exit(90); } } while(0)
static const char path[]="/home/m2-file.bin";
static void fault(volatile unsigned char *address,int writing,int signal) {
    pid_t pid=fork(); CHECK(pid>=0);
    if(!pid) { if(writing) *address=17; else { volatile unsigned char c=*address; (void)c; } _Exit(91); }
    int status=0; CHECK(waitpid(pid,&status,0)==pid && WIFSIGNALED(status) && WTERMSIG(status)==signal);
}
static void basic(void) {
    int fd=open(path,O_CREAT|O_TRUNC|O_RDWR,0600); CHECK(fd>=0 && ftruncate(fd,12288+37)==0);
    CHECK(pwrite(fd,"initial",8,4096)==8 && lseek(fd,17,SEEK_SET)==17);
    volatile unsigned char *a=mmap(0,12288,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0); CHECK(a!=MAP_FAILED);
    volatile unsigned char *b=mmap(0,4096,PROT_READ|PROT_WRITE,MAP_SHARED,fd,4096); CHECK(b!=MAP_FAILED);
    CHECK(lseek(fd,0,SEEK_CUR)==17 && !memcmp((const void *)b,"initial",8));
    fault(b-4096,0,SIGSEGV);
    a[4099]='Y'; CHECK(b[3]=='Y'); b[9]='Z'; CHECK(a[4105]=='Z');
    CHECK(pwrite(fd,"ABC",3,4116)==3 && b[20]=='A' && a[4117]=='B');
    char c=0; CHECK(pread(fd,&c,1,4105)==1 && c=='Z' && lseek(fd,0,SEEK_CUR)==17);
    memcpy((void *)a,"M2-PERSIST",11);
    CHECK(close(fd)==0); a[11]='!';
    int ro=open(path,O_RDONLY); CHECK(ro>=0);
    volatile unsigned char *r=mmap(0,4096,PROT_READ,MAP_SHARED,ro,0); CHECK(r!=MAP_FAILED && r[11]=='!');
    errno=0; CHECK(mprotect((void *)r,4096,PROT_READ|PROT_WRITE)==-1 && errno==EACCES); fault(r,1,SIGSEGV);
    volatile unsigned char *p=mmap(0,4096,PROT_READ|PROT_WRITE,MAP_PRIVATE,ro,0); CHECK(p!=MAP_FAILED);
    p[20]='Q'; CHECK(a[20]!='Q' && pread(ro,&c,1,20)==1 && c!='Q');
    CHECK(msync((void *)p,4096,MS_SYNC)==0 && pread(ro,&c,1,20)==1 && c!='Q');
    CHECK(close(ro)==0 && p[20]=='Q');
    fd=open(path,O_RDWR|O_APPEND); CHECK(fd>=0 && lseek(fd,5,SEEK_SET)==5);
    volatile unsigned char *append=mmap(0,4096,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0); CHECK(append!=MAP_FAILED);
    append[15]='J'; CHECK(msync((void *)append,4096,MS_SYNC)==0 && lseek(fd,0,SEEK_CUR)==5);
    struct stat st; CHECK(fstat(fd,&st)==0 && st.st_size==12288+37);
    CHECK(write(fd,"X",1)==1 && fstat(fd,&st)==0 && st.st_size==12288+38);
    volatile unsigned char *tail=mmap(0,4096,PROT_READ|PROT_WRITE,MAP_SHARED,fd,12288); CHECK(tail!=MAP_FAILED);
    CHECK(tail[38]==0); tail[100]='T';
    CHECK(msync((void *)tail,4096,MS_SYNC)==0 && tail[100]=='T' && fstat(fd,&st)==0 && st.st_size==12288+38);
    errno=0; CHECK(mmap((void *)a,4096,PROT_READ,MAP_SHARED|MAP_FIXED_NOREPLACE,fd,0)==MAP_FAILED && errno==EEXIST);
    errno=0; CHECK(mmap(0,4096,PROT_READ,MAP_SHARED,fd,1)==MAP_FAILED && errno==EINVAL);
    errno=0; CHECK(mmap(0,4096,PROT_EXEC|PROT_READ,MAP_PRIVATE,fd,0)==MAP_FAILED && errno==EOPNOTSUPP);
    errno=0; CHECK(mmap(0,4096,PROT_READ,MAP_SHARED,-1,0)==MAP_FAILED && errno==EBADF);
    int wo=open(path,O_WRONLY); CHECK(wo>=0);
    errno=0; CHECK(mmap(0,4096,PROT_READ,MAP_PRIVATE,wo,0)==MAP_FAILED && errno==EACCES); CHECK(close(wo)==0);
    errno=0; CHECK(msync((void *)(a+1),4096,MS_SYNC)==-1 && errno==EINVAL);
    errno=0; CHECK(msync((void *)a,4096,MS_SYNC|MS_ASYNC)==-1 && errno==EINVAL);
    CHECK(munmap((void *)(a+4096),4096)==0);
    errno=0; CHECK(msync((void *)a,12288,MS_SYNC)==-1 && errno==ENOMEM); fault(a+4096,0,SIGSEGV);
    CHECK(b[9]=='Z' && a[15]=='J');
    CHECK(msync((void *)b,4096,MS_ASYNC|MS_INVALIDATE)==0);
    CHECK(munmap((void *)a,12288)==0 && munmap((void *)b,4096)==0 && munmap((void *)r,4096)==0 &&
        munmap((void *)p,4096)==0 && munmap((void *)append,4096)==0 && munmap((void *)tail,4096)==0);
    CHECK(close(fd)==0);
    puts("file-mmap: instant aliases, 4 KiB offsets, read/write coherence, private isolation, permissions, fd lifetime, append and partial unmap OK");
}
static void verify(void) {
    int fd=open(path,O_RDONLY); CHECK(fd>=0);
    char data[24]={0}; CHECK(pread(fd,data,sizeof(data),0)==sizeof(data));
    CHECK(!memcmp(data,"M2-PERSIST",11) && data[11]=='!' && data[15]=='J' && data[20]!='Q');
    struct stat st; CHECK(fstat(fd,&st)==0 && st.st_size==12288+38); CHECK(close(fd)==0);
    puts("file-mmap: persisted data verified after kernel restart OK");
}
static void truncation(void) {
    int fd=open("/home/m2-truncate",O_CREAT|O_TRUNC|O_RDWR,0600); CHECK(fd>=0 && ftruncate(fd,8192)==0);
    volatile unsigned char *a=mmap(0,12288,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0); CHECK(a!=MAP_FAILED);
    volatile unsigned char *p=mmap(0,8192,PROT_READ|PROT_WRITE,MAP_PRIVATE,fd,0); CHECK(p!=MAP_FAILED);
    a[100]=77; p[100]=88; fault(a+8192,0,SIGBUS);
    CHECK(ftruncate(fd,0)==0); fault(a,0,SIGBUS); fault(p,0,SIGBUS);
    CHECK(ftruncate(fd,512)==0 && a[100]==0 && p[100]==0); fault(a+4096,1,SIGBUS);
    a[200]=45; CHECK(msync((void *)a,4096,MS_SYNC)==0);
    CHECK(truncate("/home/m2-truncate",8192)==0 && a[4096]==0);
    int empty=open("/home/m2-truncate",O_WRONLY|O_TRUNC); CHECK(empty>=0 && close(empty)==0); fault(a,1,SIGBUS);
    CHECK(mprotect((void *)a,4096,PROT_NONE)==0 && ftruncate(fd,8192)==0); fault(a,0,SIGSEGV);
    CHECK(mprotect((void *)a,4096,PROT_READ|PROT_WRITE)==0 && a[200]==0);
    CHECK(close(fd)==0 && munmap((void *)a,12288)==0 && munmap((void *)p,8192)==0);
    CHECK(unlink("/home/m2-truncate")==0);
    puts("file-mmap: truncate, private invalidation, growth zeroing and SIGBUS beyond EOF OK");
}
static void lifetime(void) {
    for(int i=0;i<80;++i) {
        const char *name="/home/m2-identity";
        int fd=open(name,O_CREAT|O_EXCL|O_RDWR,0600); CHECK(fd>=0 && ftruncate(fd,4096)==0);
        volatile unsigned char *old=mmap(0,4096,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0); CHECK(old!=MAP_FAILED);
        CHECK(close(fd)==0 && unlink(name)==0);
        fd=open(name,O_CREAT|O_EXCL|O_RDWR,0600); CHECK(fd>=0 && ftruncate(fd,4096)==0);
        volatile unsigned char *next=mmap(0,4096,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0); CHECK(next!=MAP_FAILED);
        old[0]=31; next[0]=47; CHECK(old[0]==31 && next[0]==47);
        CHECK(msync((void *)old,4096,MS_SYNC)==0 && msync((void *)next,4096,MS_SYNC)==0);
        CHECK(munmap((void *)old,4096)==0 && munmap((void *)next,4096)==0 && close(fd)==0 && unlink(name)==0);
    }
    puts("file-mmap: 80 unlink/recreate cycles, inode identity and mapping release OK");
}
static void shm(void) {
    int fd=memfd_create("m2-anonymous",MFD_CLOEXEC); CHECK(fd>=0 && (fcntl(fd,F_GETFD)&FD_CLOEXEC) && ftruncate(fd,8192)==0);
    int alias=dup(fd); CHECK(alias>=0);
    volatile unsigned char *a=mmap(0,8192,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0); CHECK(a!=MAP_FAILED);
    volatile unsigned char *b=mmap(0,4096,PROT_READ|PROT_WRITE,MAP_SHARED,alias,4096); CHECK(b!=MAP_FAILED);
    CHECK(close(fd)==0 && close(alias)==0); a[4096]=61; CHECK(b[0]==61);
    CHECK(msync((void *)a,8192,MS_SYNC)==0 && munmap((void *)a,8192)==0 && munmap((void *)b,4096)==0);
    int sealed=memfd_create("shrink-sealed",MFD_ALLOW_SEALING); CHECK(sealed>=0 && ftruncate(sealed,4096)==0);
    CHECK(fcntl(sealed,F_ADD_SEALS,F_SEAL_SHRINK|F_SEAL_SEAL)==0 && fcntl(sealed,F_GET_SEALS)==(F_SEAL_SHRINK|F_SEAL_SEAL));
    int sealed_alias=dup(sealed); CHECK(sealed_alias>=0);
    errno=0; CHECK(ftruncate(sealed_alias,0)==-1 && errno==EPERM);
    CHECK(ftruncate(sealed,8192)==0 && close(sealed_alias)==0 && close(sealed)==0);
    const char *name="/m2-posix"; shm_unlink(name);
    fd=shm_open(name,O_CREAT|O_EXCL|O_RDWR,0600); CHECK(fd>=0 && ftruncate(fd,4096)==0);
    alias=shm_open(name,O_RDWR,0); CHECK(alias>=0);
    a=mmap(0,4096,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0); b=mmap(0,4096,PROT_READ|PROT_WRITE,MAP_SHARED,alias,0);
    CHECK(a!=MAP_FAILED && b!=MAP_FAILED && close(fd)==0 && close(alias)==0 && shm_unlink(name)==0);
    a[0]=27; CHECK(b[0]==27); b[1]=29; CHECK(a[1]==29);
    CHECK(munmap((void *)a,4096)==0 && munmap((void *)b,4096)==0);
    puts("file-mmap: memfd, CLOEXEC, dup and POSIX shm independent opens/unlink OK");
}
static volatile int *thread_wait,*thread_wake;
static int thread_ready;
static void *waiter(void *argument) {
    (void)argument; __atomic_store_n(&thread_ready,1,__ATOMIC_SEQ_CST);
    CHECK(syscall(SYS_futex,thread_wait,0,0,0,0,0)==0); CHECK(*thread_wait==1); return (void *)42;
}
static void sharing(void) {
    int fd=memfd_create("m2-sharing",0); CHECK(fd>=0 && ftruncate(fd,8192)==0);
    volatile int *a=mmap(0,8192,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0);
    volatile int *b=mmap(0,4096,PROT_READ|PROT_WRITE,MAP_SHARED,fd,4096); CHECK(a!=MAP_FAILED && b!=MAP_FAILED);
    pid_t pid=fork(); CHECK(pid>=0);
    if(!pid) { CHECK(b[0]==0); b[0]=19; CHECK(msync((void *)b,4096,MS_SYNC)==0); _Exit(23); }
    int status=0; CHECK(waitpid(pid,&status,0)==pid && WIFEXITED(status) && WEXITSTATUS(status)==23 && a[1024]==19);
    a[1024]=0; thread_wait=b; thread_wake=a+1024;
    pthread_t thread; CHECK(pthread_create(&thread,0,waiter,0)==0);
    while(!__atomic_load_n(&thread_ready,__ATOMIC_SEQ_CST)) CHECK(sched_yield()==0);
    *thread_wake=1; CHECK(syscall(SYS_futex,thread_wake,1,1,0,0,0)==1);
    void *result=0; CHECK(pthread_join(thread,&result)==0 && result==(void *)42);
    CHECK(close(fd)==0 && munmap((void *)a,8192)==0 && munmap((void *)b,4096)==0);
    puts("file-mmap: fork visibility, pthread aliases and offset-normalized shared futex OK");
}
static void transfer(void) {
    int sockets[2]; CHECK(socketpair(AF_UNIX,SOCK_STREAM,0,sockets)==0);
    int fd=memfd_create("m2-rights",0); CHECK(fd>=0 && ftruncate(fd,4096)==0);
    volatile unsigned char *a=mmap(0,4096,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0); CHECK(a!=MAP_FAILED);
    char byte='F'; struct iovec io={&byte,1};
    union { struct cmsghdr align; char bytes[CMSG_SPACE(sizeof(int))]; } control;
    memset(&control,0,sizeof(control));
    struct msghdr msg={0}; msg.msg_iov=&io; msg.msg_iovlen=1; msg.msg_control=control.bytes; msg.msg_controllen=sizeof(control.bytes);
    struct cmsghdr *header=CMSG_FIRSTHDR(&msg); header->cmsg_level=SOL_SOCKET; header->cmsg_type=SCM_RIGHTS; header->cmsg_len=CMSG_LEN(sizeof(int));
    memcpy(CMSG_DATA(header),&fd,sizeof(fd)); CHECK(sendmsg(sockets[0],&msg,0)==1 && close(fd)==0);
    memset(&control,0,sizeof(control)); CHECK(recvmsg(sockets[1],&msg,MSG_CMSG_CLOEXEC)==1);
    header=CMSG_FIRSTHDR(&msg); CHECK(header && header->cmsg_level==SOL_SOCKET && header->cmsg_type==SCM_RIGHTS);
    memcpy(&fd,CMSG_DATA(header),sizeof(fd)); CHECK(fd>=0 && (fcntl(fd,F_GETFD)&FD_CLOEXEC));
    volatile unsigned char *b=mmap(0,4096,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0); CHECK(b!=MAP_FAILED);
    a[12]=72; CHECK(b[12]==72); b[13]=73; CHECK(a[13]==73);
    CHECK(close(fd)==0 && close(sockets[0])==0 && close(sockets[1])==0);
    CHECK(munmap((void *)a,4096)==0 && munmap((void *)b,4096)==0);
    puts("file-mmap: SCM_RIGHTS preserves backing after sender close OK");
}
static void eof(void) {
    int fd=memfd_create("m2-empty",0); CHECK(fd>=0);
    volatile unsigned char *a=mmap(0,4096,PROT_READ,MAP_SHARED,fd,0); CHECK(a!=MAP_FAILED && close(fd)==0);
    puts("file-mmap: entering direct SIGBUS test"); fflush(stdout);
    volatile unsigned char byte=a[0]; (void)byte; _Exit(91);
}
int main(int argc,char **argv) {
    if(argc>1 && !strcmp(argv[1],"verify")) verify();
    else if(argc>1 && !strcmp(argv[1],"truncate")) truncation();
    else if(argc>1 && !strcmp(argv[1],"lifetime")) lifetime();
    else if(argc>1 && !strcmp(argv[1],"shm")) shm();
    else if(argc>1 && !strcmp(argv[1],"sharing")) sharing();
    else if(argc>1 && !strcmp(argv[1],"transfer")) transfer();
    else if(argc>1 && !strcmp(argv[1],"eof")) eof();
    else basic();
    return 0;
}
