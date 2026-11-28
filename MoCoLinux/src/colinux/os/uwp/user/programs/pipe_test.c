/* SPDX-License-Identifier: GPL-2.0-or-later */
extern long linux_call(long,long,long,long,long,long);
static long call(long n,long a,long b,long c) { return linux_call(n,a,b,c,0,0); }
static void out(const char* s) { long n=0; while(s[n]) ++n; call(1,1,(long)s,n); }
static int equal(const char* a,const char* b) { while(*a && *a==*b) { ++a; ++b; } return *a==*b; }
static long parse(const char* s) { long n=0; while(*s>='0' && *s<='9') n=n*10+*s++-'0'; return n; }
static void number(long n,char* s) { char r[24]; int i=0,p=0; do { r[i++]=(char)('0'+n%10); n/=10; } while(n); while(i) s[p++]=r[--i]; s[p]=0; }
struct pollfd { int fd; short events,revents; };
_Static_assert(sizeof(struct pollfd)==8,"Linux pollfd");
#define CHECK(test) do { if(!(test)) { out("pipes TEST FAIL: " #test "\n"); return 100; } } while(0)
int terminal_main(long argc,char** argv,char** envp) {
    char bytes[16]={0};
    if(argc==4 && equal(argv[1],"--inherited")) {
        long readfd=parse(argv[2]),writefd=parse(argv[3]);
        CHECK(call(72,writefd,1,0)==-9);
        struct pollfd ready={(int)readfd,1,0};
        CHECK(call(7,(long)&ready,1,0)==1 && (ready.revents&0x11)==0x11);
        CHECK(call(0,readfd,(long)bytes,sizeof(bytes))==7 && equal(bytes,"inherit"));
        CHECK(call(0,readfd,(long)bytes,sizeof(bytes))==0);
        CHECK(call(3,readfd,0,0)==0);
        out("pipes: exec inheritance, CLOEXEC and drained EOF OK\n");
        char* next[]={"/bin/moco-terminal","--from-exec",0};
        call(59,(long)next[0],(long)next,(long)envp); CHECK(0);
    }
    CHECK(argc>=1);
    int pipe[2]={-100,-100};
    CHECK(call(293,(long)pipe,1,0)==-22 && pipe[0]==-100 && pipe[1]==-100);
    for(int i=0;i<16;++i) CHECK(call(293,1,0x800,0)==-14);
    CHECK(call(293,(long)pipe,0x80800,0)==0 && pipe[0]==3 && pipe[1]==4);
    CHECK(call(72,pipe[0],1,0)==1 && call(72,pipe[1],1,0)==1);
    CHECK((call(72,pipe[0],3,0)&0x800)!=0 && (call(72,pipe[1],3,0)&0x800)!=0);
    CHECK(call(0,pipe[0],(long)bytes,sizeof(bytes))==-11);
    struct pollfd polls[4]={{pipe[0],1,123},{pipe[1],4,123},{-1,1,123},{1000,0,123}};
    CHECK(call(7,(long)polls,4,0)==2 && polls[0].revents==0 && (polls[1].revents&4) && polls[2].revents==0 && polls[3].revents==0x20);
    struct Vector { void* data; unsigned long size; } vectors[2]={{"ab",2},{"c",1}};
    CHECK(call(20,pipe[1],1,1)==-14 && call(20,pipe[1],(long)vectors,1025)==-22);
    CHECK(call(20,pipe[1],(long)vectors,2)==3);
    polls[0].revents=0;
    long timeout[2]={0,50000000};
    CHECK(linux_call(271,(long)polls,1,(long)timeout,0,0)==1 && (polls[0].revents&1));
    CHECK(timeout[0]==0 && timeout[1]>=0 && timeout[1]<=50000000);
    long reader=call(32,pipe[0],0,0); CHECK(reader==5);
    vectors[0].data=bytes; vectors[0].size=1; vectors[1].data=bytes+1; vectors[1].size=2;
    CHECK(call(3,pipe[0],0,0)==0 && call(19,reader,(long)vectors,2)==3 && equal(bytes,"abc"));
    polls[0].fd=(int)reader;
    CHECK(call(7,(long)polls,1,0)==0);
    long before[2],after[2]; CHECK(call(228,1,(long)before,0)==0);
    CHECK(call(7,(long)polls,1,15)==0);
    CHECK(call(228,1,(long)after,0)==0);
    CHECK((after[0]-before[0])*1000000000+after[1]-before[1]>=10000000);
    timeout[0]=0; timeout[1]=1000000;
    CHECK(linux_call(271,0,0,(long)timeout,0,0)==0 && timeout[0]==0 && timeout[1]==0);
    timeout[1]=1000000000; CHECK(linux_call(271,0,0,(long)timeout,0,0)==-22);
    timeout[1]=0;
    CHECK(linux_call(271,(long)polls,1,(long)timeout,1,8)==-95);
    CHECK(linux_call(271,(long)polls,1,1,0,0)==-14);
    CHECK(call(7,1,1,0)==-14 && call(7,0,65,0)==-22);
    CHECK(call(1,pipe[1],(long)"abc",3)==3 && call(3,pipe[1],0,0)==0);
    polls[0].events=0;
    CHECK(call(7,(long)polls,1,0)==1 && (polls[0].revents&0x10));
    CHECK(call(0,reader,(long)bytes,sizeof(bytes))==3 && call(0,reader,(long)bytes,sizeof(bytes))==0);
    CHECK(call(3,reader,0,0)==0);
    out("pipes: nonblocking data, poll readiness, timeout and HUP OK\n");
    CHECK(call(22,(long)pipe,0,0)==0 && pipe[0]==3 && pipe[1]==4);
    CHECK(call(1,pipe[1],(long)"legacy",6)==6 && call(0,pipe[0],(long)bytes,6)==6);
    CHECK(call(3,pipe[0],0,0)==0 && call(3,pipe[1],0,0)==0);
    long allocated[64]; int count=0;
    while(count<60) { long fd=call(32,1,0,0); CHECK(fd>=3); allocated[count++]=fd; }
    pipe[0]=pipe[1]=-100;
    CHECK(call(293,(long)pipe,0x800,0)==-24 && pipe[0]==-100 && pipe[1]==-100);
    long last=call(32,1,0,0); CHECK(last==63 && call(3,last,0,0)==0);
    while(count) CHECK(call(3,allocated[--count],0,0)==0);
    out("pipes: bad pointers/flags, legacy pipe and pair-allocation rollback OK\n");
    CHECK(call(293,(long)pipe,0x800,0)==0 && call(72,pipe[1],2,1)==0);
    CHECK(call(1,pipe[1],(long)"inherit",7)==7);
    char readText[24],writeText[24]; number(pipe[0],readText); number(pipe[1],writeText);
    char* args[]={argv[0],"--inherited",readText,writeText,0};
    call(59,(long)args[0],(long)args,(long)envp); CHECK(0);
}
