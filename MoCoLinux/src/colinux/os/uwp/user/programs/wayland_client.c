/* SPDX-License-Identifier: GPL-2.0-or-later */
#define _GNU_SOURCE
#include <wayland-client.h>
#include "xdg-shell-client-protocol.h"
#include <sys/mman.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include "../graphics_transport.h"
#include "wayland_app.h"
#include <poll.h>
struct buffer { struct wl_buffer *object; void *pixels; size_t size; struct app *app; };
struct frame_context {struct app *app;unsigned revision;};
static void released(void *data,struct wl_buffer *object)
{
    struct buffer *b=data; ++b->app->releases; --b->app->buffers; wl_buffer_destroy(object); munmap(b->pixels,b->size); free(b);
}
static const struct wl_buffer_listener buffer_listener={released};
static void frame_done(void *data,struct wl_callback *callback,uint32_t time)
{
    (void)time;struct frame_context *frame=data;struct app *a=frame->app;const unsigned revision=frame->revision;free(frame);wl_callback_destroy(callback);
    if(++a->frames==1) printf("client-%s: frame callback OK\n",a->name);
    if(revision)printf("client-%s: frame revision=%u\n",a->name,revision);
}
static const struct wl_callback_listener frame_listener={frame_done};
static void draw(struct app *a)
{
    struct buffer *b=calloc(1,sizeof *b); if(!b) exit(20);
    b->app=a; b->size=(size_t)a->width*a->height*4;
    int fd=memfd_create("wayland-client",MFD_CLOEXEC|MFD_ALLOW_SEALING);
    if(fd<0 || ftruncate(fd,b->size)<0 || fcntl(fd,F_ADD_SEALS,F_SEAL_SHRINK|F_SEAL_SEAL)<0) { perror("client memfd"); exit(21); }
    b->pixels=mmap(NULL,b->size,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0);
    if(b->pixels==MAP_FAILED) exit(22);
    struct wl_shm_pool *pool=wl_shm_create_pool(a->shm,fd,b->size);
    b->object=wl_shm_pool_create_buffer(pool,0,a->width,a->height,a->width*4,WL_SHM_FORMAT_ARGB8888);
    wl_shm_pool_destroy(pool); close(fd); wl_buffer_add_listener(b->object,&buffer_listener,b);
    uint32_t *pixels=b->pixels;
#ifdef MOCO_DESKTOP_APPS
    desktop_paint(a,pixels);
#else
    for(int y=0;y<a->height;++y) for(int x=0;x<a->width;++x) {
        uint32_t color=a->blue?0x80000080u:0xffff0000u; /* premultiplied alpha */
        if(y<32) color=a->blue?0xff204080u:0xff802020u;
        if(x<3 || y<3 || x>=a->width-3 || y>=a->height-3) color=0xffe0e0e0u;
        pixels[y*a->width+x]=color;
    }
#endif
    ++a->buffers; a->dirty=0;
    struct frame_context *frame=calloc(1,sizeof *frame);if(!frame)exit(20);frame->app=a;frame->revision=a->text_revision;
    wl_callback_add_listener(wl_surface_frame(a->surface),&frame_listener,frame);
    wl_surface_attach(a->surface,b->object,0,0); wl_surface_damage(a->surface,0,0,INT32_MAX,INT32_MAX); wl_surface_commit(a->surface);
}
static void surface_configure(void *data,struct xdg_surface *surface,uint32_t serial)
{
    struct app *a=data; xdg_surface_ack_configure(surface,serial); ++a->configured;
    printf("client-%s: configure %dx%d ack\n",a->name,a->width,a->height);
#ifdef MOCO_DESKTOP_APPS
    a->dirty=1; /* Coalesce configures; the shared loop bounds live buffers. */
#else
    draw(a);
#endif
}
static const struct xdg_surface_listener surface_listener={surface_configure};
static void toplevel_configure(void *data,struct xdg_toplevel *t,int32_t w,int32_t h,struct wl_array *states)
{ (void)t;(void)states; struct app *a=data; if(w>0 && h>0 && w<=1280 && h<=720) { a->width=w; a->height=h; } }
static void toplevel_close(void *data,struct xdg_toplevel *t) { (void)t; ((struct app*)data)->running=0; }
static const struct xdg_toplevel_listener toplevel_listener={.configure=toplevel_configure,.close=toplevel_close};
static void ping(void *data,struct xdg_wm_base *wm,uint32_t serial) { (void)data; xdg_wm_base_pong(wm,serial); }
static const struct xdg_wm_base_listener wm_listener={ping};
static void pointer_enter(void *data,struct wl_pointer *p,uint32_t serial,struct wl_surface *surface,wl_fixed_t x,wl_fixed_t y)
{ (void)p;(void)serial;(void)surface; struct app *a=data; a->px=wl_fixed_to_int(x);a->py=wl_fixed_to_int(y); printf("client-%s: pointer enter\n",a->name); }
static void pointer_leave(void *data,struct wl_pointer *p,uint32_t serial,struct wl_surface *surface)
{ (void)p;(void)serial;(void)surface; printf("client-%s: pointer leave\n",((struct app*)data)->name); }
static void pointer_motion(void *data,struct wl_pointer *p,uint32_t time,wl_fixed_t x,wl_fixed_t y)
{ (void)p;(void)time; struct app *a=data; a->px=wl_fixed_to_int(x);a->py=wl_fixed_to_int(y); }
static void pointer_button(void *data,struct wl_pointer *p,uint32_t serial,uint32_t time,uint32_t button,uint32_t state)
{
    (void)p;(void)time; struct app *a=data;
    printf("client-%s: button %u %u\n",a->name,button,state);
#ifdef MOCO_DESKTOP_APPS
    desktop_button(a,button,state);
    if(state && button==272 && a->py<30 && a->px<a->width-36) xdg_toplevel_move(a->toplevel,a->seat,serial);
#endif
    if(state && button==273) xdg_toplevel_resize(a->toplevel,a->seat,serial,XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM_RIGHT);
    if(state && button==274) xdg_toplevel_move(a->toplevel,a->seat,serial);
}
static void pointer_axis(void *data,struct wl_pointer *p,uint32_t time,uint32_t axis,wl_fixed_t value)
{ (void)p;(void)time;(void)axis; printf("client-%s: wheel %d\n",((struct app*)data)->name,wl_fixed_to_int(value)); }
static void pointer_frame(void *d,struct wl_pointer *p) { (void)d;(void)p; }
static void pointer_source(void *d,struct wl_pointer *p,uint32_t s) { (void)d;(void)p;(void)s; }
static void pointer_stop(void *d,struct wl_pointer *p,uint32_t t,uint32_t axis) { (void)d;(void)p;(void)t;(void)axis; }
static void pointer_discrete(void *d,struct wl_pointer *p,uint32_t a,int32_t v) { (void)d;(void)p;(void)a;(void)v; }
static const struct wl_pointer_listener pointer_listener={pointer_enter,pointer_leave,pointer_motion,pointer_button,pointer_axis,pointer_frame,pointer_source,pointer_stop,pointer_discrete};
static void keymap(void *data,struct wl_keyboard *k,uint32_t format,int fd,uint32_t size)
{ (void)k; struct app *a=data; printf("client-%s: keymap format=%u size=%u\n",a->name,format,size);
#ifdef MOCO_DESKTOP_APPS
    if(format==WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1 && size && size<=65536) {
        char *map=mmap(NULL,size,PROT_READ,MAP_PRIVATE,fd,0);
        if(map!=MAP_FAILED) {
            if(a->xkb_state) xkb_state_unref(a->xkb_state); if(a->xkb_keymap) xkb_keymap_unref(a->xkb_keymap);
            a->xkb_keymap=xkb_keymap_new_from_string(a->xkb_context,map,XKB_KEYMAP_FORMAT_TEXT_V1,0);
            a->xkb_state=a->xkb_keymap?xkb_state_new(a->xkb_keymap):NULL; munmap(map,size);
        }
    }
#endif
    close(fd); }
static void key_enter(void *data,struct wl_keyboard *k,uint32_t serial,struct wl_surface *s,struct wl_array *keys)
{ (void)k;(void)serial;(void)s;(void)keys; printf("client-%s: keyboard enter\n",((struct app*)data)->name); }
static void key_leave(void *data,struct wl_keyboard *k,uint32_t serial,struct wl_surface *s)
{ (void)k;(void)serial;(void)s; printf("client-%s: keyboard leave\n",((struct app*)data)->name); }
static void key(void *data,struct wl_keyboard *k,uint32_t serial,uint32_t time,uint32_t code,uint32_t state)
{
    (void)k;(void)serial;(void)time; struct app *a=data;
    printf("client-%s: key %u %u\n",a->name,code,state);
#ifdef MOCO_DESKTOP_APPS
    desktop_key(a,code,state);
#else
    if(state && code==16) a->running=0; /* Q closes this independent client. */
    if(state && code==19) { a->maximized=!a->maximized; if(a->maximized) xdg_toplevel_set_maximized(a->toplevel); else xdg_toplevel_unset_maximized(a->toplevel); }
#endif
}
static void modifiers(void *d,struct wl_keyboard *k,uint32_t s,uint32_t a,uint32_t b,uint32_t c,uint32_t g) { (void)k;(void)s;(void)b;(void)c;(void)g;
#ifdef MOCO_DESKTOP_APPS
    struct app *app=d; if(app->xkb_state) xkb_state_update_mask(app->xkb_state,a,b,c,0,0,g);
#endif
    printf("client-%s: modifiers %u\n",((struct app*)d)->name,a); }
static void repeat(void *d,struct wl_keyboard *k,int32_t r,int32_t l) { (void)d;(void)k;(void)r;(void)l; }
static const struct wl_keyboard_listener keyboard_listener={keymap,key_enter,key_leave,key,modifiers,repeat};
static void capabilities(void *data,struct wl_seat *seat,uint32_t caps)
{
    struct app *a=data;
    if((caps&WL_SEAT_CAPABILITY_POINTER) && !a->pointer) { a->pointer=wl_seat_get_pointer(seat); wl_pointer_add_listener(a->pointer,&pointer_listener,a); }
    if((caps&WL_SEAT_CAPABILITY_KEYBOARD) && !a->keyboard) { a->keyboard=wl_seat_get_keyboard(seat); wl_keyboard_add_listener(a->keyboard,&keyboard_listener,a); }
}
static void seat_name(void *d,struct wl_seat *s,const char *n) { (void)d;(void)s;(void)n; }
static const struct wl_seat_listener seat_listener={capabilities,seat_name};
static void global(void *data,struct wl_registry *registry,uint32_t id,const char *interface,uint32_t version)
{
    struct app *a=data;
    if(!strcmp(interface,"wl_compositor")) a->compositor=wl_registry_bind(registry,id,&wl_compositor_interface,version<4?version:4);
    if(!strcmp(interface,"wl_shm")) a->shm=wl_registry_bind(registry,id,&wl_shm_interface,1);
    if(!strcmp(interface,"xdg_wm_base")) { a->wm=wl_registry_bind(registry,id,&xdg_wm_base_interface,1); xdg_wm_base_add_listener(a->wm,&wm_listener,a); }
    if(!strcmp(interface,"wl_seat")) { a->seat=wl_registry_bind(registry,id,&wl_seat_interface,version<5?version:5); wl_seat_add_listener(a->seat,&seat_listener,a); }
}
static void global_remove(void *d,struct wl_registry *r,uint32_t id) { (void)d;(void)r;(void)id; }
static const struct wl_registry_listener registry_listener={global,global_remove};
static int reject_pools(void)
{
    int pair[2]; struct ucred cred; socklen_t length=sizeof cred; pid_t creator=getpid();
    if(socketpair(AF_UNIX,SOCK_STREAM|SOCK_CLOEXEC,0,pair) || getsockopt(pair[0],SOL_SOCKET,SO_PEERCRED,&cred,&length) || cred.pid!=creator || cred.uid || cred.gid || length!=sizeof cred) return 38;
    pid_t child=fork(); if(child<0) return 39;
    if(!child) { length=sizeof cred; int bad=getsockopt(pair[0],SOL_SOCKET,SO_PEERCRED,&cred,&length) || cred.pid!=creator || cred.pid==getpid(); _exit(bad); }
    int status=0; if(waitpid(child,&status,0)!=child || status) return 40;
    close(pair[1]); length=sizeof cred;
    if(getsockopt(pair[0],SOL_SOCKET,SO_PEERCRED,&cred,&length) || cred.pid!=creator) return 41;
    close(pair[0]); puts("client-negative: SO_PEERCRED native PID, fork snapshot and closed-peer lifetime OK");
    int a=open("/run/user/0/lock-test",O_RDWR|O_CREAT,0600),b=open("/run/user/0/lock-test",O_RDWR);
    if(a<0 || b<0 || flock(a,LOCK_EX|LOCK_NB) || !flock(b,LOCK_EX|LOCK_NB) || errno!=EWOULDBLOCK || flock(a,LOCK_UN) || flock(b,LOCK_EX|LOCK_NB)) return 30;
    close(a);close(b);unlink("/run/user/0/lock-test");
    int fb=open("/dev/fb0",O_WRONLY);
    struct moco_frame frame={1,1280,720,0,1,5120};
    if(fb<0 || !ioctl(fb,MOCO_FRAME_PRESENT,&frame) || errno!=EFAULT) return 31;
    frame.pixels=0;frame.pitch=1;
    if(!ioctl(fb,MOCO_FRAME_PRESENT,&frame) || errno!=EINVAL) return 32;
    close(fb);
    puts("client-negative: Linux flock contention and atomic frame EFAULT/EINVAL OK");
    for(int mode=0;mode<3;++mode) {
        struct app a={0}; a.display=wl_display_connect(NULL); if(!a.display) return 33;
        struct wl_registry *registry=wl_display_get_registry(a.display);
        wl_registry_add_listener(registry,&registry_listener,&a);
        if(wl_display_roundtrip(a.display)<0 || !a.shm) { printf("client-negative: registry error errno=%d display=%d shm=%p\n",errno,wl_display_get_error(a.display),(void*)a.shm); return 34; }
        int fd=memfd_create("bad-shm",MFD_CLOEXEC|MFD_ALLOW_SEALING);
        if(fd<0 || ftruncate(fd,4096)) return 35;
        if(mode && fcntl(fd,F_ADD_SEALS,F_SEAL_SHRINK|F_SEAL_SEAL)) return 36;
        struct wl_shm_pool *pool=wl_shm_create_pool(a.shm,fd,mode==1?8192:4096);
        if(mode==2) wl_shm_pool_resize(pool,8192);
        close(fd);
        if(wl_display_roundtrip(a.display)>=0 || wl_display_get_error(a.display)!=EPROTO || wl_display_get_protocol_error(a.display,NULL,NULL)!=WL_SHM_ERROR_INVALID_FD) return 37;
        wl_display_disconnect(a.display);
    }
    puts("client-negative: unsealed, oversized and unsafe-resize wl_shm pools rejected OK");
    return 0;
}
int main(int argc,char **argv)
{
    setvbuf(stdout,NULL,_IONBF,0);
    if(argc>1 && !strcmp(argv[1],"--negative")) return reject_pools();
    struct app a={.name=argc>1?argv[1]:"red",.running=1,.width=480,.height=360}; a.blue=!strcmp(a.name,"blue");
#ifdef MOCO_DESKTOP_APPS
    a.xkb_context=xkb_context_new(XKB_CONTEXT_NO_DEFAULT_INCLUDES);
    if(!a.xkb_context || desktop_init(&a)) return 43;
#endif
    a.display=wl_display_connect(NULL); if(!a.display) { perror("client connect"); return 1; }
    struct ucred peer; socklen_t peer_size=sizeof peer;
    if(getsockopt(wl_display_get_fd(a.display),SOL_SOCKET,SO_PEERCRED,&peer,&peer_size) || peer.pid!=getppid() || peer.uid || peer.gid) return 42;
    printf("client-%s: compositor peer PID OK\n",a.name);
    struct wl_registry *registry=wl_display_get_registry(a.display); wl_registry_add_listener(registry,&registry_listener,&a);
    if(wl_display_roundtrip(a.display)<0 || !a.compositor || !a.shm || !a.wm || !a.seat) { printf("client-%s: registry error errno=%d display=%d globals=%p/%p/%p/%p\n",a.name,errno,wl_display_get_error(a.display),(void*)a.compositor,(void*)a.shm,(void*)a.wm,(void*)a.seat); return 2; }
    a.surface=wl_compositor_create_surface(a.compositor); a.xdg=xdg_wm_base_get_xdg_surface(a.wm,a.surface);
    xdg_surface_add_listener(a.xdg,&surface_listener,&a); a.toplevel=xdg_surface_get_toplevel(a.xdg);
    xdg_toplevel_add_listener(a.toplevel,&toplevel_listener,&a);
#ifdef MOCO_DESKTOP_APPS
    char app_id[64]; snprintf(app_id,sizeof app_id,"moco.%s",a.name); xdg_toplevel_set_app_id(a.toplevel,app_id);
#else
    xdg_toplevel_set_app_id(a.toplevel,a.blue?"moco.blue":"moco.red");
#endif
    xdg_toplevel_set_title(a.toplevel,a.blue?"MoCo Wayland Blue":"MoCo Wayland Red");
    wl_surface_commit(a.surface);
#ifdef MOCO_DESKTOP_APPS
    while(a.running) {
        while(wl_display_prepare_read(a.display)!=0) if(wl_display_dispatch_pending(a.display)<0) { a.running=0; break; }
        if(!a.running) break;
        int flushed=wl_display_flush(a.display); if(flushed<0 && errno!=EAGAIN) { wl_display_cancel_read(a.display);break; }
        struct pollfd ready={wl_display_get_fd(a.display),POLLIN|(flushed<0?POLLOUT:0),0};
        int result=poll(&ready,1,50);
        if(result>0 && (ready.revents&POLLIN)) { if(wl_display_read_events(a.display)<0) break; }
        else wl_display_cancel_read(a.display);
        if(result<0 && errno!=EINTR) break;
        if(wl_display_dispatch_pending(a.display)<0) break;
        desktop_idle(&a); if(a.dirty && a.configured && a.buffers<2) draw(&a);
    }
    desktop_cleanup(&a);
    if(a.xkb_state) xkb_state_unref(a.xkb_state); if(a.xkb_keymap) xkb_keymap_unref(a.xkb_keymap); xkb_context_unref(a.xkb_context);
#else
    while(a.running && wl_display_dispatch(a.display)>=0) {}
#endif
    xdg_toplevel_destroy(a.toplevel); xdg_surface_destroy(a.xdg); wl_surface_destroy(a.surface);
    if(a.keyboard) wl_keyboard_release(a.keyboard); if(a.pointer) wl_pointer_release(a.pointer);
    wl_seat_release(a.seat); xdg_wm_base_destroy(a.wm); wl_shm_destroy(a.shm); wl_compositor_destroy(a.compositor); wl_registry_destroy(registry);
    wl_display_flush(a.display); wl_display_disconnect(a.display);
    printf("client-%s: disconnected; frames=%d; releases=%d\n",a.name,a.frames,a.releases);
    return a.frames?0:3;
}
