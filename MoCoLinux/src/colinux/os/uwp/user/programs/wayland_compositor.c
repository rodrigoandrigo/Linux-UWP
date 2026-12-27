/* SPDX-License-Identifier: GPL-2.0-or-later */
/* UWP platform frontend. Scene graph, protocol, input and rendering: libweston. */
#define _GNU_SOURCE
#include <libweston/libweston.h>
#include <libweston/backend-headless.h>
#include <libweston/windowed-output-api.h>
#include <libweston-desktop/libweston-desktop.h>
#include "libweston/backend.h"
#include "libweston/libweston-internal.h"
#include "../graphics_transport.h"
#include "weston_gpu_api.h"
#include "graphics_keymap.h"
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <errno.h>
#include "session_checkpoint.h"
#include "session_store.h"

struct window { struct wl_list link; struct weston_desktop_surface *desktop; struct weston_view *view; int x,y,last_width,last_height; };
struct shell {
    struct wl_display *display;
    struct weston_compositor *compositor;
    struct weston_seat seat;
    struct weston_layer layer;
    struct wl_list windows;
    struct window *active;
    struct wl_event_source *timer;
    int fb,input,failed,test,children[5],reaped,added,frames,ticks,session,control,restarts,session_started;
    unsigned char keys[256],buttons[3];
    int px,py,drag_x,drag_y,dragging,start_x,start_y,start_width,start_height,edges;
    int recovery;unsigned recovery_mask;int gpu;
};
struct output_api { int (*present)(void *,int,int,int,void *); void *data; };
static int log_message(const char *format,va_list args) { return vfprintf(stderr,format,args); }
static void quit(struct weston_compositor *compositor) { wl_display_terminate(compositor->wl_display); }
static int present(void *pixels,int width,int height,int pitch,void *data)
{
    struct shell *s=data;
    if(s->gpu)return 0;
    struct moco_frame frame={1,width,height,0,(uintptr_t)pixels,pitch};
    if(ioctl(s->fb,MOCO_FRAME_PRESENT,&frame)<0) { s->failed=1; return -1; }
    if(++s->frames==2) puts("wayland: libweston Pixman output active");
    return 0;
}
static int present_gpu(const struct moco_gpu_frame *frame,void *data) {
    struct shell *s=data;
    if(!frame || ioctl(s->fb,MOCO_GPU_PRESENT,frame)<0){s->failed=1;weston_compositor_exit(s->compositor);return -1;}
    if(++s->frames==2)puts("wayland: libweston UWP GPU scene active");return 0;
}
static int read_gpu(void *pixels,uint32_t x,uint32_t y,uint32_t width,uint32_t height,void *data) {
    struct shell *s=data;struct moco_gpu_readback readback={1,x,y,width,height,0,(uintptr_t)pixels,width*4};
    return ioctl(s->fb,MOCO_GPU_READBACK,&readback);
}
static void activate(struct shell *s,struct window *w)
{
    if(!w) return;
    if(s->active && s->active!=w) weston_desktop_surface_set_activated(s->active->desktop,false);
    s->active=w;
    weston_layer_entry_remove(&w->view->layer_link);
    weston_layer_entry_insert(&s->layer.view_list,&w->view->layer_link);
    weston_desktop_surface_propagate_layer(w->desktop);
    weston_desktop_surface_set_activated(w->desktop,true);
    weston_view_activate_input(w->view,&s->seat,0);
    weston_surface_damage(w->view->surface);
}
static void added(struct weston_desktop_surface *desktop,void *data)
{
    struct shell *s=data;
    struct window *w=calloc(1,sizeof *w);
    if(!w) { s->failed=1; quit(s->compositor); return; }
    w->desktop=desktop; w->view=weston_desktop_surface_create_view(desktop);
    if(!w->view) { free(w); s->failed=1; quit(s->compositor); return; }
    const char *app=weston_desktop_surface_get_app_id(desktop);
    int second=app && !strcmp(app,"moco.blue");
    w->x=second?260:100; w->y=second?180:100;
    int width=second?360:480,height=second?260:360;
    if(s->session && app) {
        if(!strcmp(app,"moco.files")) {w->x=40;w->y=70;width=470;height=550;}
        if(!strcmp(app,"moco.editor")) {w->x=550;w->y=70;width=680;height=320;}
        if(!strcmp(app,"moco.terminal") || !strcmp(app,"moco.foot")) {w->x=550;w->y=410;width=680;height=290;}
    }
    weston_desktop_surface_set_user_data(desktop,w);
    wl_list_insert(s->windows.prev,&w->link); ++s->added;
    weston_desktop_surface_set_size(desktop,width,height);
}
static void removed(struct weston_desktop_surface *desktop,void *data)
{
    struct shell *s=data;
    struct window *w=weston_desktop_surface_get_user_data(desktop);
    if(!w) return;
    if(s->active==w) s->active=NULL;
    weston_desktop_surface_unlink_view(w->view);
    weston_view_destroy(w->view); wl_list_remove(&w->link); free(w);
}
static void committed(struct weston_desktop_surface *desktop,int32_t sx,int32_t sy,void *data)
{
    (void)sx;(void)sy;
    struct shell *s=data;
    struct window *w=weston_desktop_surface_get_user_data(desktop);
    struct weston_surface *surface=weston_desktop_surface_get_surface(desktop);
    if(!w || !surface->width) return;
    const char *app=weston_desktop_surface_get_app_id(desktop);
    if(app && !strcmp(app,"moco.foot") && (w->last_width!=surface->width || w->last_height!=surface->height)){
        printf("wayland: Foot buffer %dx%d\n",surface->width,surface->height);w->last_width=surface->width;w->last_height=surface->height;
    }
    if(!w->view->is_mapped) {
        weston_view_set_position(w->view,w->x,w->y);
        weston_layer_entry_insert(&s->layer.view_list,&w->view->layer_link);
        weston_desktop_surface_propagate_layer(desktop);
        surface->is_mapped=true; w->view->is_mapped=true;
        weston_view_update_transform(w->view); activate(s,w);
        printf("wayland: mapped %s\n",weston_desktop_surface_get_app_id(desktop));
    }
    weston_view_update_transform(w->view);
    weston_surface_damage(surface);
}
static void resize(struct weston_desktop_surface *desktop,struct weston_seat *seat,uint32_t serial,enum weston_desktop_surface_edge edges,void *data)
{
    struct shell *s=data;
    struct weston_pointer *p=weston_seat_get_pointer(seat);
    struct window *w=weston_desktop_surface_get_user_data(desktop);
    if(!p || !w || !p->button_count || p->grab_serial!=serial || !p->focus || weston_surface_get_main_surface(p->focus->surface)!=w->view->surface) return;
    if(!edges || (edges&~15) || ((edges&3)==3) || ((edges&12)==12)) return;
    activate(s,w); s->dragging=2; s->edges=edges; s->drag_x=s->px; s->drag_y=s->py;
    const struct weston_geometry geometry=weston_desktop_surface_get_geometry(desktop);
    s->start_x=w->x;s->start_y=w->y;s->start_width=geometry.width;s->start_height=geometry.height;
    weston_desktop_surface_set_resizing(desktop,true); puts("wayland: resize started");
}
static void move(struct weston_desktop_surface *desktop,struct weston_seat *seat,uint32_t serial,void *data)
{
    struct shell *s=data; struct weston_pointer *p=weston_seat_get_pointer(seat);
    struct window *w=weston_desktop_surface_get_user_data(desktop);
    if(!p || !w || !p->button_count || p->grab_serial!=serial || !p->focus || weston_surface_get_main_surface(p->focus->surface)!=w->view->surface) return;
    activate(s,w); s->dragging=1; s->drag_x=s->px-w->x; s->drag_y=s->py-w->y;
}
static void maximize(struct weston_desktop_surface *d,bool enabled,void *data)
{
    (void)data; struct window *w=weston_desktop_surface_get_user_data(d);
    if(w) { w->x=enabled?0:100;w->y=enabled?0:100;weston_view_set_position(w->view,w->x,w->y); }
    weston_desktop_surface_set_maximized(d,enabled); weston_desktop_surface_set_size(d,enabled?1280:480,enabled?720:360);
}
static void fullscreen(struct weston_desktop_surface *d,bool enabled,struct weston_output *output,void *data)
{ (void)output; maximize(d,enabled,data); weston_desktop_surface_set_fullscreen(d,enabled); }
static const struct weston_desktop_api desktop_api={.struct_size=sizeof(struct weston_desktop_api),.surface_added=added,.surface_removed=removed,.committed=committed,.resize=resize,.move=move,.maximized_requested=maximize,.fullscreen_requested=fullscreen};
struct event { int64_t sec,usec; uint16_t type,code; int32_t value; };
static void release_input(struct shell *s,const struct timespec *now)
{
    for(unsigned k=0;k<256;++k) if(s->keys[k]) { notify_key(&s->seat,now,k,0,STATE_UPDATE_AUTOMATIC); s->keys[k]=0; }
    for(unsigned b=0;b<3;++b) if(s->buttons[b]) { notify_button(&s->seat,now,272+b,0); s->buttons[b]=0; }
    if(s->dragging==2 && s->active) weston_desktop_surface_set_resizing(s->active->desktop,false);
    s->dragging=0; notify_pointer_frame(&s->seat);
}
static void clear_focus(struct shell *s,const struct timespec *now,const char *reason) {
    release_input(s,now);
    if(s->active) {weston_desktop_surface_set_activated(s->active->desktop,false);weston_surface_damage(s->active->view->surface);s->active=NULL;}
    struct weston_keyboard *keyboard=weston_seat_get_keyboard(&s->seat);if(keyboard)weston_keyboard_set_focus(keyboard,NULL);
    struct weston_pointer *pointer=weston_seat_get_pointer(&s->seat);if(pointer)weston_pointer_clear_focus(pointer);
    printf("wayland: focus cleared reason=%s\n",reason);
}
#include "desktop_session.h"
static int tick(void *data)
{
    struct shell *s=data;
    struct event e; struct timespec now; clock_gettime(CLOCK_MONOTONIC,&now);
    while(read(s->input,&e,sizeof e)==sizeof e) {
        if(e.type==3) { if(e.code==0) s->px=e.value; if(e.code==1) s->py=e.value; }
        if(e.type==0 && e.code==3) clear_focus(s,&now,"host");
        if(e.type==0 && e.code==0) {
            if(s->dragging==1 && s->active) {
                struct window *w=s->active; w->x=s->px-s->drag_x; w->y=s->py-s->drag_y;
                weston_view_set_position(w->view,w->x,w->y); weston_view_update_transform(w->view); weston_surface_damage(w->view->surface);
            }
            if(s->dragging==2 && s->active) {
                int dx=s->px-s->drag_x,dy=s->py-s->drag_y;
                int width=s->start_width+((s->edges&8)?dx:(s->edges&4)?-dx:0);
                int height=s->start_height+((s->edges&2)?dy:(s->edges&1)?-dy:0);
                width=width<64?64:width>1280?1280:width; height=height<64?64:height>720?720:height;
                struct window *w=s->active;
                w->x=s->start_x+((s->edges&4)?s->start_width-width:0);w->y=s->start_y+((s->edges&1)?s->start_height-height:0);
                weston_view_set_position(w->view,w->x,w->y); weston_desktop_surface_set_size(w->desktop,width,height);
            }
            notify_motion_absolute(&s->seat,&now,s->px,s->py); notify_pointer_frame(&s->seat);
        }
        if(e.type==1 && e.code>=272 && e.code<=274) {
            if(s->buttons[e.code-272]==!!e.value) {if(!e.value)puts("wayland: unmatched button release ignored");continue;}
            notify_motion_absolute(&s->seat,&now,s->px,s->py);
            struct weston_pointer *p=weston_seat_get_pointer(&s->seat);
            struct weston_surface *main=p->focus?weston_surface_get_main_surface(p->focus->surface):NULL;
            if(e.value && main && weston_surface_is_desktop_surface(main)) activate(s,weston_desktop_surface_get_user_data(weston_surface_get_desktop_surface(main)));
            else if(e.value && !p->focus)clear_focus(s,&now,"background");
            s->buttons[e.code-272]=!!e.value; notify_button(&s->seat,&now,e.code,e.value?1:0);
            if(!e.value) { if(s->dragging==2 && s->active) weston_desktop_surface_set_resizing(s->active->desktop,false); s->dragging=0; }
        }
        if(e.type==1 && e.code<256) {
            if(e.code==1 && e.value) { quit(s->compositor); break; }
            if(!s->active) {if(e.value)printf("wayland: key ignored without focus code=%u\n",e.code);continue;}
            if(s->keys[e.code]==!!e.value)continue;
            s->keys[e.code]=!!e.value; notify_key(&s->seat,&now,e.code,e.value?1:0,STATE_UPDATE_AUTOMATIC);
        }
        if(e.type==2 && e.code==8) {
            struct weston_pointer_axis_event axis={.axis=WL_POINTER_AXIS_VERTICAL_SCROLL,.value=-e.value/8.0,.has_discrete=true,.discrete=-e.value/120};
            notify_axis_source(&s->seat,WL_POINTER_AXIS_SOURCE_WHEEL); notify_axis(&s->seat,&now,&axis);
        }
    }
    if(s->session) session_tick(s);
    else for(int i=0;i<3;++i) if(s->children[i]>0) { int status; if(waitpid(s->children[i],&status,WNOHANG)>0) { s->children[i]=0; ++s->reaped; if(status) { printf("wayland: child %d status=%d\n",i,status); s->failed=1; } } }
    if(s->test && s->reaped==3) { puts("wayland: clients reaped"); quit(s->compositor); }
    if(s->test && ++s->ticks>1800) { puts("wayland: watchdog timeout"); s->failed=1; quit(s->compositor); }
    wl_event_source_timer_update(s->timer,16); return 0;
}
int main(int argc,char **argv)
{
    struct shell s={.fb=-1,.input=-1,.control=-1,.test=argc>1 && !strcmp(argv[1],"--test"),.session=argc>1 && !strcmp(argv[1],"--session")};
    setvbuf(stdout,NULL,_IONBF,0); setvbuf(stderr,NULL,_IONBF,0);
    s.recovery=s.session && argc>2 && !strcmp(argv[2],"--recover");s.recovery_mask=7;
    if(s.recovery) {
        const char *home=getenv("HOME");char path[700],record[128];int result=-1;
        if(!home) {puts("recovery: session manifest read failed; HOME missing");return 11;}
        if(home) {snprintf(path,sizeof path,"%s/.local/state/moco/session-checkpoint",home);result=session_read_text(path,record,sizeof record,NULL);}
        if(result==0 && session_checkpoint_parse(record,&s.recovery_mask)) {puts("recovery: invalid session manifest; preserved disk");return 11;}
        if(result && (result!=-1 || errno!=ENOENT)) {puts("recovery: session manifest read failed; preserved disk");return 11;}
        setenv("MOCO_RECOVER_SESSION","1",1);
        printf("recovery: session apps=%u legacy=%d\n",s.recovery_mask,result==-1);
    }
    weston_log_set_handler(log_message,log_message);
    if(s.test) setenv("WAYLAND_DEBUG","server",1);
    setenv("XDG_RUNTIME_DIR","/run/user/0",1); setenv("WAYLAND_DISPLAY","wayland-0",1);
    s.fb=open("/dev/fb0",O_WRONLY|O_CLOEXEC); s.input=open("/dev/input/event0",O_RDONLY|O_NONBLOCK|O_CLOEXEC);
    if(s.fb<0 || s.input<0) { perror("wayland devices"); return 1; }
    s.display=wl_display_create(); struct weston_log_context *log=weston_log_ctx_create();
    if(!s.display || !log || !(s.compositor=weston_compositor_create(s.display,log,&s,NULL))) return 2;
    s.compositor->exit=quit; s.compositor->idle_time=0;
    struct output_api output_api={present,&s};
    if(weston_plugin_api_register(s.compositor,"moco-uwp-output-v1",&output_api,sizeof output_api)<0) return 3;
    struct moco_gpu_caps caps={0};struct moco_gpu_api gpu_api={present_gpu,read_gpu,&s};
    if(ioctl(s.fb,MOCO_GPU_QUERY,&caps)==0 && caps.version==1 && caps.available) {
        if(weston_plugin_api_register(s.compositor,"moco-uwp-gpu-v1",&gpu_api,sizeof gpu_api)<0)return 3;s.gpu=1;
        printf("wayland: GPU composition negotiated; hardware=%u\n",caps.hardware);
    }else puts("wayland: GPU composition unavailable; Pixman fallback selected");
    struct weston_headless_backend_config config={.base={WESTON_HEADLESS_BACKEND_CONFIG_VERSION,sizeof config},.use_pixman=true};
    if(weston_compositor_load_backend(s.compositor,WESTON_BACKEND_HEADLESS,&config.base)<0) return 4;
    const struct weston_windowed_output_api *api=weston_windowed_output_get_api(s.compositor);
    if(!api || api->create_head(s.compositor,"UWP")<0) return 5;
    struct weston_head *head=weston_compositor_iterate_heads(s.compositor,NULL);
    struct weston_output *output=weston_compositor_create_output_with_head(s.compositor,head);
    if(!output) return 6;
    weston_output_set_scale(output,1); weston_output_set_transform(output,WL_OUTPUT_TRANSFORM_NORMAL);
    if(api->output_set_size(output,1280,720)<0 || weston_output_enable(output)<0) return 7;
    weston_seat_init(&s.seat,s.compositor,"uwp");
    struct xkb_context *xkb=xkb_context_new(XKB_CONTEXT_NO_DEFAULT_INCLUDES);
    if(!xkb) return 8;
    struct xkb_keymap *keymap=xkb_keymap_new_from_string(xkb,moco_keymap,XKB_KEYMAP_FORMAT_TEXT_V1,XKB_KEYMAP_COMPILE_NO_FLAGS);
    if(!keymap || weston_seat_init_pointer(&s.seat)<0 || weston_seat_init_keyboard(&s.seat,keymap)<0) return 8;
    xkb_keymap_unref(keymap); xkb_context_unref(xkb);
    struct wl_array keys; wl_array_init(&keys); notify_keyboard_focus_in(&s.seat,&keys,STATE_UPDATE_AUTOMATIC); wl_array_release(&keys);
    weston_layer_init(&s.layer,s.compositor); weston_layer_set_position(&s.layer,WESTON_LAYER_POSITION_NORMAL);
    wl_list_init(&s.windows);
    struct weston_desktop *desktop=weston_desktop_create(s.compositor,&desktop_api,&s);
    if(!desktop || wl_display_add_socket(s.display,"wayland-0")<0) { perror("wayland socket"); return 9; }
    s.timer=wl_event_loop_add_timer(wl_display_get_event_loop(s.display),tick,&s); if(!s.timer) return 10;
    wl_event_source_timer_update(s.timer,16); weston_compositor_wake(s.compositor);
    puts("wayland: compositor ready; Esc exits");
    if(s.session) {lifecycle_register(1);if(session_spawn(&s,0)) {s.failed=1;quit(s.compositor);}}
    else for(int i=0;i<(s.test?3:2);++i) {
        s.children[i]=fork();
        if(!s.children[i]) { execl("/bin/moco-wayland-client","moco-wayland-client",i==2?"--negative":i?"blue":"red",s.test?"--test":"--interactive",NULL); _exit(127); }
        if(s.children[i]<0) { s.failed=1; break; }
    }
    wl_display_run(s.display);
    wl_event_source_remove(s.timer); release_input(&s,&(struct timespec){0});
    if(s.session) session_stop(&s);
    wl_display_destroy_clients(s.display);
    if(!s.session) for(int i=0;i<3;++i) if(s.children[i]>0) { kill(s.children[i],SIGTERM); waitpid(s.children[i],NULL,0); }
    weston_desktop_destroy(desktop); weston_layer_fini(&s.layer); weston_seat_release(&s.seat);
    weston_compositor_destroy(s.compositor); weston_log_ctx_destroy(log); wl_display_destroy(s.display);
    close(s.input);close(s.fb);
    printf("wayland: stopped; frames=%d; clients=%d; failure=%d\n",s.frames,s.reaped,s.failed);
    return s.failed;
}
