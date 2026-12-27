/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Small freestanding Linux userspace shell, native x86-64, no host commands. */
typedef unsigned long usize;
extern long linux_call(long, long, long, long, long, long);
extern void desktop(void);
static char** environment;
static long sys(long n, long a, long b, long c) { return linux_call(n,a,b,c,0,0); }
static usize len(const char* s) { usize n=0; while(s[n]) ++n; return n; }
static void out(const char* s) { sys(1,1,(long)s,(long)len(s)); }
static int equal(const char* a,const char* b) { while(*a && *a==*b) { ++a; ++b; } return *a==*b; }
static long openfile(const char* p,long flags) { return linux_call(257,-100,(long)p,flags,0600,0); }
static void error(long value) { if(value<0) out("erro Linux na operacao\n"); }
static void number(long value) { char buffer[24]; int count=0; do { buffer[count++]=(char)('0'+value%10); value/=10; } while(value); while(count) sys(1,1,(long)&buffer[--count],1); }
static char* split(char* args) { while(*args && *args!=' ') ++args; if(*args) { *args++=0; while(*args==' ') ++args; } return args; }
static void copyfile(char* args) {
    char* destination=split(args);
    if(!*args || !*destination) { out("uso: cp origem destino\n"); return; }
    char temporary[300]; usize length=len(destination);
    if(length+10>=sizeof(temporary)) { out("caminho muito longo\n"); return; }
    usize i=0; for(;i<length;++i) temporary[i]=destination[i];
    const char suffix[]=".moco-tmp"; for(usize p=0;p<sizeof(suffix);++p) temporary[i++]=suffix[p];
    long source=openfile(args,0); if(source<0) { error(source); return; }
    long target=openfile(temporary,0xc1);
    if(target<0) { error(target); sys(3,source,0,0); return; }
    long result=0; char bytes[1024];
    for(;;) {
        long n=sys(0,source,(long)bytes,sizeof(bytes));
        if(n<=0) { result=n; break; }
        long done=0;
        while(done<n) { long written=sys(1,target,(long)(bytes+done),n-done); if(written<=0) { result=written<0?written:-5; break; } done+=written; }
        if(result) break;
    }
    if(!result) result=sys(74,target,0,0);
    sys(3,source,0,0); sys(3,target,0,0);
    if(!result) result=sys(82,(long)temporary,(long)destination,0);
    if(result) sys(87,(long)temporary,0,0);
    error(result);
}
static void chmodfile(char* args) {
    char* path=split(args); unsigned mode=0;
    if(!*args || !*path) { out("uso: chmod modo-octal caminho\n"); return; }
    for(char* p=args;*p;++p) { if(*p<'0' || *p>'7' || mode>0777) { out("modo invalido\n"); return; } mode=mode*8+(unsigned)(*p-'0'); }
    error(sys(90,(long)path,mode,0));
}
static void uname_command(void) {
    char u[390];
    if(sys(63,(long)u,0,0)<0) { out("uname falhou\n"); return; }
    out(u); out(" "); out(u+130); out(" "); out(u+260); out("\n");
}
static void list(const char* path) {
    long fd=openfile(*path?path:".",0x10000); char data[2048];
    if(fd<0) { error(fd); return; }
    for(;;) {
        long n=sys(217,fd,(long)data,sizeof(data));
        if(n<=0) { error(n); break; }
        long p=0;
        while(p+19<n) {
            unsigned short size=*(unsigned short*)(data+p+16);
            if(size<20 || p+size>n) break;
            data[p+size-1]=0; out(data+p+19); out("\n"); p+=size;
        }
    }
    sys(3,fd,0,0);
}
static void cat(const char* path) {
    long fd=openfile(path,0); char data[1024];
    if(fd<0) { error(fd); return; }
    for(;;) { long n=sys(0,fd,(long)data,sizeof(data)); if(n<=0) { error(n); break; } sys(1,1,(long)data,n); }
    sys(3,fd,0,0); out("\n");
}
static void writefile(char* args) {
    char* text=args; while(*text && *text!=' ') ++text;
    if(!*text) { out("uso: write caminho texto\n"); return; }
    *text++=0;
    long fd=openfile(args,0x241);
    if(fd<0) { error(fd); return; }
    error(sys(1,fd,(long)text,(long)len(text))); sys(1,fd,(long)"\n",1); error(sys(74,fd,0,0)); sys(3,fd,0,0);
}
static void graphics(void) {
    long fd=openfile("/dev/fb0",1);
    if(fd<0) { error(fd); return; }
    static unsigned pixels[1280];
    /* A Julia fractal computed by the Linux ELF and sent via framebuffer writes. */
    for(int y=0;y<720;++y) {
        for(int x=0;x<1280;++x) {
            double a=(x-640)/360.0,b=(y-360)/360.0; unsigned i=0;
            while(a*a+b*b<4.0 && i<96) { double next=a*a-b*b-0.7; b=2*a*b+0.27015; a=next; ++i; }
            pixels[x]=i==96?0xff081020u:0xff000000u|((i*7u%256u)<<16)|((i*13u%256u)<<8)|(i*23u%256u);
        }
        if(sys(1,fd,(long)pixels,sizeof(pixels))!=(long)sizeof(pixels)) { out("framebuffer falhou\n"); break; }
    }
    sys(3,fd,0,0); out("framebuffer: 1280x720 BGRA gerado pelo ELF Linux\n");
}
static void exec_command(char* args) {
    char* values[33]; unsigned count=0;
    while(*args) {
        while(*args==' ') ++args;
        if(!*args) break;
        if(count==32) { out("execve: argumentos demais\n"); return; }
        values[count++]=args;
        while(*args && *args!=' ') ++args;
        if(*args) *args++=0;
    }
    if(!count) { out("uso: exec caminho [argumentos]\n"); return; }
    values[count]=0;
    char* executable=values[0]; char** arguments=values;
    if(equal(values[0],"-a")) {
        if(count<3) { out("uso: exec -a nome caminho [argumentos]\n"); return; }
        executable=values[2]; values[2]=values[1]; arguments=values+2;
    }
    long result=linux_call(59,(long)executable,(long)arguments,(long)environment,0,0);
    if(result<0) { out("execve: falhou; programa anterior preservado; errno="); number(-result); out("\n"); }
    else out("ERRO: execve retornou apos sucesso\n");
}
static void wayland_command(int session) {
    long child=sys(57,0,0,0);
    if(child<0) { error(child); return; }
    if(!child) {
        char* arguments[]={"/bin/moco-wayland",session?"--session":0,session==2?"--recover":0,0};
        linux_call(59,(long)arguments[0],(long)arguments,(long)environment,0,0);
        sys(60,127,0,0); return;
    }
    int status=0;
    long result=linux_call(61,child,(long)&status,0,0,0);
    if(result<0) error(result);
    else { out("wayland: status="); number(status); out("\n"); }
}
static int shell_command(const char* executable) {
    if(!*executable) executable="/bin/busybox";
    long master=openfile("/dev/ptmx",0x102);
    if(master<0) { error(master); return 1; }
    int unlocked=0;
    long result=sys(16,master,0x40045431,(long)&unlocked);
    long slave=result<0 ? result : sys(16,master,0x5441,0x102);
    if(slave<0) { error(slave); sys(3,master,0,0); return 1; }
    unsigned short size[4]={24,80,0,0};
    result=sys(16,master,0x5414,(long)size);
    long child=result<0 ? result : sys(57,0,0,0);
    if(child<0) { error(child); sys(3,slave,0,0); sys(3,master,0,0); return 1; }
    if(!child) {
        long status=sys(112,0,0,0)<0 || sys(16,slave,0x540e,0)<0;
        for(int fd=0;fd<3;++fd) if(sys(33,slave,fd,0)!=fd) status=1;
        sys(3,master,0,0); if(slave>2) sys(3,slave,0,0);
        if(!status) {
            char* args[]={"sh","-i",0};
            linux_call(59,(long)executable,(long)args,(long)environment,0,0);
        }
        sys(60,127,0,0); return 1;
    }
    sys(3,slave,0,0);
    out("Shell Linux por PTY. Use exit para voltar ao terminal.\n");
    int inputClosed=0,failed=0;
    for(;;) {
        struct PollFd { int fd; short events,revents; } descriptors[2]={{(int)master,1,0},{inputClosed?-1:0,1,0}};
        long ready=sys(7,(long)descriptors,2,-1);
        if(ready==-4) continue;
        if(ready<0) { failed=1; break; }
        if(descriptors[0].revents) {
            char bytes[1024]; long count=sys(0,master,(long)bytes,sizeof(bytes));
            if(count==0 || count==-5) break; // PTY slave hangup
            if(count==-4 || count==-11) continue;
            if(count<0) { failed=1; break; }
            long done=0;
            while(done<count) {
                long written=sys(1,1,(long)(bytes+done),count-done);
                if(written==-4) continue;
                if(written<=0) { failed=1; break; }
                done+=written;
            }
            if(failed) break;
            continue;
        }
        if(descriptors[1].revents) {
            char byte=0; long count=sys(0,0,(long)&byte,1);
            if(count==-4 || count==-11) continue;
            if(count<0) { failed=1; break; }
            if(!count) { inputClosed=1; byte=4; } // canonical EOF, not a host command
            long sent; do { sent=sys(1,master,(long)&byte,1); } while(sent==-4);
            if(sent!=1) { if(sent!=-5) failed=1; break; }
            // Cooperatively run the shell after forwarding a complete line.
            // Prequeued script input belongs to this PTY until it exits.
            if(byte=='\n' || inputClosed) sys(24,0,0,0);
        }
    }
    sys(3,master,0,0);
    if(failed) sys(62,child,9,0);
    int status=0; long waited;
    do { waited=linux_call(61,child,(long)&status,0,0,0); } while(waited==-4);
    if(waited<0 || failed) out("shell: falha na sessao PTY\n");
    else {
        if(status&127) { out("shell: encerrado por sinal="); number(status&127); }
        else { out("shell: encerrado; codigo="); number((status>>8)&255); }
        out("\n");
    }
    return waited<0 || failed ? 1 : (status&127) ? 128+(status&127) : (status>>8)&255;
}
int terminal_main(long argc, char** argv, char** envp) {
    environment=envp;
    if(argc>1 && equal(argv[1],"--console")) return shell_command(argc>2?argv[2]:"/bin/sh");
    if(argc>1 && equal(argv[1],"--from-exec")) out("execve: nova imagem do terminal iniciada\n");
    out("MoCoLinux - terminal nativo experimental\nKernel Linux real. /home usa o disco quando montado. help lista comandos.\n");
    long busybox=openfile("/bin/busybox",0);
    if(busybox>=0) { sys(3,busybox,0,0); out("BusyBox disponivel: shell (PTY) ou exec /bin/busybox sh\n"); }
    char line[256];
    for(;;) {
        out("linux$ "); usize n=0; int overflow=0;
        for(;;) {
            struct PollFd { int fd; short events,revents; } input={0,1,0};
            if(sys(7,(long)&input,1,-1)<0) return 1;
            char c; long r=sys(0,0,(long)&c,1);
            if(r==-11) continue;
            if(r==0) { if(n) break; return 0; }
            if(r<0) return 1;
            if(c=='\n') break;
            if(c!='\r') { if(n+1<sizeof(line)) line[n++]=c; else overflow=1; }
        }
        line[n]=0; out(line); out("\n");
        if(overflow) { out("comando muito longo\n"); continue; }
        char* args=line; while(*args && *args!=' ') ++args;
        if(*args) { *args++=0; while(*args==' ') ++args; }
        if(equal(line,"exit")) { out("Sessao Linux encerrada.\n"); return 0; }
        if(equal(line,"help")) out("help uname pwd ls [dir] cd dir mkdir dir write arquivo texto cat arquivo echo texto graphics desktop wayland session session-recover shell [caminho-BusyBox] exec caminho [args] cp origem destino chmod modo caminho exit\n");
        else if(equal(line,"uname")) uname_command();
        else if(equal(line,"pwd")) { char path[4096]; long r=sys(79,(long)path,sizeof(path),0); if(r<0) error(r); else { out(path); out("\n"); } }
        else if(equal(line,"ls")) list(args);
        else if(equal(line,"cd")) error(sys(80,(long)args,0,0));
        else if(equal(line,"mkdir")) error(sys(83,(long)args,0700,0));
        else if(equal(line,"write")) writefile(args);
        else if(equal(line,"cat")) cat(args);
        else if(equal(line,"echo")) { out(args); out("\n"); }
        else if(equal(line,"graphics")) graphics();
        else if(equal(line,"desktop")) desktop();
        else if(equal(line,"wayland")) wayland_command(0);
        else if(equal(line,"session")) wayland_command(1);
        else if(equal(line,"session-recover")) wayland_command(2);
        else if(equal(line,"shell")) shell_command(args);
        else if(equal(line,"exec")) exec_command(args);
        else if(equal(line,"cp")) copyfile(args);
        else if(equal(line,"chmod")) chmodfile(args);
        else if(*line) out("comando desconhecido; use help\n");
    }
}



