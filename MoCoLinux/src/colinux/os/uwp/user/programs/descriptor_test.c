/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Real Linux open-file-description and exec inheritance regression. */
extern long linux_call(long,long,long,long,long,long);
static long call(long n,long a,long b,long c) { return linux_call(n,a,b,c,0,0); }
static int equal(const char* a,const char* b) { while(*a && *a==*b) { ++a; ++b; } return *a==*b; }
static void out(const char* s) { long n=0; while(s[n]) ++n; call(1,1,(long)s,n); }
static void number(long n,char* s) { char r[24]; int i=0,p=0; do { r[i++]=(char)('0'+n%10); n/=10; } while(n); while(i) s[p++]=r[--i]; s[p]=0; }
static long parse(const char* s) { long n=0; while(*s>='0' && *s<='9') n=n*10+*s++-'0'; return n; }
#define CHECK(test) do { if(!(test)) { out("descriptors TEST FAIL: " #test "\n"); return 100; } } while(0)
int terminal_main(long argc,char** argv,char** envp) {
    if(argc==6 && equal(argv[1],"--inherited")) {
        long keep=parse(argv[2]); char value[8]={0};
        CHECK(call(72,parse(argv[3]),1,0)==-9);
        CHECK(call(72,parse(argv[4]),1,0)==-9);
        CHECK(call(72,parse(argv[5]),1,0)==-9);
        CHECK(call(72,keep,1,0)==0);
        CHECK(call(0,keep,(long)value,4)==4 && equal(value,"abcZ"));
        CHECK(call(3,keep,0,0)==0);
        out("descriptors: exec CLOEXEC and inherited file offset OK\n");
        char* next[]={"/bin/moco-terminal","--from-exec",0};
        call(59,(long)next[0],(long)next,(long)envp);
        CHECK(0);
    }
    CHECK(argc>=1);
    long fd=linux_call(257,-100,(long)"/home/descriptors.txt",0x242,0600,0);
    CHECK(fd>=3);
    CHECK(call(1,fd,(long)"abc",3)==3);
    CHECK(call(8,fd,0,0)==0);
    long copy=call(32,fd,0,0); CHECK(copy>=3 && copy!=fd);
    char value[8]={0};
    CHECK(call(0,fd,(long)value,1)==1 && value[0]=='a');
    CHECK(call(0,copy,(long)value,1)==1 && value[0]=='b');
    CHECK(call(72,copy,4,0x402)==0);
    CHECK((call(72,fd,3,0)&0x400)!=0);
    CHECK(call(8,fd,0,0)==0 && call(1,fd,(long)"Z",1)==1);
    CHECK(call(72,fd,4,2)==0 && (call(72,copy,3,0)&0x400)==0);
    CHECK(call(72,copy,2,1)==0 && call(72,copy,1,0)==1 && call(72,fd,1,0)==0);
    CHECK(call(33,copy,copy,0)==copy && call(72,copy,1,0)==1);
    CHECK(call(292,copy,copy,0)==-22 && call(292,copy,53,1)==-22);
    CHECK(call(33,fd,64,0)==-9 && call(72,fd,0,64)==-22);
    long minimum=call(72,copy,0,20); CHECK(minimum==20 && call(72,minimum,1,0)==0);
    CHECK(call(72,fd,1030,60)==60 && call(72,60,1,0)==1);
    CHECK(call(292,fd,53,0x80000)==53 && call(72,53,1,0)==1);
    long replace=linux_call(257,-100,(long)"/home/replaced.txt",0x242,0600,0);
    CHECK(replace>=3 && call(33,replace,54,0)==54 && call(3,replace,0,0)==0);
    CHECK(call(33,fd,54,0)==54 && call(33,-1,54,0)==-9);
    CHECK(call(8,54,0,0)==0 && call(0,54,(long)value,4)==4);
    CHECK(value[0]=='a' && value[3]=='Z');
    out("descriptors: shared offsets, append flags and dup replacement OK\n");
    long savedOut=call(32,1,0,0), savedIn=call(32,0,0,0);
    CHECK(savedOut>=3 && savedIn>=3);
    CHECK(call(33,fd,1,0)==1 && call(8,1,0,0)==0);
    CHECK(call(1,1,(long)"abcZ",4)==4);
    CHECK(call(33,savedOut,1,0)==1 && call(3,savedOut,0,0)==0);
    CHECK(call(8,fd,0,0)==0 && call(33,fd,0,0)==0);
    CHECK(call(0,0,(long)value,4)==4 && value[3]=='Z');
    CHECK(call(33,savedIn,0,0)==0 && call(3,savedIn,0,0)==0);
    CHECK(call(3,1,0,0)==0);
    long reopened=linux_call(257,-100,(long)"/home/descriptors.txt",0,0,0);
    /* Lowest unused slot is stdout; restore it from stderr's console sink. */
    if(reopened!=1 || call(33,2,1,0)!=1) return 101;
    out("descriptors: stdin/stdout redirection and lowest-free open OK\n");
    long allocated[64]; int count=0; long next;
    while((next=call(32,fd,0,0))>=0 && count<64) allocated[count++]=next;
    CHECK(next==-24 && count>0 && count<64);
    while(count) CHECK(call(3,allocated[--count],0,0)==0);
    CHECK(call(3,copy,0,0)==0 && call(3,minimum,0,0)==0 && call(3,54,0,0)==0);
    CHECK(call(72,fd,2,1)==0 && call(8,fd,0,0)==0);
    long keep=call(32,fd,0,0); CHECK(keep>=3 && call(72,keep,1,0)==0);
    char keepText[24],fdText[24]; number(keep,keepText); number(fd,fdText);
    char* args[]={argv[0],"--inherited",keepText,fdText,"53","60",0};
    call(59,(long)args[0],(long)args,(long)envp);
    CHECK(0);
}
