/* SPDX-License-Identifier: GPL-2.0-or-later */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <link.h>
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/wait.h>
#define CHECK(x) do { if(!(x)) { fprintf(stderr,"musl-loader FAIL line=%d: %s errno=%d dlerror=%s\n",__LINE__,#x,errno,dlerror()); _Exit(91); } } while(0)
#ifdef M7_PROBE
#define MODULE_ROOT "/bin/"
#define ORIGINAL_PLUGIN "/bin/liblate-original.so"
#define M7_EVENT(text) puts("M7 " text)
#else
#define MODULE_ROOT "/home/apps/musl-loader/"
#define ORIGINAL_PLUGIN "/home/apps/musl-late/program"
#define M7_EVENT(text) ((void)0)
#endif
#if defined(NEEDED)
static __thread int needed_tls=31;
static int ready;
int needed_access(int next) { int old=needed_tls; if(next>=0) needed_tls=next; return old; }
int needed_ready(void) { return ready; }
__attribute__((constructor)) static void init(void) { ready=needed_tls==31; }
__attribute__((destructor)) static void fini(void) { puts("musl-loader: needed destructor OK"); }
#elif defined(PLUGIN)
extern int plugin_ctor_count;
int *const plugin_relro=&plugin_ctor_count;
static __thread int late_tls __attribute__((aligned(64)))=71;
__attribute__((constructor)) static void init(void) { ++plugin_ctor_count; }
__attribute__((destructor)) static void fini(void) { puts("musl-loader: plugin destructor at process exit OK"); }
int plugin_access(int next) { int old=late_tls; if(next>=0) late_tls=next; return old; }
void *plugin_address(void) { return &late_tls; }
void plugin_write_relro(void) { *(int *volatile *)&plugin_relro=0; }
#elif defined(BROKEN)
extern int unresolved_loader_test(void);
static __thread int broken_tls=5;
int broken_access(void) { return unresolved_loader_test()+broken_tls; }
#else
extern int needed_access(int),needed_ready(void);
int plugin_ctor_count;
static __thread int app_tls=11;
static int ready,loaded;
static int (*plugin_access)(int);
static void *(*plugin_address)(void);
static uintptr_t addresses[4];
static void *worker(void *argument) {
    int index=(int)(uintptr_t)argument;
    CHECK(app_tls==11 && needed_access(-1)==31); app_tls=100+index; needed_access(200+index);
    __atomic_fetch_add(&ready,1,__ATOMIC_SEQ_CST);
    while(!__atomic_load_n(&loaded,__ATOMIC_SEQ_CST)) CHECK(sched_yield()==0);
    CHECK(plugin_access(-1)==71); addresses[index]=(uintptr_t)plugin_address(); CHECK(!(addresses[index]&63));
    CHECK(plugin_access(300+index)==71); CHECK(sched_yield()==0);
    CHECK(plugin_access(-1)==300+index && app_tls==100+index && needed_access(-1)==200+index);
    return (void *)(uintptr_t)(400+index);
}
static int phdrs;
static int inspect(struct dl_phdr_info *info,size_t size,void *argument) {
    (void)argument; CHECK(size>=sizeof(*info) && info->dlpi_phdr && info->dlpi_phnum); ++phdrs; return 0;
}
int main(int argc,char **argv) {
    setvbuf(stdout,0,_IONBF,0);
    CHECK(app_tls==11 && needed_ready() && needed_access(-1)==31);
    puts("musl-loader: actual musl startup, constructors and initial TLS OK");
    M7_EVENT("musl_loader pass");
    if(argc>1 && !strcmp(argv[1],"smoke")) return 0;
    M7_EVENT("dynamic_tls begin");M7_EVENT("dlopen_dlclose begin");
    void *libc_handle=dlopen("/lib/libc.so",RTLD_NOW);
    CHECK(libc_handle && dlsym(libc_handle,"getpid")== (void *)getpid && dlclose(libc_handle)==0);
    pthread_t threads[3];
    for(int i=0;i<2;++i) CHECK(pthread_create(&threads[i],0,worker,(void *)(uintptr_t)i)==0);
    while(__atomic_load_n(&ready,__ATOMIC_SEQ_CST)!=2) CHECK(sched_yield()==0);
    void *handle=dlopen(MODULE_ROOT "liblate.so",RTLD_NOW|RTLD_LOCAL);
    if(!handle) fprintf(stderr,"dlopen failed: %s\n",dlerror()); CHECK(handle && plugin_ctor_count==1);
    plugin_access=(int (*)(int))dlsym(handle,"plugin_access"); plugin_address=(void *(*)(void))dlsym(handle,"plugin_address"); CHECK(plugin_access && plugin_address);
    long (*plugin_pid)(void)=(long (*)(void))dlsym(handle,"plugin_pid"); CHECK(plugin_pid && plugin_pid()==getpid());
    void *(*plugin_fs_recover)(int)=(void *(*)(int))dlsym(handle,"plugin_fs_recover"); CHECK(plugin_fs_recover);
    const char *tls_backend=getenv("MOCO_TLS_BACKEND");
    if(tls_backend && !strcmp(tls_backend,"software")) {
        for(int i=0;i<16;++i) CHECK(plugin_address()!=0 && plugin_access(-1)==71);
        puts("musl-loader: software FS in dynamically loaded module OK");
    } else {
        for(int i=0;i<16;++i) CHECK(plugin_fs_recover(i)==__builtin_thread_pointer());
        puts("musl-loader: lost FS recovery inside dynamically loaded module OK");
    }
    void (*plugin_write_relro)(void)=(void (*)(void))dlsym(handle,"plugin_write_relro"); CHECK(plugin_write_relro);
    CHECK(plugin_access(-1)==71 && plugin_access(99)==71); addresses[3]=(uintptr_t)plugin_address();
    CHECK(!dlsym(RTLD_DEFAULT,"plugin_access") && dlerror()); CHECK(!dlerror());
    void *global=dlopen(MODULE_ROOT "liblate.so",RTLD_NOW|RTLD_GLOBAL); CHECK(global==handle && dlsym(RTLD_DEFAULT,"plugin_access")== (void *)plugin_access);
    __atomic_store_n(&loaded,1,__ATOMIC_SEQ_CST);
    for(int i=0;i<2;++i) { void *result=0; CHECK(pthread_join(threads[i],&result)==0 && result==(void *)(uintptr_t)(400+i)); }
    CHECK(pthread_create(&threads[2],0,worker,(void *)2)==0); void *result=0; CHECK(pthread_join(threads[2],&result)==0 && result==(void *)402);
    for(int i=0;i<4;++i) for(int j=0;j<i;++j) CHECK(addresses[i]!=addresses[j]);
    CHECK(plugin_access(-1)==99 && app_tls==11 && needed_access(-1)==31);
    puts("musl-loader: late TLS/DTV for existing and new pthreads, alignment and isolation OK");
    M7_EVENT("dynamic_tls pass");
    Dl_info symbol; CHECK(dladdr((void *)plugin_access,&symbol) && symbol.dli_fname && strstr(symbol.dli_fname,"liblate.so"));
    CHECK(dl_iterate_phdr(inspect,0)==0 && phdrs>=4);
    CHECK(dlclose(global)==0 && dlclose(handle)==0 && plugin_access(-1)==99);
    for(int i=0;i<24;++i) { void *again=dlopen(MODULE_ROOT "liblate.so",RTLD_NOW); CHECK(again==handle && dlclose(again)==0 && plugin_ctor_count==1); }
    CHECK(dlclose((void *)1)!=0 && dlerror()); CHECK(!dlerror());
    CHECK(!dlopen(MODULE_ROOT "missing.so",RTLD_NOW) && dlerror());
    CHECK(!dlopen(MODULE_ROOT "libbroken.so",RTLD_NOW) && dlerror());
    for(int i=0;i<96;++i) CHECK(!dlopen(MODULE_ROOT "libbroken.so",RTLD_NOW) && dlerror());
    const char *profile=MODULE_ROOT "librejected.so.moco";
    unsigned char original,bad; int fd=open(profile,O_RDWR); CHECK(fd>=0 && pread(fd,&original,1,24)==1); bad=original^1;
    CHECK(pwrite(fd,&bad,1,24)==1 && !dlopen(MODULE_ROOT "librejected.so",RTLD_NOW) && dlerror());
    CHECK(pwrite(fd,&original,1,24)==1 && close(fd)==0 && plugin_ctor_count==1 && plugin_access(-1)==99);
    void *recovered=dlopen(MODULE_ROOT "librejected.so",RTLD_NOW|RTLD_LOCAL); CHECK(recovered && plugin_ctor_count==2);
    int (*second_access)(int)=(int (*)(int))dlsym(recovered,"plugin_access");
    CHECK(second_access && second_access(-1)==71 && second_access(88)==71 && plugin_access(-1)==99 && dlclose(recovered)==0);
    puts("musl-loader: TLS load rollback and recovery with a second module OK");
    CHECK(unlink(MODULE_ROOT "liblate.so")==0);
    int source=open(ORIGINAL_PLUGIN,O_RDONLY); fd=open(MODULE_ROOT "liblate.so",O_CREAT|O_EXCL|O_WRONLY,0644); CHECK(source>=0 && fd>=0);
    char bytes[4096]; ssize_t count;
    while((count=read(source,bytes,sizeof(bytes)))>0) CHECK(write(fd,bytes,(size_t)count)==count);
    CHECK(count==0 && close(source)==0 && close(fd)==0);
    void *recreated=dlopen(MODULE_ROOT "liblate.so",RTLD_NOW|RTLD_LOCAL); CHECK(recreated && recreated!=handle && plugin_ctor_count==3);
    int (*recreated_access)(int)=(int (*)(int))dlsym(recreated,"plugin_access");
    CHECK(recreated_access && recreated_access(-1)==71 && plugin_access(-1)==99 && dlclose(recreated)==0);
    puts("musl-loader: unlink/recreate keeps original module inode and TLS identity OK");
    puts("musl-loader: dlopen/dlsym scopes, dladdr/phdr, dlclose retention and errors OK");
    M7_EVENT("dlopen_dlclose pass");
    pid_t child=fork(); CHECK(child>=0);
    if(!child) { CHECK(plugin_pid()==getpid() && plugin_access(123)==99 && needed_access(77)==31); _Exit(23); }
    int status=0; CHECK(waitpid(child,&status,0)==child && WIFEXITED(status) && WEXITSTATUS(status)==23 && plugin_access(-1)==99 && needed_access(-1)==31);
    puts("musl-loader: dynamically mapped code/data/TLS survive fork banks OK");
    child=fork(); CHECK(child>=0);
    if(!child) { plugin_write_relro(); _Exit(91); }
    CHECK(waitpid(child,&status,0)==child && WIFSIGNALED(status) && WTERMSIG(status)==11);
    puts("musl-loader: dlopen module syscall profile and GNU_RELRO fault handler OK");
    return 0;
}
#endif
