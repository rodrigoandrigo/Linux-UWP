/* SPDX-License-Identifier: GPL-2.0-or-later */
extern long linux_call(long,long,long,long,long,long);
static long call(long n,long a,long b,long c) { return linux_call(n,a,b,c,0,0); }
static void out(const char* s) { long n=0; while(s[n]) ++n; call(1,1,(long)s,n); }
static int equal(const char* a,const char* b) { while(*a && *a==*b) { ++a; ++b; } return *a==*b; }
#define CHECK(test) do { if(!(test)) { out("tls TEST FAIL: " #test "\n"); return 100; } } while(0)
static struct { unsigned long self,value; } block;
static __thread volatile unsigned long initialized __attribute__((aligned(64))) = 0x1020304050607080UL;
static __thread volatile unsigned char zeroed[17];
static unsigned char tlsArea[4096] __attribute__((aligned(64)));
static unsigned long fs_read(void) { unsigned long value; __asm__ volatile("movq %%fs:8,%0":"=r"(value)); return value; }
int terminal_main(long argc,char** argv,char** envp) {
    unsigned long base=1;
    long status=call(158,0x1003,(long)&base,0);
    if(status==-95) { out("tls unavailable: Windows FSGSBASE feature is absent\n"); return 95; }
    CHECK(status==0 && base==0);
    if(argc==2 && equal(argv[1],"--after-tls")) {
        out("tls: exec reset FS to zero OK\n");
        char* next[]={"/bin/moco-terminal","--from-exec",0};
        call(59,(long)next[0],(long)next,(long)envp); CHECK(0);
    }
    block.self=(unsigned long)&block; block.value=0x123456789abcdef0UL;
    CHECK(call(158,0x1002,(long)&block,0)==0);
    CHECK(fs_read()==block.value);
    CHECK(call(158,0x1003,(long)&base,0)==0 && base==(unsigned long)&block);
    char uts[390]; CHECK(call(63,(long)uts,0,0)==0 && equal(uts,"Linux"));
    CHECK(fs_read()==block.value);
    for(int i=0;i<16;++i) { long delay[2]={0,1000000}; CHECK(call(35,(long)delay,0,0)==0); CHECK(fs_read()==block.value); }
    CHECK(call(158,0x1002,0x800000000000UL,0)==-1);
    CHECK(call(158,0x1003,1,0)==-14 && fs_read()==block.value);
    CHECK(call(158,0x1001,0,0)==-95 && call(158,0x1004,(long)&base,0)==-95);
    CHECK(call(158,0x7777,0,0)==-22 && fs_read()==block.value);
    out("tls: native FS loads across kernel calls and waits OK\n");
    unsigned long* auxiliary=(unsigned long*)envp; while(*auxiliary) ++auxiliary; ++auxiliary;
    struct Program { unsigned type,flags; unsigned long offset,address,physical,filesz,memsz,align; };
    struct Program* headers=0; unsigned long count=0,entrySize=0;
    for(;auxiliary[0];auxiliary+=2) {
        if(auxiliary[0]==3) headers=(struct Program*)auxiliary[1];
        if(auxiliary[0]==4) entrySize=auxiliary[1];
        if(auxiliary[0]==5) count=auxiliary[1];
    }
    CHECK(headers && entrySize==sizeof(*headers) && count>0 && count<128);
    struct Program* tls=0;
    for(unsigned long i=0;i<count;++i) if(headers[i].type==7) tls=&headers[i];
    CHECK(tls && tls->align<=64 && tls->memsz<2048 && tls->filesz<=tls->memsz);
    unsigned long alignment=tls->align?tls->align:1;
    unsigned long rounded=(tls->memsz+alignment-1)&~(alignment-1);
    unsigned char* tp=tlsArea+2048;
    unsigned char* tlsStart=tp-rounded;
    for(unsigned long i=0;i<tls->memsz;++i) tlsStart[i]=i<tls->filesz?((unsigned char*)tls->address)[i]:0;
    *(unsigned long*)tp=(unsigned long)tp;
    CHECK(call(158,0x1002,(long)tp,0)==0);
    CHECK(initialized==0x1020304050607080UL);
    for(int i=0;i<17;++i) CHECK(zeroed[i]==0);
    for(int i=0;i<16;++i) {
        ++initialized; zeroed[i]=(unsigned char)(i+1);
        long delay[2]={0,1000000}; CHECK(call(35,(long)delay,0,0)==0);
        CHECK(initialized==0x1020304050607081UL+(unsigned long)i && zeroed[i]==i+1);
    }
    out("tls: compiler local-exec template, zero fill and updates OK\n");
    char* args[]={argv[0],"--after-tls",0};
    call(59,(long)args[0],(long)args,(long)envp); CHECK(0);
}
