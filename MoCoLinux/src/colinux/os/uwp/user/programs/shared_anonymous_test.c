/* SPDX-License-Identifier: GPL-2.0-or-later */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <unistd.h>
#include <errno.h>
#include <sys/mman.h>
#include <sys/eventfd.h>
#include <sys/wait.h>
#include <sys/syscall.h>
#define CHECK(x) do { if(!(x)) { dprintf(2,"shared-anon FAIL line=%d pid=%ld errno=%d\n",__LINE__,(long)getpid(),errno); return 90; } } while(0)
static int put(int fd) { uint64_t one=1; return write(fd,&one,8)==8; }
static int take(int fd) { uint64_t one=0; return read(fd,&one,8)==8 && one==1; }
static int reap(pid_t pid,int value) { int s; return waitpid(pid,&s,0)==pid && WIFEXITED(s) && WEXITSTATUS(s)==value; }
int main(int argc,char **argv) {
    if(argc==3) {
        void *old=(void*)(uintptr_t)strtoull(argv[2],0,16);
        CHECK(mprotect(old,4096,PROT_READ)==-1 && errno==ENOMEM); return 23;
    }
    const size_t bytes=16384;
    volatile uint32_t *shared=mmap(0,bytes,PROT_READ|PROT_WRITE,MAP_SHARED|MAP_ANONYMOUS,-1,0);
    volatile uint32_t *private=mmap(0,4096,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
    CHECK(shared!=MAP_FAILED && private!=MAP_FAILED); shared[0]=1; *private=7;
    int go=eventfd(0,0),ack=eventfd(0,0); CHECK(go>=0 && ack>=0);
    pid_t child=fork(); CHECK(child>=0);
    if(!child) {
        CHECK(shared[0]==1 && *private==7); shared[0]=2; shared[1024]=12; *private=99;
        CHECK(!mprotect((void*)shared,4096,PROT_READ) && !munmap((void*)(shared+1024),4096));
        CHECK(put(ack) && take(go));
        CHECK(shared[0]==3 && *private==99 && mprotect((void*)(shared+1024),4096,PROT_READ)==-1 && errno==ENOMEM);
        CHECK(!mprotect((void*)shared,4096,PROT_READ|PROT_WRITE)); shared[0]=4;
        // Exit must publish native CPU stores even without another yield.
        return 17;
    }
    CHECK(take(ack) && shared[0]==2 && shared[1024]==12 && *private==7);
    shared[0]=3; shared[1024]=13; CHECK(put(go) && reap(child,17)); CHECK(shared[0]==4 && shared[1024]==13 && *private==7);
    child=fork(); CHECK(child>=0);
    if(!child) { CHECK(take(go) && shared[0]==4); shared[0]=55; return 18; }
    uintptr_t address=(uintptr_t)shared; CHECK(!munmap((void*)shared,bytes));
    shared=mmap((void*)address,bytes,PROT_READ|PROT_WRITE,MAP_SHARED|MAP_ANONYMOUS|MAP_FIXED_NOREPLACE,-1,0);
    CHECK((uintptr_t)shared==address); shared[0]=100;
    CHECK(put(go) && reap(child,18) && shared[0]==100); // same VA, a different shared object
    child=fork(); CHECK(child>=0);
    if(!child) {
        shared[0]=101; char text[32]; snprintf(text,sizeof(text),"%llx",(unsigned long long)address);
        execl(argv[0],argv[0],"--exec",text,(char*)0); return 91;
    }
    CHECK(reap(child,23) && shared[0]==101);
    volatile uint32_t *tid=shared+2; *tid=0;
    child=syscall(SYS_clone,17UL|0x01000000UL|0x00200000UL,0UL,0UL,tid,0UL); CHECK(child>=0);
    if(!child) { CHECK(*tid==(uint32_t)getpid() && put(ack) && take(go)); return 19; }
    CHECK(take(ack) && *tid==(uint32_t)child && put(go) && reap(child,19) && *tid==0);
    // Two distinct anonymous shared mappings do not alias each other.
    volatile uint32_t *other=mmap(0,4096,PROT_READ|PROT_WRITE,MAP_SHARED|MAP_ANONYMOUS,-1,0);
    CHECK(other!=MAP_FAILED && *other==0); *other=77; CHECK(shared[0]==101);
    CHECK(!munmap((void*)other,4096) && !munmap((void*)shared,bytes) && !munmap((void*)private,4096) && !close(go) && !close(ack));
    puts("shared-anon: native fork visibility, private isolation, per-process protection and holes, unmap/reuse identity, exec and shared TID stores OK");
    return 0;
}
