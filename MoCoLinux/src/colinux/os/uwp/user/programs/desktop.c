/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Minimal interactive graphical userspace running entirely in the Linux ELF. */
typedef unsigned long usize;
extern long linux_call(long,long,long,long,long,long);
static long call(long n,long a,long b,long c) { return linux_call(n,a,b,c,0,0); }
static unsigned frame[720][1280];
static const char* directory="/";
static const char* note="/desktop-note.txt";
static const unsigned char letters[36][7]={
 {14,17,17,31,17,17,17},{30,17,17,30,17,17,30},{14,17,16,16,16,17,14},
 {30,17,17,17,17,17,30},{31,16,16,30,16,16,31},{31,16,16,30,16,16,16},
 {14,17,16,23,17,17,15},{17,17,17,31,17,17,17},{31,4,4,4,4,4,31},
 {7,2,2,2,18,18,12},{17,18,20,24,20,18,17},{16,16,16,16,16,16,31},
 {17,27,21,21,17,17,17},{17,25,25,21,19,19,17},{14,17,17,17,17,17,14},
 {30,17,17,30,16,16,16},{14,17,17,17,21,18,13},{30,17,17,30,20,18,17},
 {15,16,16,14,1,1,30},{31,4,4,4,4,4,4},{17,17,17,17,17,17,14},
 {17,17,17,17,17,10,4},{17,17,17,21,21,27,17},{17,17,10,4,10,17,17},
 {17,17,10,4,4,4,4},{31,1,2,4,8,16,31},
 {14,17,19,21,25,17,14},{4,12,4,4,4,4,14},{14,17,1,2,4,8,31},
 {30,1,1,14,1,1,30},{2,6,10,18,31,2,2},{31,16,16,30,1,1,30},
 {14,16,16,30,17,17,14},{31,1,2,4,8,8,8},{14,17,17,14,17,17,14},{14,17,17,15,1,1,14}
};
static void rect(int x,int y,int w,int h,unsigned color) {
    for(int row=y;row<y+h && row<720;++row) for(int col=x;col<x+w && col<1280;++col)
        if(row>=0 && col>=0) frame[row][col]=color;
}
static void text(int x,int y,const char* s,unsigned color,int scale) {
    for(;*s && x<1200;++s,x+=6*scale) {
        unsigned char ch=(unsigned char)*s; if(ch>='a' && ch<='z') ch-=32;
        int index=ch>='A' && ch<='Z'?ch-'A':(ch>='0' && ch<='9'?ch-'0'+26:-1);
        if(index>=0) for(int row=0;row<7;++row) for(int col=0;col<5;++col)
            if(letters[index][row]&(16>>col)) rect(x+col*scale,y+row*scale,scale,scale,color);
        if(ch=='.') rect(x,y+6*scale,scale,scale,color);
        if(ch=='-' || ch=='_') rect(x,y+(ch=='_'?6:3)*scale,5*scale,scale,color);
        if(ch=='/') for(int row=0;row<7;++row) rect(x+(6-row)*scale/2,y+row*scale,scale,scale,color);
    }
}
static void output(const char* s) { usize n=0; while(s[n]) ++n; call(1,1,(long)s,n); }
static void present(void) {
    long fd=linux_call(257,-100,(long)"/dev/fb0",1,0,0);
    if(fd<0) return;
    for(int y=0;y<720;++y) if(call(1,fd,(long)frame[y],sizeof(frame[y]))!=(long)sizeof(frame[y])) break;
    call(3,fd,0,0);
}
static void draw(int created) {
    for(int y=0;y<720;++y) rect(0,y,1280,1,0xff101c30u+(unsigned)(y/32)*0x00010101u);
    text(40,30,"MOCOLINUX",0xffb8f5ceu,3);
    text(800,40,"LINUX 6.12 - NATIVE ELF",0xff97b6dcu,2);
    rect(130,90,1020,560,0xff080c14u); rect(130,90,1020,90,0xff223954u);
    text(160,120,directory[1]?"FILES /HOME":"FILES /",0xffeef6ffu,3);
    rect(820,112,170,48,0xff27734cu); text(838,129,"NEW FILE",0xffffffffu,2);
    rect(1010,112,120,48,0xff405576u); text(1022,129,"TERMINAL",0xffffffffu,2);
    text(170,205,"DIRECTORY CONTENTS FROM LINUX VFS",0xff84c9ffu,2);
    long fd=linux_call(257,-100,(long)directory,0x10000,0,0); int y=245;
    if(fd>=0) {
        char data[2048];
        for(;;) {
            long n=call(217,fd,(long)data,sizeof(data)); if(n<=0) break;
            for(long p=0;p+19<n && y<550;) {
                unsigned short size=*(unsigned short*)(data+p+16);
                if(size<20 || p+size>n) break;
                data[p+size-1]=0;
                rect(168,y-5,940,28,((y/32)&1)?0xff152237u:0xff101b2bu);
                text(185,y,data+p+19,0xffd4e5f8u,2); y+=32; p+=size;
            }
        }
        call(3,fd,0,0);
    }
    text(170,585,created?"FILE CREATED BY LINUX SYSCALLS":"CLICK NEW FILE OR TERMINAL - ESC RETURNS",0xffb8f5ceu,2);
    text(40,685,"EXPERIMENTAL GRAPHICAL SESSION",0xff90a8c8u,2);
    present();
}
void desktop(void) {
    long home=linux_call(257,-100,(long)"/home",0x10000,0,0);
    if(home>=0) { directory="/home"; note="/home/desktop-note.txt"; call(3,home,0,0); }
    long input=linux_call(257,-100,(long)"/dev/input/event0",0x800,0,0);
    if(input<0) { output("desktop: input indisponivel\n"); return; }
    draw(0); output("desktop: ready\n");
    int x=0,y=0,created=0;
    for(;;) {
        struct PollFd { int fd; short events,revents; } ready={(int)input,1,0};
        if(call(7,(long)&ready,1,-1)<0) break;
        struct Event { long seconds,microseconds; unsigned short type,code; int value; } event;
        long n=call(0,input,(long)&event,sizeof(event));
        if(n==-11) continue;
        if(n!=(long)sizeof(event)) break;
        if(event.type==3 && event.code==0) x=event.value;
        if(event.type==3 && event.code==1) y=event.value;
        if(event.type==1 && event.code==1 && event.value==1) break;
        if(event.type==1 && event.code==272 && event.value==1 && y>=112 && y<160) {
            if(x>=1010 && x<1130) break;
            if(x>=820 && x<990) {
                long fd=linux_call(257,-100,(long)note,0x241,0600,0);
                const char message[]="arquivo-criado-pela-interface-linux\n";
                if(fd>=0) { created=call(1,fd,(long)message,sizeof(message)-1)==sizeof(message)-1;
                    if(call(74,fd,0,0)<0) created=0; call(3,fd,0,0); }
                draw(created); output(created?"desktop: file created\n":"desktop: file error\n");
            }
        }
    }
    call(3,input,0,0); output("desktop: terminal\n");
}
