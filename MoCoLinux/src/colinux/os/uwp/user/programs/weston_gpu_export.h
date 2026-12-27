/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Included in the pinned Pixman importer. Weston still owns all scene state;
 * a registered GPU API bypasses CPU repaint/copy_to_hw_buffer entirely. */
#include "moco_gpu_api.h"
#include <math.h>
#include <string.h>
#include <libweston/plugin-registry.h>
static int moco_gpu_repaint(struct weston_output *output)
{
    const struct moco_gpu_api *api=weston_plugin_api_get(output->compositor,"moco-uwp-gpu-v1",sizeof *api);
    if(!api)return 0;
    struct pixman_renderer *renderer=get_renderer(output->compositor);
    struct moco_gpu_surface *surfaces=calloc(MOCO_GPU_MAX_SURFACES,sizeof *surfaces);
    struct moco_gpu_draw *draws=calloc(MOCO_GPU_MAX_DRAWS,sizeof *draws);
    struct pixman_surface_state *states[MOCO_GPU_MAX_SURFACES],*ps;
    unsigned count=0,draw_count=0;int valid=surfaces && draws;
    wl_list_for_each(ps,&renderer->moco_surfaces,moco_link) {
        if(!valid)break;if(!ps->image || (ps->moco_solid && (!ps->surface->width || !ps->surface->height)))continue;
        if(count==MOCO_GPU_MAX_SURFACES){valid=0;break;}
        struct moco_gpu_surface *item=&surfaces[count];states[count++]=ps;
        item->id=ps->moco_id;item->revision=ps->moco_revision;
        if(ps->moco_solid) {
            item->flags=MOCO_GPU_SOLID;item->width=ps->surface->width;item->height=ps->surface->height;
            memcpy(item->color,ps->moco_color,sizeof item->color);
        }else {
            const pixman_format_code_t format=pixman_image_get_format(ps->image);
            if(format!=PIXMAN_a8r8g8b8 && format!=PIXMAN_x8r8g8b8){valid=0;break;}
            item->width=pixman_image_get_width(ps->image);item->height=pixman_image_get_height(ps->image);item->pitch=pixman_image_get_stride(ps->image);
            item->flags=format==PIXMAN_x8r8g8b8?MOCO_GPU_OPAQUE:0;
            if(ps->moco_exported!=ps->moco_revision)item->pixels=(uintptr_t)pixman_image_get_data(ps->image);
        }
    }
    struct weston_paint_node *node;
    wl_list_for_each_reverse(node,&output->paint_node_z_order_list,z_order_link) {
        if(!valid)break;
        if(node->view->plane!=&output->compositor->primary_plane || !node->surf_xform_valid)continue;
        ps=get_surface_state(node->surface);if(!ps->image)continue;
        if(node->surf_xform.transform){valid=0;break;}
        struct weston_matrix from_output=output->inverse_matrix,transform;
        if(node->view->transform.enabled)weston_matrix_multiply(&from_output,&node->view->transform.inverse);
        else weston_matrix_translate(&from_output,-node->view->geometry.x,-node->view->geometry.y,0);
        if(!ps->moco_solid)weston_matrix_multiply(&from_output,&node->surface->surface_to_buffer_matrix);
        if(weston_matrix_invert(&transform,&from_output)<0 || fabsf(transform.d[3])>0.00001f || fabsf(transform.d[7])>0.00001f || fabsf(transform.d[15]-1)>0.00001f){valid=0;break;}
        float source[4]={0,0,node->surface->width,node->surface->height};
        if(!ps->moco_solid) {
            float lo_x=INFINITY,lo_y=INFINITY,hi_x=-INFINITY,hi_y=-INFINITY;
            for(unsigned corner=0;corner<4;corner++) {
                struct weston_vector point={{(corner&1)?node->surface->width:0,(corner&2)?node->surface->height:0,0,1}};
                weston_matrix_transform(&node->surface->surface_to_buffer_matrix,&point);
                lo_x=fminf(lo_x,point.f[0]);lo_y=fminf(lo_y,point.f[1]);hi_x=fmaxf(hi_x,point.f[0]);hi_y=fmaxf(hi_y,point.f[1]);
            }
            source[0]=fmaxf(0,lo_x);source[1]=fmaxf(0,lo_y);source[2]=fminf(pixman_image_get_width(ps->image),hi_x);source[3]=fminf(pixman_image_get_height(ps->image),hi_y);
        }
        pixman_region32_t region;pixman_region32_init(&region);
        pixman_region32_intersect(&region,&node->view->transform.boundingbox,&output->region);
        pixman_region32_subtract(&region,&region,&node->view->clip);weston_output_region_from_global(output,&region);
        int rectangles=0;pixman_box32_t *boxes=pixman_region32_rectangles(&region,&rectangles);
        for(int i=0;i<rectangles;++i) {
            if(draw_count==MOCO_GPU_MAX_DRAWS){valid=0;break;}
            struct moco_gpu_draw *draw=&draws[draw_count++];draw->surface=ps->moco_id;
            draw->transform[0]=transform.d[0];draw->transform[1]=transform.d[1];draw->transform[2]=transform.d[4];draw->transform[3]=transform.d[5];draw->transform[4]=transform.d[12];draw->transform[5]=transform.d[13];
            memcpy(draw->source,source,sizeof source);draw->clip[0]=boxes[i].x1;draw->clip[1]=boxes[i].y1;draw->clip[2]=boxes[i].x2;draw->clip[3]=boxes[i].y2;
            draw->opacity=node->view->alpha;draw->filter=node->view->transform.enabled || output->current_scale!=node->surface->buffer_viewport.buffer.scale;
        }
        pixman_region32_fini(&region);
    }
    struct moco_gpu_frame frame={1,output->current_mode->width,output->current_mode->height,count,draw_count,0,(uintptr_t)surfaces,(uintptr_t)draws,++renderer->moco_serial};
    if(valid)for(unsigned i=0;i<count;++i)if(surfaces[i].pixels && states[i]->buffer_ref.buffer)wl_shm_buffer_begin_access(states[i]->buffer_ref.buffer->shm_buffer);
    int result=api->present(valid?&frame:NULL,api->data);
    if(valid)for(unsigned i=0;i<count;++i) {
        if(surfaces[i].pixels && states[i]->buffer_ref.buffer)wl_shm_buffer_end_access(states[i]->buffer_ref.buffer->shm_buffer);
        if(!result)states[i]->moco_exported=states[i]->moco_revision;
    }
    free(surfaces);free(draws);return 1;
}
