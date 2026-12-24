/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include <wayland-client.h>
#include "xdg-shell-client-protocol.h"
struct app {
    struct wl_display *display; struct wl_compositor *compositor; struct wl_shm *shm;
    struct xdg_wm_base *wm; struct wl_seat *seat; struct wl_pointer *pointer; struct wl_keyboard *keyboard;
    struct wl_surface *surface; struct xdg_surface *xdg; struct xdg_toplevel *toplevel;
    const char *name; int blue,running,width,height,frames,releases,configured,maximized;
    void *desktop; int px,py,dirty,buffers;
    unsigned text_revision;
    struct xkb_context *xkb_context; struct xkb_keymap *xkb_keymap; struct xkb_state *xkb_state;
};
#ifdef MOCO_DESKTOP_APPS
#include <xkbcommon/xkbcommon.h>
int desktop_init(struct app *);
void desktop_paint(struct app *,uint32_t *);
void desktop_key(struct app *,uint32_t,uint32_t);
void desktop_button(struct app *,uint32_t,uint32_t);
void desktop_idle(struct app *);
void desktop_cleanup(struct app *);
#endif
