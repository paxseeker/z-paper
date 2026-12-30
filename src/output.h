#ifndef ZPAPER_OUTPUT_H
#define ZPAPER_OUTPUT_H

#include <wayland-client.h>
#include <stdbool.h>
#include "config.h"
#include "wallpaper.h"

struct ZpWayland;
struct ZpImage;

typedef struct {
    struct wl_list link;        /* wayland list link */
    struct wl_output *wl_output;
    uint32_t wl_name;
    char *name;                 /* from wl_output.name event */
    int width;                  /* from wl_output.mode event */
    int height;
    bool ready;                 /* name + mode received */
    ZpWallpaper *wallpaper;
    struct ZpImage *image;
    char *applied_image_path;   /* config currently shown on this output */
    char *applied_mode;
    long long applied_mtime_ns;
    long long applied_size;
} ZpOutput;

typedef struct {
    struct wl_list outputs;
    int count;
} ZpOutputManager;

void output_manager_init(ZpOutputManager *mgr);
void output_manager_global_add(void *mgr,
    struct wl_output *wl_output, uint32_t wl_name);
void output_manager_global_remove(void *mgr, uint32_t wl_name);
void output_manager_apply_config(ZpOutputManager *mgr,
    struct ZpWayland *wl, ZpConfig *cfg);
void output_manager_destroy_all(ZpOutputManager *mgr);
void output_manager_destroy(ZpOutputManager *mgr);

#endif
