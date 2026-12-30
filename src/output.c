#define _POSIX_C_SOURCE 200809L
#include "output.h"
#include "wayland.h"
#include "image.h"
#include "buffer.h"
#include "z-log.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static void output_clear_wallpaper(ZpOutput *out) {
    if (out->wallpaper) {
        wallpaper_destroy(out->wallpaper);
        out->wallpaper = NULL;
    }
    free(out->applied_image_path);
    out->applied_image_path = NULL;
    free(out->applied_mode);
    out->applied_mode = NULL;
    out->applied_mtime_ns = 0;
    out->applied_size = 0;
}

static long long stat_mtime_ns(const struct stat *st) {
    return (long long)st->st_mtim.tv_sec * 1000000000LL + st->st_mtim.tv_nsec;
}

/* ---- wl_output listener ---- */

static void output_geometry(void *data, struct wl_output *wl_output,
    int x, int y, int width_mm, int height_mm, int subpixel,
    const char *make, const char *model, int transform)
{ (void)data; (void)wl_output; (void)x; (void)y;
  (void)width_mm; (void)height_mm; (void)subpixel;
  (void)make; (void)model; (void)transform; }

static void output_mode(void *data, struct wl_output *wl_output,
    uint32_t flags, int width, int height, int refresh)
{
    (void)wl_output; (void)refresh;
    if (!(flags & WL_OUTPUT_MODE_CURRENT)) return;
    ZpOutput *out = data;
    out->width = width;
    out->height = height;
}

static void output_done(void *data, struct wl_output *wl_output) {
    (void)wl_output;
    ZpOutput *out = data;
    out->ready = true;
}

static void output_scale(void *data, struct wl_output *wl_output,
    int32_t factor)
{ (void)data; (void)wl_output; (void)factor; }

static void output_name(void *data, struct wl_output *wl_output,
    const char *name)
{
    (void)wl_output;
    ZpOutput *out = data;
    free(out->name);
    out->name = strdup(name);
    INFO("Output name: %s", name);
}

static void output_description(void *data, struct wl_output *wl_output,
    const char *description)
{ (void)data; (void)wl_output; (void)description; }

static const struct wl_output_listener output_listener = {
    .geometry    = output_geometry,
    .mode        = output_mode,
    .done        = output_done,
    .scale       = output_scale,
    .name        = output_name,
    .description = output_description,
};

/* ---- output manager ---- */

void output_manager_init(ZpOutputManager *mgr) {
    wl_list_init(&mgr->outputs);
    mgr->count = 0;
}

void output_manager_global_add(void *mgr_ptr,
    struct wl_output *wl_output, uint32_t wl_name)
{
    ZpOutputManager *mgr = mgr_ptr;
    ZpOutput *out = calloc(1, sizeof(*out));
    if (!out) return;
    out->wl_output = wl_output;
    out->wl_name = wl_name;
    out->ready = false;
    out->wallpaper = NULL;
    out->image = NULL;
    wl_output_add_listener(wl_output, &output_listener, out);
    wl_list_insert(&mgr->outputs, &out->link);
    mgr->count++;
}

void output_manager_global_remove(void *mgr_ptr, uint32_t wl_name) {
    ZpOutputManager *mgr = mgr_ptr;
    ZpOutput *out, *tmp;
    wl_list_for_each_safe(out, tmp, &mgr->outputs, link) {
        if (out->wl_name == wl_name) {
            output_clear_wallpaper(out);
            if (out->image) image_free(out->image);
            wl_list_remove(&out->link);
            free(out->name);
            free(out);
            mgr->count--;
            return;
        }
    }
}

/* called after wayland roundtrip (so all outputs have name+mode) */
void output_manager_apply_config(ZpOutputManager *mgr,
    struct ZpWayland *wl, ZpConfig *cfg)
{
    ZpOutput *out;
    wl_list_for_each(out, &mgr->outputs, link) {
        if (!out->ready || !out->name) continue;

        if (out->image) { image_free(out->image); out->image = NULL; }

        const char *img_path = NULL;
        const char *mode = cfg->default_mode;
        for (int i = 0; i < cfg->output_count; i++) {
            if (strcmp(out->name, cfg->outputs[i].name) == 0) {
                img_path = cfg->outputs[i].image_path;
                if (cfg->outputs[i].has_mode)
                    mode = cfg->outputs[i].mode;
                break;
            }
        }

        if (!img_path) {
            if (out->wallpaper) output_clear_wallpaper(out);
            continue;
        }

        struct stat st;
        bool have_stat = (stat(img_path, &st) == 0);
        long long mtime_ns = have_stat ? stat_mtime_ns(&st) : 0;
        long long file_size = have_stat ? (long long)st.st_size : 0;

        /* Keep untouched outputs' surfaces alive. Recreating them would
         * re-stack our background surface and cover another wallpaper
         * program's output. */
        if (out->wallpaper &&
            out->applied_image_path &&
            strcmp(out->applied_image_path, img_path) == 0 &&
            out->applied_mode &&
            strcmp(out->applied_mode, mode) == 0 &&
            have_stat &&
            out->applied_mtime_ns == mtime_ns &&
            out->applied_size == file_size) {
            continue;
        }

        if (out->wallpaper) output_clear_wallpaper(out);

        out->image = image_load(img_path);
        if (!out->image) {
            WARN("Cannot load image '%s' for %s", img_path, out->name);
            continue;
        }

        int img_w = out->image->width, img_h = out->image->height;
        struct wl_buffer *buffer = buffer_create(wl->shm, out->image);
        image_free(out->image); out->image = NULL;
        if (!buffer) {
            ERROR("Failed to create buffer for %s", out->name);
            continue;
        }

        out->wallpaper = wallpaper_create(
            wl->layer_shell, wl->viewporter, wl->compositor,
            out->wl_output, out->name,
            out->width, out->height,
            buffer, img_w, img_h,
            mode);

        if (!out->wallpaper) {
            wl_buffer_destroy(buffer);
            ERROR("Failed to create wallpaper for %s", out->name);
            continue;
        }

        out->applied_image_path = strdup(img_path);
        out->applied_mode = strdup(mode);
        out->applied_mtime_ns = mtime_ns;
        out->applied_size = file_size;

        INFO("Wallpaper set for %s: %s (mode=%s)", out->name, img_path, mode);
    }
}

void output_manager_destroy_all(ZpOutputManager *mgr) {
    ZpOutput *out, *tmp;
    wl_list_for_each_safe(out, tmp, &mgr->outputs, link) {
        output_clear_wallpaper(out);
        if (out->image)     image_free(out->image);
        wl_list_remove(&out->link);
        free(out->name);
        free(out);
    }
    mgr->count = 0;
}

void output_manager_destroy(ZpOutputManager *mgr) {
    output_manager_destroy_all(mgr);
}
