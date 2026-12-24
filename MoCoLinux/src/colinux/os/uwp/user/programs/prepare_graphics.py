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
