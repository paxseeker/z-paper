#define _POSIX_C_SOURCE 200809L
#include "wallpaper.h"
#include "z-log.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "wlr-layer-shell-unstable-v1-client.h"
#include "viewporter-client.h"

static void apply_viewport(struct wp_viewport *vp,
    const char *mode, int img_w, int img_h, int out_w, int out_h)
{
    float src_x = 0, src_y = 0, src_w = img_w, src_h = img_h;
    int dst_w = out_w, dst_h = out_h;

    if (strcmp(mode, "cover") == 0) {
        float img_aspect = (float)img_w / img_h;
        float out_aspect = (float)out_w / out_h;
        if (img_aspect > out_aspect) {
            float crop_w = img_h * out_aspect;
            src_x = (img_w - crop_w) / 2.0f;
            src_w = crop_w;
        } else {
            float crop_h = img_w / out_aspect;
            src_y = (img_h - crop_h) / 2.0f;
            src_h = crop_h;
        }
    } else if (strcmp(mode, "fit") == 0) {
        float img_aspect = (float)img_w / img_h;
        float out_aspect = (float)out_w / out_h;
        if (img_aspect > out_aspect) {
            dst_w = out_w;
            dst_h = (int)(out_w / img_aspect);
        } else {
            dst_h = out_h;
            dst_w = (int)(out_h * img_aspect);
        }
    } else if (strcmp(mode, "center") == 0) {
        dst_w = img_w;
        dst_h = img_h;
    } else if (strcmp(mode, "tile") == 0) {
        dst_w = img_w;
        dst_h = img_h;
    }

    wp_viewport_set_source(vp, wl_fixed_from_double(src_x),
        wl_fixed_from_double(src_y),
        wl_fixed_from_double(src_w),
        wl_fixed_from_double(src_h));
    wp_viewport_set_destination(vp, dst_w, dst_h);
}

static void layer_surface_configure(void *data,
    struct zwlr_layer_surface_v1 *surface,
    uint32_t serial, uint32_t width, uint32_t height)
{
    ZpWallpaper *wp = data;
    wp->output_width = width;
    wp->output_height = height;
    zwlr_layer_surface_v1_ack_configure(surface, serial);

    if (!wp->configured) {
        if (wp->viewport) {
            apply_viewport(wp->viewport, wp->mode,
                wp->img_width, wp->img_height, width, height);
        }
        wl_surface_attach(wp->surface, wp->buffer, 0, 0);
        wl_surface_damage_buffer(wp->surface, 0, 0, width, height);
        wl_surface_commit(wp->surface);
        wp->configured = true;
    }
}

static void layer_surface_closed(void *data,
    struct zwlr_layer_surface_v1 *surface)
{
    ZpWallpaper *wp = data;
    INFO("Wallpaper surface closed for %s", wp->output_name);
}

static const struct zwlr_layer_surface_v1_listener layer_surface_listener = {
    .configure = layer_surface_configure,
    .closed   = layer_surface_closed,
};

ZpWallpaper *wallpaper_create(struct zwlr_layer_shell_v1 *layer_shell,
                              struct wp_viewporter *viewporter,
                              struct wl_compositor *compositor,
                              struct wl_output *output,
                              const char *output_name,
                              int output_width, int output_height,
                              struct wl_buffer *buffer,
                              int img_width, int img_height,
                              const char *mode)
{
    ZpWallpaper *wp = calloc(1, sizeof(*wp));
    if (!wp) return NULL;

    wp->output = output;
    wp->output_name = strdup(output_name);
    if (!wp->output_name) { wallpaper_destroy(wp); return NULL; }
    wp->output_width = output_width;
    wp->output_height = output_height;
    wp->img_width = img_width;
    wp->img_height = img_height;
    wp->mode = strdup(mode ? mode : "cover");
    if (!wp->mode) { wallpaper_destroy(wp); return NULL; }

    wp->surface = wl_compositor_create_surface(compositor);
    if (!wp->surface) { wallpaper_destroy(wp); return NULL; }

    wp->layer_surface = zwlr_layer_shell_v1_get_layer_surface(
        layer_shell, wp->surface, output,
        ZWLR_LAYER_SHELL_V1_LAYER_BACKGROUND, "zpaper");
    if (!wp->layer_surface) { wallpaper_destroy(wp); return NULL; }

    zwlr_layer_surface_v1_set_size(wp->layer_surface, 0, 0);
    zwlr_layer_surface_v1_set_anchor(wp->layer_surface,
        ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP |
        ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM |
        ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT |
        ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT);
    zwlr_layer_surface_v1_set_exclusive_zone(wp->layer_surface, -1);
    zwlr_layer_surface_v1_add_listener(wp->layer_surface,
        &layer_surface_listener, wp);

    if (viewporter) {
        wp->viewport = wp_viewporter_get_viewport(viewporter, wp->surface);
    }

    wp->buffer = buffer;
    wl_surface_commit(wp->surface);

    return wp;
}

void wallpaper_destroy(ZpWallpaper *wp) {
    if (!wp) return;
    if (wp->buffer) wl_buffer_destroy(wp->buffer);
    if (wp->viewport) wp_viewport_destroy(wp->viewport);
    if (wp->layer_surface) zwlr_layer_surface_v1_destroy(wp->layer_surface);
    if (wp->surface) wl_surface_destroy(wp->surface);
    free(wp->output_name);
    free(wp->mode);
    free(wp);
}
