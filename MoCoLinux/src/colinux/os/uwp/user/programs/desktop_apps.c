/* SPDX-License-Identifier: GPL-2.0-or-later */
#define _GNU_SOURCE
#include "wayland_app.h"
#include "session_ipc.h"
#include "session_lifecycle.h"
#include "desktop_font.h"
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <fcntl.h>
#include <dirent.h>
#include <signal.h>
#include <time.h>
#define TEXT_LIMIT 16384
struct desktop {
    int mode,light,ticks,master,shell,dirty_doc,cols,rows,cx,cy,escape,params[4],parameter;
    unsigned revision; size_t length,cursor;
    char home[400],directory[600],path[600],status[240],text[TEXT_LIMIT+1],names[64][256];
    unsigned char is_directory[64],cells[40][120]; int count;
    uint32_t *pixels; struct app *app;
};
static struct app *signal_app;
static void stop(int sig) { (void)sig; if(signal_app) signal_app->running=0; }
static void status(struct desktop *d,const char *message) { snprintf(d->status,sizeof d->status,"%s",message); d->app->dirty=1; }
static int request(struct desktop *d,const char *message,char *reply,size_t size)
{
    if(session_request(message,reply,size)) { printf("%s: service request %s errno=%d\n",d->app->name,message,errno);status(d,"Session service unavailable; retrying"); return -1; }
    if(strncmp(reply,"OK",2)) { printf("%s: service reply %s\n",d->app->name,reply);status(d,reply); return -1; } return 0;
}
static int atomic_save(const char *path,const char *data,size_t size)
{
    char temporary[650]; if(snprintf(temporary,sizeof temporary,"%s.moco-tmp",path)>=(int)sizeof temporary) return -1;
    int fd=open(temporary,O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC,0600); if(fd<0) return -1;
    size_t done=0; int failed=0;
    while(done<size) { ssize_t n=write(fd,data+done,size-done); if(n<0 && errno==EINTR) continue; if(n<=0) { failed=1;break; } done+=(size_t)n; }
    if(fsync(fd)) failed=1; if(close(fd)) failed=1;
    if(!failed && !rename(temporary,path)) return 0; unlink(temporary);return -1;
}
static void refresh(struct desktop *d)
{
    DIR *directory=opendir(d->directory); if(!directory) { status(d,strerror(errno)); return; }
    d->count=0; struct dirent *entry;
    while(d->count<64 && (entry=readdir(directory))) {
        if(!strcmp(entry->d_name,".") || !strcmp(entry->d_name,"..")) continue;
        snprintf(d->names[d->count],256,"%s",entry->d_name);
        char path[900]; struct stat info; snprintf(path,sizeof path,"%s/%s",d->directory,entry->d_name);
        d->is_directory[d->count]=!stat(path,&info) && S_ISDIR(info.st_mode); ++d->count;
    }
    closedir(directory); d->app->dirty=1; printf("files: refreshed %s entries=%d\n",d->directory,d->count);
}
static void open_document(struct desktop *d,const char *path)
{
    if(d->dirty_doc) { status(d,"Save current changes before opening another document"); return; }
    char data[TEXT_LIMIT+1]; FILE *file=fopen(path,"rb");
    if(!file && errno!=ENOENT) { status(d,strerror(errno)); return; }
    size_t n=file?fread(data,1,sizeof data,file):0; int failed=file?ferror(file):0; if(file) fclose(file);
    if(failed || n>TEXT_LIMIT || memchr(data,0,n)) { status(d,"Text only: document must be at most 16 KiB, without NUL"); return; }
    memcpy(d->text,data,n); d->text[n]=0;d->length=n;d->cursor=n;snprintf(d->path,sizeof d->path,"%s",path);
    status(d,"Ctrl+S saves; Ctrl+Q closes; printable US keyboard"); printf("editor: opened %s bytes=%zu\n",path,n);
}
static void save_document(struct desktop *d)
{
    if(!atomic_save(d->path,d->text,d->length)) {
        d->dirty_doc=0;status(d,"Saved to Linux filesystem"); printf("editor: saved %s bytes=%zu\n",d->path,d->length);
        char reply[SESSION_MESSAGE]; request(d,"NOTIFY Document saved",reply,sizeof reply);
    } else status(d,strerror(errno));
}
static void newline(struct desktop *d)
{
    d->cx=0; if(++d->cy>=d->rows) { memmove(d->cells[0],d->cells[1],sizeof d->cells[0]*(d->rows-1)); memset(d->cells[d->rows-1],' ',120); d->cy=d->rows-1; }
}
static void terminal_byte(struct desktop *d,unsigned char ch)
{
    if(d->escape==1) { d->escape=ch=='['?2:0; memset(d->params,0,sizeof d->params); d->parameter=0; return; }
    if(d->escape==2) {
        if(ch>='0' && ch<='9') { if(d->params[d->parameter]<1000) d->params[d->parameter]=d->params[d->parameter]*10+ch-'0';return; }
        if(ch==';') { if(d->parameter<3) ++d->parameter;return; }
        int n=d->params[0]?d->params[0]:1;
        if(ch=='H' || ch=='f') { d->cy=d->params[0]?d->params[0]-1:0;d->cx=d->params[1]?d->params[1]-1:0; }
        if(ch=='A') d->cy-=n; if(ch=='B') d->cy+=n; if(ch=='C') d->cx+=n; if(ch=='D') d->cx-=n;
        if(ch=='J' && (d->params[0]==2 || !d->params[0])) memset(d->cells,' ',sizeof d->cells);
        if(ch=='K') memset(d->cells[d->cy]+d->cx,' ',d->cols-d->cx);
        d->cy=d->cy<0?0:d->cy>=d->rows?d->rows-1:d->cy; d->cx=d->cx<0?0:d->cx>=d->cols?d->cols-1:d->cx;
        d->escape=0;return;
    }
    if(ch==27) { d->escape=1;return; }
    if(ch=='\r') d->cx=0; else if(ch=='\n') newline(d); else if(ch==8 || ch==127) { if(d->cx) --d->cx; }
    else if(ch=='\t') { do { terminal_byte(d,' '); } while(d->cx%8); }
    else if(ch>=32) { d->cells[d->cy][d->cx++]=ch; if(d->cx>=d->cols) newline(d); }
}
static int start_terminal(struct desktop *d)
{
    int master=open("/dev/ptmx",O_RDWR|O_NOCTTY|O_NONBLOCK|O_CLOEXEC),unlocked=0;
    if(master<0 || ioctl(master,0x40045431,&unlocked)) { if(master>=0) close(master);return -1; }
    int slave=ioctl(master,0x5441,O_RDWR|O_NOCTTY|O_CLOEXEC); if(slave<0) { close(master);return -1; }
    struct { unsigned short rows,cols,x,y; } size={12,80,0,0}; ioctl(master,0x5414,&size);
    int child=fork(); if(!child) {
        if(setsid()<0) _exit(126);
        for(int fd=0;fd<3;++fd) if(dup2(slave,fd)<0) _exit(126);
        close(master);if(slave>2) close(slave);chdir(d->home);
        setenv("TERM","vt100",1);setenv("PS1","moco$ ",1);setenv("PATH","/bin",1);
        execl("/bin/busybox","sh","-i",NULL);_exit(127);
    }
    close(slave);if(child<0) { close(master);return -1; }
    d->master=master;d->shell=child;memset(d->cells,' ',sizeof d->cells);printf("terminal: BusyBox PTY started pid=%d\n",child);return 0;
}
int desktop_init(struct app *a)
{
    struct desktop *d=calloc(1,sizeof *d); if(!d) return -1; a->desktop=d;d->app=a;d->master=-1;d->cols=80;d->rows=12;
    if(!strcmp(a->name,"files")) d->mode=0;else if(!strcmp(a->name,"editor")) d->mode=1;else if(!strcmp(a->name,"terminal")) d->mode=2;else return -1;
    const char *home=getenv("HOME");if(!home || strlen(home)>=sizeof d->home) return -1;strcpy(d->home,home);snprintf(d->directory,sizeof d->directory,"%s/Documents",home);
    signal_app=a;signal(SIGTERM,stop);signal(SIGINT,stop);
    if(!d->mode) refresh(d);if(d->mode==2 && start_terminal(d)) { perror("terminal PTY");return -1; }
    lifecycle_register(2u<<d->mode);status(d,"Session ready");return 0;
}
static void rectangle(struct desktop *d,int x,int y,int w,int h,uint32_t color)
{
    for(int j=y<0?0:y;j<y+h && j<d->app->height;++j) for(int i=x<0?0:x;i<x+w && i<d->app->width;++i) d->pixels[j*d->app->width+i]=color;
}
static void text(struct desktop *d,int x,int y,const char *s,uint32_t color)
{
    int left=x;for(;*s;++s) { unsigned char c=*s;if(c=='\n') { x=left;y+=16;continue; } if(x+8>d->app->width-12) {x=left;y+=16;} if(y+14>d->app->height) break;
        for(int row=0;row<8;++row) for(int col=0;col<8;++col) if(desktop_font[c*8+row]&(128>>col)) rectangle(d,x+col,y+row*2,1,2,color); x+=8;
    }
}
void desktop_paint(struct app *a,uint32_t *pixels)
{
    struct desktop *d=a->desktop;d->pixels=pixels;uint32_t bg=d->light?0xffedf2f6:0xff142132,fg=d->light?0xff142132:0xffdce9f5;
    rectangle(d,0,0,a->width,a->height,bg);rectangle(d,0,0,a->width,30,0xff234563);rectangle(d,a->width-32,2,30,26,0xff9f3948);
    text(d,12,6,d->mode==0?"MoCo Files":d->mode==1?"MoCo Editor":"MoCo Terminal - BusyBox",0xffffffff);text(d,a->width-24,6,"X",0xffffffff);
    if(!d->mode) {
        text(d,12,42,"[New] [Home] [Docs] [Refresh]",fg);text(d,12,68,"[Editor] [Terminal] [Theme]",fg);text(d,12,94,"[Restart service] [Log out]",fg);
        text(d,12,126,d->directory,fg);
        for(int i=0;i<d->count && 160+i*24<a->height-36;++i) { char line[280];snprintf(line,sizeof line,"%s %s",d->is_directory[i]?"[DIR]":"     ",d->names[i]);text(d,12,160+i*24,line,fg); }
    } else if(d->mode==1) {
        text(d,12,40,d->path,fg);
        int cols=(a->width-24)/8,rows=(a->height-110)/16;cols=cols<1?1:cols;rows=rows<1?1:rows;
        int x=0,y=0;size_t start=0;
        for(size_t i=0;i<d->cursor;++i) {if(d->text[i]=='\n' || ++x>=cols) {x=0;++y;} }
        int skip=y>=rows?y-rows+1:0;x=0;y=0;
        while(skip>0 && start<d->length) {if(d->text[start]=='\n' || ++x>=cols) {x=0;--skip;}++start;}
        text(d,12,70,d->text+start,fg);x=0;y=0;
        for(size_t i=start;i<d->cursor;++i) {if(d->text[i]=='\n' || ++x>=cols) {x=0;++y;} }
        rectangle(d,12+x*8,70+y*16,1,14,0xff45ba93);
    }
    else {
        int cols=(a->width-24)/8,rows=(a->height-68)/16;cols=cols<2?2:cols>120?120:cols;rows=rows<2?2:rows>40?40:rows;
        if(cols!=d->cols || rows!=d->rows) {d->cols=cols;d->rows=rows;d->cx=d->cx>=cols?cols-1:d->cx;d->cy=d->cy>=rows?rows-1:d->cy;struct {unsigned short r,c,x,y;} size={rows,cols,0,0};ioctl(d->master,0x5414,&size);}
        for(int y=0;y<d->rows;++y) {char line[121];memcpy(line,d->cells[y],d->cols);line[d->cols]=0;text(d,12,40+y*16,line,fg);}
        rectangle(d,12+d->cx*8,54+d->cy*16,8,2,0xff64d9b2);
    }
    rectangle(d,0,a->height-26,a->width,26,d->light?0xffd3e1eb:0xff0d1725);text(d,10,a->height-23,d->status,fg);
}
void desktop_key(struct app *a,uint32_t code,uint32_t state)
{
    struct desktop *d=a->desktop;if(!state || !a->xkb_state) return;
    int control=xkb_state_mod_name_is_active(a->xkb_state,XKB_MOD_NAME_CTRL,XKB_STATE_MODS_EFFECTIVE)>0;
    if(control && code==16) {a->running=0;return;}
    if(d->mode==1 && control && code==31) {save_document(d);return;}
    if(!d->mode) { if(code==63) refresh(d);return; }
    char bytes[64];int n=xkb_state_key_get_utf8(a->xkb_state,code+8,bytes,sizeof bytes);
    if(d->mode==2) {
        if(control && code==46) {kill(-d->shell,SIGINT);return;}
        const char *sequence=NULL;if(code==103) sequence="\033[A";if(code==108) sequence="\033[B";if(code==106) sequence="\033[C";if(code==105) sequence="\033[D";
        if(sequence) {n=(int)strlen(sequence);memcpy(bytes,sequence,n);}else if(code==28) {bytes[0]='\r';n=1;}else if(code==14) {bytes[0]=127;n=1;}
        if(n>0 && n<(int)sizeof bytes && write(d->master,bytes,n)!=n) status(d,"PTY write failed");return;
    }
    if(code==105 && d->cursor) {do {--d->cursor;}while(d->cursor && (d->text[d->cursor]&0xc0)==0x80);}
    else if(code==106 && d->cursor<d->length) {do {++d->cursor;}while(d->cursor<d->length && (d->text[d->cursor]&0xc0)==0x80);}
    else if(code==102) {while(d->cursor && d->text[d->cursor-1]!='\n') --d->cursor;}
    else if(code==107) {while(d->cursor<d->length && d->text[d->cursor]!='\n') ++d->cursor;}
    else if(code==111 && d->cursor<d->length) {size_t end=d->cursor+1;while(end<d->length && (d->text[end]&0xc0)==0x80) ++end;memmove(d->text+d->cursor,d->text+end,d->length-end+1);d->length-=end-d->cursor;d->dirty_doc=1;}
    else if(code==14) {if(d->cursor) {size_t previous=d->cursor;do {--previous;}while(previous && (d->text[previous]&0xc0)==0x80);memmove(d->text+previous,d->text+d->cursor,d->length-d->cursor+1);d->length-=d->cursor-previous;d->cursor=previous;d->dirty_doc=1;}}
    else {
        if(code==28) {bytes[0]='\n';n=1;}
        if(!control && n>0 && n<(int)sizeof bytes && ((unsigned char)bytes[0]>=32 || bytes[0]=='\n') && d->length+n<=TEXT_LIMIT) {memmove(d->text+d->cursor+n,d->text+d->cursor,d->length-d->cursor+1);memcpy(d->text+d->cursor,bytes,n);d->cursor+=n;d->length+=n;d->dirty_doc=1;}
    }
    if(d->dirty_doc) {
        status(d,"Modified - Ctrl+S saves; Ctrl+Q preserves recovery");
        printf("editor: buffer bytes=%zu\n",d->length);
        if(n==1 && (unsigned char)bytes[0]>=32) printf("editor: typed=%u bytes=%zu\n",(unsigned char)bytes[0],d->length);
    }
    a->dirty=1;
}
void desktop_button(struct app *a,uint32_t button,uint32_t state)
{
    if(button!=272 || !state) return;struct desktop *d=a->desktop;char reply[SESSION_MESSAGE],command[SESSION_MESSAGE];
    if(a->py<30 && a->px>=a->width-36) {a->running=0;return;} if(d->mode) return;
    if(a->py>=38 && a->py<62) {
        if(a->px<60) {
            char path[700];snprintf(path,sizeof path,"%s/note.txt",d->directory);int fd=open(path,O_CREAT|O_EXCL|O_WRONLY|O_CLOEXEC,0600);
            if(fd>=0) {fsync(fd);close(fd);printf("files: created %s\n",path);} else if(errno!=EEXIST) {status(d,strerror(errno));return;}
            snprintf(command,sizeof command,"OPEN %s",path);request(d,command,reply,sizeof reply);refresh(d);
        } else if(a->px<116) {snprintf(d->directory,sizeof d->directory,"%s",d->home);refresh(d);}
        else if(a->px<172) {snprintf(d->directory,sizeof d->directory,"%s/Documents",d->home);refresh(d);}else refresh(d);
    } else if(a->py>=64 && a->py<88) {
        const char *command=a->px<84?"LAUNCH editor":a->px<180?"LAUNCH terminal":d->light?"THEME dark":"THEME light";
        request(d,command,reply,sizeof reply);
    } else if(a->py>=90 && a->py<116) request(d,a->px<150?"RESTART":"LOGOUT",reply,sizeof reply);
    else if(a->py>=156) {
        int index=(a->py-156)/24;if(index>=d->count) return;
        char path[900];snprintf(path,sizeof path,"%s/%s",d->directory,d->names[index]);
        if(d->is_directory[index]) {if(strlen(path)<sizeof d->directory) {strcpy(d->directory,path);refresh(d);}}
        else {snprintf(command,sizeof command,"OPEN %.900s",path);request(d,command,reply,sizeof reply);}
    }
}
void desktop_idle(struct app *a)
{
    struct desktop *d=a->desktop;
    const unsigned role=2u<<d->mode;const long generation=lifecycle_checkpoint(role);
    if(generation>0) {
        int error=0;
        if(d->mode==1 && d->dirty_doc) {
            char path[600];snprintf(path,sizeof path,"%s/.local/state/moco/recovery.txt",d->home);
            if(atomic_save(path,d->text,d->length)) error=errno?-errno:-EIO;
            else printf("editor: lifecycle recovery bytes=%zu generation=%ld\n",d->length,generation);
        }
        lifecycle_ack(role,generation,error);
    }
    if(lifecycle_resumed(role)) a->dirty=1;
    if(d->mode==2 && d->master>=0) {
        char bytes[2048];ssize_t n;while((n=read(d->master,bytes,sizeof bytes-1))>0) {for(ssize_t i=0;i<n;++i) terminal_byte(d,(unsigned char)bytes[i]);bytes[n]=0;printf("terminal: PTY %s\n",bytes);a->dirty=1;}
        int result=waitpid(d->shell,NULL,WNOHANG);if(result==d->shell) {d->shell=0;a->running=0;}
    }
    if(++d->ticks%5==1) {
        char reply[SESSION_MESSAGE],theme[8],path[600];unsigned revision;
        if(!request(d,"GET",reply,sizeof reply) && sscanf(reply,"OK %7s %u %599[^\n]",theme,&revision,path)==3) {
            int light=!strcmp(theme,"light");if(light!=d->light) {d->light=light;a->dirty=1;printf("%s: theme %s\n",a->name,theme);}
            if(d->mode==1 && (revision!=d->revision || strcmp(d->path,path))) {open_document(d,path);if(!d->dirty_doc) d->revision=revision;}
        }
    }
}
void desktop_cleanup(struct app *a)
{
    struct desktop *d=a->desktop;
    if(d->mode==1 && d->dirty_doc) {char path[600];snprintf(path,sizeof path,"%s/.local/state/moco/recovery.txt",d->home);if(!atomic_save(path,d->text,d->length)) puts("editor: unsaved recovery persisted");}
    if(d->master>=0) {close(d->master);d->master=-1;}
    if(d->shell>0) {kill(-d->shell,SIGKILL);waitpid(d->shell,NULL,0);puts("terminal: shell reaped");}
    printf("%s: clean exit\n",a->name);free(d);a->desktop=NULL;
}
