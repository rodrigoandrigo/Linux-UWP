/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Included by the existing compositor: supervision shares its event loop. */
#include <sys/socket.h>
#include "session_lifecycle.h"
static const char *session_apps[]={"service","files","editor","terminal"};
static int session_spawn(struct shell *s,int index)
{
    int pair[2]={-1,-1};
    if(!index && socketpair(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0,pair)) return -1;
    pid_t child=fork();
    if(!child) {
        if(s->control>=0) close(s->control);
        if(!index) {close(pair[0]);if(dup2(pair[1],3)<0) _exit(126);if(pair[1]!=3) close(pair[1]);execl("/bin/moco-sessiond","moco-sessiond","3",NULL);}
        else execl("/bin/moco-desktop-app","moco-desktop-app",session_apps[index],NULL);
        _exit(127);
    }
    if(!index) {close(pair[1]);if(child<0) close(pair[0]);else s->control=pair[0];}
    if(child<0) return -1;s->children[index]=child;printf("session: launched %s pid=%d\n",session_apps[index],child);return 0;
}
static void session_activate(struct shell *s,const char *name)
{
    char id[64];snprintf(id,sizeof id,"moco.%s",name);
    struct window *window;wl_list_for_each(window,&s->windows,link) {
        const char *app=weston_desktop_surface_get_app_id(window->desktop);
        if(app && !strcmp(app,id)) {activate(s,window);return;}
    }
}
static void session_tick(struct shell *s)
{
    const long generation=lifecycle_checkpoint(1);
    if(generation>0) {
        char path[700],record[80];unsigned mask=s->recovery && !s->session_started?s->recovery_mask:0;
        if(!s->recovery || s->session_started)for(unsigned i=1;i<4;++i)if(s->children[i]>0)mask|=1u<<(i-1);
        const char *home=getenv("HOME");int error=-EIO;
        if(home) {snprintf(path,sizeof path,"%s/.local/state/moco/session-checkpoint",home);int n=snprintf(record,sizeof record,"MOCO_SESSION_V1\n%u\n",mask);error=session_atomic_save(path,record,(size_t)n)?-EIO:0;}
        lifecycle_ack(1,generation,error);
    }
    if(lifecycle_resumed(1)) weston_compositor_damage_all(s->compositor);
    char message[128];ssize_t n;
    while(s->control>=0 && (n=recv(s->control,message,sizeof message-1,MSG_DONTWAIT))>0) {
        message[n]=0;
        if(!strcmp(message,"READY")) {
            if(!s->session_started) {s->session_started=1;for(int i=1;i<4;++i) if((!s->recovery || (s->recovery_mask&(1u<<(i-1)))) && session_spawn(s,i)) {s->failed=1;quit(s->compositor);}}
            printf("session: services ready generation=%d\n",s->restarts+1);
        } else if(!strcmp(message,"LOGOUT")) {puts("session: logout requested");quit(s->compositor);}
        else if(!strncmp(message,"LAUNCH ",7) || !strncmp(message,"FOCUS ",6)) {
            const char *name=strchr(message,' ')+1;
            for(int i=1;i<4;++i) if(!strcmp(name,session_apps[i])) {if(!s->children[i]) session_spawn(s,i);else session_activate(s,name);}
        }
    }
    for(int i=0;i<4;++i) if(s->children[i]>0) {
        int status;pid_t result=waitpid(s->children[i],&status,WNOHANG);
        if(result>0) {
            s->children[i]=0;++s->reaped;printf("session: reaped %s status=%d\n",session_apps[i],status);
            if(!i) {
                close(s->control);s->control=-1;
                if(s->restarts++<2 && !session_spawn(s,0)) puts("session: restarting service");
                else {puts("session: service restart budget exhausted");s->failed=1;quit(s->compositor);}
            }
        }
    }
}
static void session_stop(struct shell *s)
{
    for(int i=1;i<4;++i) if(s->children[i]>0) kill(s->children[i],SIGTERM);
    for(int i=1;i<4;++i) if(s->children[i]>0) {waitpid(s->children[i],NULL,0);s->children[i]=0;++s->reaped;}
    if(s->control>=0) {close(s->control);s->control=-1;}
    if(s->children[0]>0) {kill(s->children[0],SIGTERM);waitpid(s->children[0],NULL,0);s->children[0]=0;++s->reaped;}
    puts("session: all applications and services reaped");
}
