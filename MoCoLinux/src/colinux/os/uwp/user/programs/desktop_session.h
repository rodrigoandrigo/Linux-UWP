/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Included by the existing compositor: supervision shares its event loop. */
#include <sys/socket.h>
#include "session_lifecycle.h"
static const char *session_apps[]={"service","files","editor","terminal","foot"};
static int session_foot_preference(int write_value){
    const char *home=getenv("HOME");if(!home)return 0;char path[700];snprintf(path,sizeof path,"%s/.config/moco/foot.enabled",home);
    if(write_value>=0)return session_atomic_save(path,write_value?"1\n":"0\n",2)==0;
    char value[8];return !session_read_text(path,value,sizeof value,NULL) && !strcmp(value,"1\n");
}
static int session_spawn(struct shell *s,int index)
{
    if(index==4 && access("/bin/foot",R_OK)){puts("session: Foot unavailable; existing terminal retained");return -1;}
    int pair[2]={-1,-1};
    if(!index && socketpair(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0,pair)) return -1;
    pid_t child=fork();
    if(!child) {
        if(s->control>=0) close(s->control);
        if(!index) {close(pair[0]);if(dup2(pair[1],3)<0) _exit(126);if(pair[1]!=3) close(pair[1]);execl("/bin/moco-sessiond","moco-sessiond","3",NULL);}
        else if(index==4){
            setenv("LANG","C.UTF-8",1);setenv("LC_ALL","C.UTF-8",1);setenv("FONTCONFIG_FILE","/etc/fonts/fonts.conf",1);setenv("SHELL","/bin/sh",1);
            setenv("XCOMPOSEFILE","/etc/xdg/foot/Compose",1);
            mkdir("/home/.cache",0700);mkdir("/home/.cache/fontconfig",0700);
            const char *command=getenv("MOCO_FOOT_TEST_COMMAND");
            if(command)execl("/bin/foot","foot","--config=/etc/xdg/foot/foot.ini","--app-id=moco.foot","/bin/busybox","sh","-c",command,NULL);
            else execl("/bin/foot","foot","--config=/etc/xdg/foot/foot.ini","--app-id=moco.foot","/bin/busybox","sh",NULL);
        }
        else execl("/bin/moco-desktop-app","moco-desktop-app",session_apps[index],NULL);
        _exit(127);
    }
    if(!index) {close(pair[1]);if(child<0) close(pair[0]);else s->control=pair[0];}
    if(child<0) return -1;s->children[index]=child;if(index==4 && !session_foot_preference(1))puts("session: Foot preference persistence failed");printf("session: launched %s pid=%d\n",session_apps[index],child);return 0;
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
            if(!s->children[4] && (getenv("MOCO_FOOT_AUTOSTART") || session_foot_preference(-1))){if(!getenv("MOCO_FOOT_AUTOSTART"))puts("session: restored Foot launcher preference");session_spawn(s,4);}
            printf("session: services ready generation=%d\n",s->restarts+1);
        } else if(!strcmp(message,"LOGOUT")) {puts("session: logout requested");quit(s->compositor);}
        else if(!strncmp(message,"LAUNCH ",7) || !strncmp(message,"FOCUS ",6)) {
            const char *name=strchr(message,' ')+1;
            for(int i=1;i<5;++i) if(!strcmp(name,session_apps[i])) {if(!s->children[i]) session_spawn(s,i);else session_activate(s,name);}
        }
    }
    for(int i=0;i<5;++i) if(s->children[i]>0) {
        int status;pid_t result=waitpid(s->children[i],&status,WNOHANG);
        if(result>0) {
            s->children[i]=0;++s->reaped;if(i==4)session_foot_preference(0);printf("session: reaped %s status=%d\n",session_apps[i],status);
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
    for(int i=1;i<5;++i) if(s->children[i]>0) kill(s->children[i],SIGTERM);
    /* Real clients flush/destroy Wayland objects during termination. Keep the
       existing display alive while reaping; a blocking wait deadlocks their
       final roundtrip after wl_display_run() has returned. */
    struct timespec start,now;int forced=0;clock_gettime(CLOCK_MONOTONIC,&start);
    for(;;){
        int remaining=0;
        for(int i=1;i<5;++i)if(s->children[i]>0){int status;pid_t result=waitpid(s->children[i],&status,WNOHANG);if(result>0 || (result<0 && errno==ECHILD)){s->children[i]=0;++s->reaped;}else ++remaining;}
        if(!remaining)break;
        clock_gettime(CLOCK_MONOTONIC,&now);
        if(!forced && now.tv_sec-start.tv_sec>=5){forced=1;puts("session: shutdown deadline; killing unresponsive clients");for(int i=1;i<5;++i)if(s->children[i]>0)kill(s->children[i],SIGKILL);}
        wl_display_flush_clients(s->display);
        wl_event_loop_dispatch(wl_display_get_event_loop(s->display),20);
    }
    if(s->control>=0) {close(s->control);s->control=-1;}
    if(s->children[0]>0) {kill(s->children[0],SIGTERM);waitpid(s->children[0],NULL,0);s->children[0]=0;++s->reaped;}
    puts("session: all applications and services reaped");
}
