# SPDX-License-Identifier: GPL-2.0-or-later
"""Build real libweston/Pixman with the UWP platform adapter, not Linux seats."""
from pathlib import Path
import sys
root=Path(sys.argv[1])
sources=root/'.native-kernel/graphics-sources'
def patch(path,transform):
    original=path.with_name(path.name+'.moco-original')
    if not original.exists(): original.write_bytes(path.read_bytes())
    text=transform(original.read_text())
    if path.read_text()!=text: path.write_text(text,newline='\n')

# pkgconf on Windows already applies PKG_CONFIG_SYSROOT_DIR to this variable.
patch(sources/'wayland-protocols-1.31/wayland-protocols.pc.in',lambda text:text.replace('${pc_sysrootdir}', ''))
def weston_top(text):
    text=text.replace("dep_libinput = dependency('libinput', version: '>= 0.8.0')",'# Physical devices are supplied by the UWP backend.')
    text=text.replace("dep_libevdev = dependency('libevdev')",'')
    for part in ('xwayland','compositor','desktop-shell','fullscreen-shell','ivi-shell','kiosk-shell','remoting','pipewire','clients','wcap','tests','data','man'):
        text=text.replace("subdir('"+part+"')",'')
    return text
weston=sources/'weston-10.0.1'
patch(weston/'meson.build',weston_top)
patch(weston/'shared/meson.build',lambda text:text[:text.index('srcs_cairo_shared =')]+text[text.index('dep_matrix_c ='):])
patch(weston/'libweston/meson.build',lambda text:text[:text.index('srcs_session_helper =')]+"\nsubdir('backend-headless')\n")
patch(weston/'shared/os-compatibility.c',lambda text:text.replace('#ifdef HAVE_POSIX_FALLOCATE','#if 0 /* UWP NOMMU shmem uses its contiguous ftruncate allocator. */'))
def headless(text):
    anchor='\tec->renderer->repaint_output(&output->base, damage);'
    assert text.count(anchor)==1
    return text.replace(anchor,anchor+'''
    /* MOCO_UWP_OUTPUT: libweston renders; the host only presents the frame. */
    struct moco_output_api { int (*present)(void *, int, int, int, void *); void *data; };
    const struct moco_output_api *api = weston_plugin_api_get(ec, "moco-uwp-output-v1", sizeof(*api));
    if (api && output->image_buf && api->present(output->image_buf,
            output_base->current_mode->width, output_base->current_mode->height,
            output_base->current_mode->width * 4, api->data) < 0)
        weston_compositor_exit(ec);
''',1)
patch(weston/'libweston/backend-headless/headless.c',headless)
# Reuse the upstream SHM importer, paint order, clipping and transforms. The
# GPU path bypasses Pixman's repaint and full-frame copy when negotiated.
import shutil
programs=Path(__file__).parent
shutil.copyfile(programs.parent/'graphics_transport.h',weston/'libweston/moco_graphics_transport.h')
api=(programs/'weston_gpu_api.h').read_text().replace('"../graphics_transport.h"','"moco_graphics_transport.h"')
(weston/'libweston/moco_gpu_api.h').write_text(api)
shutil.copyfile(programs/'weston_gpu_export.h',weston/'libweston/moco_gpu_export.h')
def gpu_importer(text):
    text=text.replace('#include "color.h"','#include "color.h"\n#include "moco_gpu_api.h"\n#include <libweston/plugin-registry.h>')
    anchor='\tstruct pixman_output_state *po = get_output_state(output);\n\tpixman_image_t *out_buf;'
    text=text.replace(anchor,anchor+'\n    const struct moco_gpu_api *gpu=weston_plugin_api_get(output->compositor,"moco-uwp-gpu-v1",sizeof *gpu);\n    if(gpu){if(format!=PIXMAN_a8r8g8b8 && format!=PIXMAN_x8r8g8b8)return -1;return gpu->read_pixels(pixels,x,y,width,height,gpu->data);}')
    text=text.replace('struct pixman_surface_state {','struct pixman_surface_state {\n    struct wl_list moco_link;\n    uint64_t moco_id,moco_revision,moco_exported;\n    int moco_solid;float moco_color[4];')
    text=text.replace('struct weston_renderer base;','struct weston_renderer base;\n    struct wl_list moco_surfaces;uint64_t moco_next,moco_serial;')
    text=text.replace('\tsurface->renderer_state = ps;','\tps->moco_id=++pr->moco_next;ps->moco_revision=1;wl_list_insert(pr->moco_surfaces.prev,&ps->moco_link);\n\tsurface->renderer_state = ps;')
    text=text.replace('\twl_list_remove(&ps->surface_destroy_listener.link);','\twl_list_remove(&ps->moco_link);\n\twl_list_remove(&ps->surface_destroy_listener.link);')
    text=text.replace('\twl_signal_init(&renderer->destroy_signal);','\twl_list_init(&renderer->moco_surfaces);\n\twl_signal_init(&renderer->destroy_signal);')
    text=text.replace('\t/* No-op for pixman renderer */','\tif(pixman_region32_not_empty(&surface->damage))++get_surface_state(surface)->moco_revision;')
    anchor='\tweston_buffer_reference(&ps->buffer_ref, buffer);'
    text=text.replace(anchor,'\tps->moco_solid=0;++ps->moco_revision;\n'+anchor)
    anchor='\tcolor.red = red * 0xffff;'
    text=text.replace(anchor,'\tps->moco_solid=1;++ps->moco_revision;ps->moco_color[0]=red;ps->moco_color[1]=green;ps->moco_color[2]=blue;ps->moco_color[3]=alpha;\n'+anchor)
    anchor='static void\npixman_renderer_repaint_output'
    text=text.replace(anchor,'#include "moco_gpu_export.h"\n\n'+anchor)
    anchor='\tassert(output->from_blend_to_output_by_backend ||'
    text=text.replace(anchor,'\tif(moco_gpu_repaint(output)){po->hw_extra_damage=NULL;wl_signal_emit(&output->frame_signal,output_damage);return;}\n\n'+anchor)
    return text
patch(weston/'libweston/pixman-renderer.c',gpu_importer)

def shm(text):
    anchor='static pthread_once_t wl_shm_sigbus_once'
    at=text.index(anchor)
    text=text[:at]+'/* Use the upstream portable grow/remap path. */\n#undef MREMAP_MAYMOVE\n'+text[at:]
    anchor='\tpool->internal_refcount = 1;'
    assert text.count(anchor)==1
    text=text.replace(anchor,'''    /* The cooperative UWP VM cannot replace a live section alias on SIGBUS.
     * A real SHRINK seal makes access safe; reject unsupported pools early. */
    if (!pool->sigbus_is_impossible) {
        wl_resource_post_error(resource, WL_SHM_ERROR_INVALID_FD,
                               "UWP requires a SHRINK-sealed pool with sufficient size");
        free(pool);
        goto err_close;
    }
'''+anchor,1)
    anchor='\tpool->new_size = size;'
    assert text.count(anchor)==2
    text=text.replace(anchor,'''    struct stat current;
    if (fstat(pool->mmap_fd, &current) < 0 || current.st_size < size) {
        wl_resource_post_error(resource, WL_SHM_ERROR_INVALID_FD, "pool resize exceeds sealed file");
        return;
    }
'''+anchor,1)
    return text
patch(sources/'wayland-1.22.0/src/wayland-shm.c',shm)
print('Prepared libweston UWP output and sealed Wayland SHM adapter')
