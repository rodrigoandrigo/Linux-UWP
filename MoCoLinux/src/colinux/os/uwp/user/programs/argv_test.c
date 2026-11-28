/* SPDX-License-Identifier: GPL-2.0-or-later */
/* An independent static Linux program used to validate real execve transitions. */
extern long linux_call(long,long,long,long,long,long);
static long call(long n,long a,long b,long c) { return linux_call(n,a,b,c,0,0); }
static int equal(const char* a,const char* b) { while(*a && *a==*b) { ++a; ++b; } return *a==*b; }
static void out(const char* s) { long n=0; while(s[n]) ++n; call(1,1,(long)s,n); }
static void number(long value,char* s) { char reverse[24]; int n=0; do { reverse[n++]=(char)('0'+value%10); value/=10; } while(value); int p=0; while(n) s[p++]=reverse[--n]; s[p]=0; }
static int parse(const char* s) { int n=0; while(*s>='0' && *s<='9') n=n*10+*s++-'0'; return n; }
int terminal_main(long argc,char** argv,char** envp) {
#ifdef MOCO_IMPORTED_PROGRAM
    out("external ELF: source build outside app\n");
#endif
    int home=0;
    for(char** p=envp;*p;++p) if(equal(*p,"HOME=/home")) home=1;
    if(!home) { out("execve TEST FAIL: environment\n"); return 110; }
    if(argc==3 && equal(argv[1],"hello") && equal(argv[2],"Linux")) {
        out("execve: argc argv envp OK\n");
        char uts[390];
        if(call(63,(long)uts,0,0) || !equal(uts,"Linux")) return 111;
        long fd=linux_call(257,-100,(long)"/home/exec-probe.txt",0x242,0600,0);
        const char payload[]="exec-fd-ok\n";
        if(fd<0 || call(1,fd,(long)payload,sizeof(payload)-1)!=sizeof(payload)-1 || call(74,fd,0,0)) return 112;
        call(3,fd,0,0);
        long closed=linux_call(257,-100,(long)"/home/exec-probe.txt",0x80000,0,0);
        long keep=linux_call(257,-100,(long)"/home/exec-probe.txt",0,0,0);
        if(closed<0 || keep<0) return 113;
        char* missing[]={"/bin/missing",0};
        if(linux_call(59,(long)missing[0],(long)missing,(long)envp,0,0)!=-2) return 119;
        if(linux_call(59,(long)argv[0],1,(long)envp,0,0)!=-14) return 120;
        char* tooMany[34]; for(int i=0;i<33;++i) tooMany[i]="x"; tooMany[33]=0;
        if(linux_call(59,(long)argv[0],(long)tooMany,(long)envp,0,0)!=-7) return 121;
        char profile[512]; int length=0; while(argv[0][length] && length<500) { profile[length]=argv[0][length]; ++length; }
        if(argv[0][length]) return 122;
        const char suffix[]=".moco"; for(int i=0;i<6;++i) profile[length+i]=suffix[i];
        long meta=linux_call(257,-100,(long)profile,2,0,0); unsigned char hashByte;
        if(meta<0 || call(8,meta,24,0)!=24 || call(0,meta,(long)&hashByte,1)!=1) return 123;
        hashByte^=255;
        if(call(8,meta,24,0)!=24 || call(1,meta,(long)&hashByte,1)!=1 || call(74,meta,0,0)) return 124;
        long rejected=linux_call(59,(long)argv[0],(long)argv,(long)envp,0,0);
        hashByte^=255;
        if(call(8,meta,24,0)!=24 || call(1,meta,(long)&hashByte,1)!=1 || call(74,meta,0,0)) return 125;
        call(3,meta,0,0);
        if(rejected!=-8) return 126;
        char preserved[16]={0};
        if(call(0,closed,(long)preserved,11)!=11 || !equal(preserved,"exec-fd-ok\n")) return 127;
        out("execve: hash/EFAULT/E2BIG rejection and failed-exec descriptor preservation OK\n");
        char first[24],second[24]; number(closed,first); number(keep,second);
        char* next[]={"/bin/moco-argv","--fdcheck",first,second,0};
        linux_call(59,(long)next[0],(long)next,(long)envp,0,0);
        out("execve TEST FAIL: self exec returned\n"); return 114;
    }
    if(argc==4 && equal(argv[1],"--fdcheck")) {
        char bytes[64]={0};
        if(call(0,parse(argv[2]),(long)bytes,sizeof(bytes))!=-9) return 115;
        if(call(0,parse(argv[3]),(long)bytes,sizeof(bytes)-1)!=11 || !equal(bytes,"exec-fd-ok\n")) return 116;
        call(3,parse(argv[3]),0,0);
        out("execve: CLOEXEC and inherited descriptor OK\n");
        char* next[]={"/bin/moco-terminal","--from-exec",0};
        linux_call(59,(long)next[0],(long)next,(long)envp,0,0);
        out("execve TEST FAIL: terminal exec returned\n"); return 117;
    }
    out("usage: exec /bin/moco-argv hello Linux\n"); return 118;
}
