#ifndef ZPAPER_WALLPAPER_H
#define ZPAPER_WALLPAPER_H

#include <stdbool.h>
#include <wayland-client.h>

struct zwlr_layer_shell_v1;
struct wp_viewporter;
struct wl_output;

typedef struct {
    struct wl_surface *surface;
    struct zwlr_layer_surface_v1 *layer_surface;
    struct wp_viewport *viewport;
    struct wl_buffer *buffer;
    struct wl_output *output;
    char *output_name;
    char *mode;

    int output_width;
    int output_height;
    int img_width;
    int img_height;
    bool configured;
} ZpWallpaper;

ZpWallpaper *wallpaper_create(struct zwlr_layer_shell_v1 *layer_shell,
                              struct wp_viewporter *viewporter,
                              struct wl_compositor *compositor,
                              struct wl_output *output,
                              const char *output_name,
                              int output_width, int output_height,
                              struct wl_buffer *buffer,
                              int img_width, int img_height,
                              const char *mode);

void wallpaper_destroy(ZpWallpaper *wp);

#endif
