/* SPDX-License-Identifier: GPL-2.0-or-later */
extern long linux_call(long,long,long,long,long,long);
static long call(long n,long a,long b,long c,long d,long e) { return linux_call(n,a,b,c,d,e); }
static void out(const char* s) { long n=0; while(s[n]) ++n; call(1,2,(long)s,n,0,0); }
#define STR2(x) #x
#define STR(x) STR2(x)
#define CHECK(x) do { if(!(x)) { out("clone TEST FAIL line=" STR(__LINE__) "\n"); return 90; } } while(0)
#define PTID 0x00100000UL
#define CTID 0x01000000UL
#define CLEAR 0x00200000UL
#define TLS 0x00080000UL
static volatile int childGlobal=-2;
static unsigned long childTls[16]={0xabcdef1234567890UL};
static unsigned load32(const unsigned char* p) { return (unsigned)p[0]|((unsigned)p[1]<<8)|((unsigned)p[2]<<16)|((unsigned)p[3]<<24); }
static int reap(long child,unsigned code) {
    int status=-1;
    CHECK(call(61,child,(long)&status,0,0,0)==child && (unsigned)status==code*256);
    return 0;
}
int terminal_main(long argc,char** argv,char** env) {
    (void)argv; (void)env; CHECK(argc==1);
    const long parent=call(39,0,0,0,0,0);
    volatile int parentTid=-1;
    long child=call(56,17|PTID|CTID|CLEAR,0,(long)&parentTid,(long)&childGlobal,0); CHECK(child>=0);
    if(!child) {
        CHECK(childGlobal==call(39,0,0,0,0,0) && parentTid==-1 && call(110,0,0,0,0,0)==parent);
        childGlobal=123; CHECK(!call(24,0,0,0,0,0)); call(60,23,0,0,0,0); CHECK(0);
    }
    CHECK(parentTid==child && childGlobal==-2 && !reap(child,23));
    unsigned char* map=(unsigned char*)call(9,0,8192,3,0x22,-1); CHECK((long)map>0);
    volatile int childTid=-3;
    unsigned long args[12]={0};
    args[0]=PTID|CTID|CLEAR|TLS; args[2]=(unsigned long)&childTid; args[3]=(unsigned long)(map+4094);
    args[4]=17; args[7]=(unsigned long)childTls;
    child=call(435,(long)args,88,0,0,0); CHECK(child>=0);
    if(!child) {
        unsigned long fsValue=0; __asm__ volatile("movq %%fs:0,%0" : "=r"(fsValue));
        CHECK(fsValue==childTls[0] && childTid==call(39,0,0,0,0,0) && load32(map+4094)==0);
        CHECK(!call(24,0,0,0,0,0)); call(60,29,0,0,0,0); CHECK(0);
    }
    CHECK(load32(map+4094)==(unsigned)child && childTid==-3 && !reap(child,29));
    unsigned long fs=99; CHECK(!call(158,0x1003,(long)&fs,0,0,0) && fs==0);
    // Minimum clone3 structure, zero extension and ignored invalid TID stores.
    for(unsigned i=0;i<12;++i) args[i]=0;
    args[0]=PTID|CTID|CLEAR; args[2]=1; args[3]=1; args[4]=17;
    child=call(435,(long)args,64,0,0,0); CHECK(child>=0);
    if(!child) { call(60,31,0,0,0,0); CHECK(0); }
    CHECK(!reap(child,31));
    args[0]=0; args[2]=args[3]=0;
    child=call(435,(long)args,96,0,0,0); CHECK(child>=0);
    if(!child) { call(60,33,0,0,0,0); CHECK(0); }
    CHECK(!reap(child,33));
    CHECK(call(435,1,88,0,0,0)==-14);
    CHECK(call(435,(long)args,63,0,0,0)==-22 && call(435,1,4097,0,0,0)==-7);
    args[11]=1; CHECK(call(435,(long)args,96,0,0,0)==-7); args[11]=0;
    args[0]=17; CHECK(call(435,(long)args,88,0,0,0)==-22);
    args[0]=0x100; CHECK(call(435,(long)args,88,0,0,0)==-95);
    args[0]=0; args[5]=0; args[6]=4096; CHECK(call(435,(long)args,88,0,0,0)==-22);
    args[5]=(unsigned long)map; CHECK(call(435,(long)args,88,0,0,0)==-95);
    args[5]=args[6]=0; args[4]=0; CHECK(call(435,(long)args,88,0,0,0)==-95);
    CHECK(call(56,17|0x800,0,0,0,0)==-22 && call(56,17|0x10000,0,0,0,0)==-22);
    CHECK(call(56,17|0x100,0,0,0,0)==-95 && call(56,17,(long)map,0,0,0)==-95);
    CHECK(call(56,17|TLS,0,0,0,0x800000000000UL)==-1);
    CHECK(!call(11,(long)map,8192,0,0,0));
    out("clone: native clone/clone3 processes, parent/child TIDs, private banks, TLS, wait and ABI rejection OK\n");
    return 0;
}
