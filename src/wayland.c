#define _POSIX_C_SOURCE 200809L
#include "wayland.h"

#include "wlr-layer-shell-unstable-v1-client.h"
#include "viewporter-client.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void registry_global(void *data, struct wl_registry *registry,
    uint32_t name, const char *interface, uint32_t version)
{
    ZpWayland *wl = data;

    if (strcmp(interface, wl_compositor_interface.name) == 0) {
        wl->compositor = wl_registry_bind(registry, name,
            &wl_compositor_interface, 4);
    } else if (strcmp(interface, zwlr_layer_shell_v1_interface.name) == 0) {
        wl->layer_shell = wl_registry_bind(registry, name,
            &zwlr_layer_shell_v1_interface, 1);
    } else if (strcmp(interface, wl_shm_interface.name) == 0) {
        wl->shm = wl_registry_bind(registry, name,
            &wl_shm_interface, 1);
    } else if (strcmp(interface, wp_viewporter_interface.name) == 0) {
        wl->viewporter = wl_registry_bind(registry, name,
            &wp_viewporter_interface, 1);
    } else if (strcmp(interface, wl_output_interface.name) == 0) {
        struct wl_output *output = wl_registry_bind(registry, name,
            &wl_output_interface, 4);
        if (wl->output_global_add)
            wl->output_global_add(wl->output_mgr_data, output, name);
    }
}

static void registry_global_remove(void *data, struct wl_registry *registry,
    uint32_t name)
{
    ZpWayland *wl = data;
    if (wl->output_global_remove)
        wl->output_global_remove(wl->output_mgr_data, name);
}

static const struct wl_registry_listener registry_listener = {
    .global = registry_global,
    .global_remove = registry_global_remove,
};

int wayland_init(ZpWayland *wl) {
    wl->display = wl_display_connect(NULL);
    if (!wl->display) return -1;

    wl->registry = wl_display_get_registry(wl->display);
    if (!wl->registry) return -1;
    wl_registry_add_listener(wl->registry, &registry_listener, wl);

    wl_display_roundtrip(wl->display);  // get globals
    wl_display_roundtrip(wl->display);  // second round for bind + wl_output name/mode

    if (!wl->compositor || !wl->layer_shell || !wl->shm || !wl->viewporter)
        return -1;

    wl->running = true;
    return 0;
}

void wayland_roundtrip(ZpWayland *wl) {
    wl_display_roundtrip(wl->display);
}

void wayland_destroy(ZpWayland *wl) {
    if (!wl) return;
    if (wl->viewporter) wp_viewporter_destroy(wl->viewporter);
    if (wl->shm) wl_shm_destroy(wl->shm);
    if (wl->layer_shell) zwlr_layer_shell_v1_destroy(wl->layer_shell);
    if (wl->compositor) wl_compositor_destroy(wl->compositor);
    if (wl->registry) wl_registry_destroy(wl->registry);
    if (wl->display) {
        wl_display_flush(wl->display);
        wl_display_disconnect(wl->display);
    }
    memset(wl, 0, sizeof(*wl));
}
