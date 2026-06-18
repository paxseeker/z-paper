#ifndef ZPAPER_WAYLAND_H
#define ZPAPER_WAYLAND_H

#include <wayland-client.h>
#include <stdbool.h>

struct zwlr_layer_shell_v1;
struct wp_viewporter;

/* Called when a wl_output global appears. user_data = ZpWayland. */
typedef void (*wayland_output_global_fn)(void *user_data,
    struct wl_output *wl_output, uint32_t name);
/* Called when a wl_output global disappears. */
typedef void (*wayland_output_global_remove_fn)(void *user_data, uint32_t name);

typedef struct ZpWayland {
    struct wl_display *display;
    struct wl_registry *registry;
    struct wl_compositor *compositor;
    struct wl_shm *shm;
    struct zwlr_layer_shell_v1 *layer_shell;
    struct wp_viewporter *viewporter;
    volatile bool running;
    void *output_mgr_data;                              /* opaque for output mgr */
    wayland_output_global_fn output_global_add;
    wayland_output_global_remove_fn output_global_remove;
} ZpWayland;

int wayland_init(ZpWayland *wl);
void wayland_roundtrip(ZpWayland *wl);
void wayland_destroy(ZpWayland *wl);

#endif
