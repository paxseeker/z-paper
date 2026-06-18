# zpaper Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Build a Wayland wallpaper program that displays static images using wlr-layer-shell and linux-dmabuf zero-copy.

**Architecture:** C11 program using Wayland client protocols (layer-shell for background, linux-dmabuf for zero-copy buffer, viewporter for scaling). Single-header libraries for CLI parsing (z-cli.h), JSON config (z-json.h), logging (z-log.h), and image decoding (stb_image.h). DRM dumb buffers export dmabuf fds for zero-copy display.

**Tech Stack:** C11, Meson, Wayland-Client, libdrm, pthreads, stb_image.h

---

### Task 1: Meson Build System

**Files:**
- Modify: `meson.build`
- Create: `src/meson.build`

- [ ] **Step 1: Write root `meson.build`**

```python
project('zpaper', 'c',
    version: '0.1.0',
    meson_version: '>=0.60.0',
    default_options: [
        'c_std=c11',
        'warning_level=3',
        'buildtype=debugoptimized',
    ])

fs = import('fs')

# Dependencies
dep_wayland_client = dependency('wayland-client')
dep_libdrm = dependency('libdrm')
dep_pthread = dependency('threads')
dep_m = dependency('m', required: false)

# Wayland protocol code generation
wayland_scanner = find_program('wayland-scanner')

protocol_xmls = [
    'protocol/wlr-layer-shell-unstable-v1.xml',
    'protocol/linux-dmabuf-v1.xml',
    'protocol/viewporter.xml',
    'protocol/xdg-shell.xml',
]

proto_src = []
proto_hdr = []

foreach xml : protocol_xmls
    basename = xml.split('/')[-1]
    name = basename.split('.')[0]

    hdr = custom_target(name + '_client_header',
        output: name + '-client.h',
        input: xml,
        command: [wayland_scanner, 'client-header', '@INPUT@', '@OUTPUT@'])

    src = custom_target(name + '_private_code',
        output: name + '-code.c',
        input: xml,
        command: [wayland_scanner, 'private-code', '@INPUT@', '@OUTPUT@'])

    proto_hdr += hdr
    proto_src += src
endforeach

subdir('src')
```

- [ ] **Step 2: Write `src/meson.build`**

```python
zpaper_src = files(
    'config.c',
    'wayland.c',
    'output.c',
    'wallpaper.c',
    'dmabuf.c',
    'main.c',
    'image.c',
)

executable('zpaper',
    zpaper_src + proto_src,
    proto_hdr,
    include_directories: include_directories('..'),
    dependencies: [
        dep_wayland_client,
        dep_libdrm,
        dep_pthread,
        dep_m,
    ],
    install: true)
```

- [ ] **Step 3: Verify meson setup compiles (might fail on missing sources, that's OK)**

Run:
```bash
meson setup build
```
Expected: configures successfully but build may fail (sources not written yet)

---

### Task 2: Config Module

**Files:**
- Create: `src/config.h`
- Create: `src/config.c`

- [ ] **Step 1: Write `src/config.h`**

```c
#ifndef ZPAPER_CONFIG_H
#define ZPAPER_CONFIG_H

#include <stdbool.h>

#define ZPAPER_MAX_OUTPUTS 16

typedef struct {
    char *name;        // output name (e.g. "eDP-1")
    char *image_path;  // wallpaper image path
    char *mode;        // "cover", "fill", "fit", "center", "tile" (NULL = use default)
    bool has_mode;
} OutputEntry;

typedef struct {
    char *default_mode;       // global default mode
    OutputEntry outputs[ZPAPER_MAX_OUTPUTS];
    int output_count;
    char *config_path;        // path to config file (~/.config/zpaper/config.json)
    bool reload;              // --reload flag
} ZpConfig;

int  config_parse(ZpConfig *cfg, int argc, char **argv);
void config_free(ZpConfig *cfg);
void config_print(ZpConfig *cfg); // debug print

#endif
```

- [ ] **Step 2: Write `src/config.c`**

```c
#define _POSIX_C_SOURCE 200809L
#include "config.h"
#include "z-log.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>

// We need Z_CLI_IMPLEMENTATION and Z_JSON_IMPLEMENTATION in exactly ONE .c file
#define Z_CLI_IMPLEMENTATION
#include "z-cli.h"
#define Z_JSON_IMPLEMENTATION
#include "z-json.h"

static void config_merge_json(ZpConfig *cfg, const char *path) {
    ZJson *root = z_json_parse_file(path);
    if (!root) {
        WARN("Cannot read config file: %s", path);
        return;
    }

    // Global default mode
    const char *global_mode = z_json_get_string(root, "mode", NULL);
    if (global_mode && !cfg->default_mode) {
        cfg->default_mode = strdup(global_mode);
    }

    // Per-output config
    ZJson *outputs = z_json_object_get(root, "outputs");
    if (outputs && outputs->type == Z_JSON_OBJECT) {
        for (size_t i = 0; i < outputs->value.object.count; i++) {
            const char *out_name = outputs->value.object.keys[i];
            ZJson *out_cfg = outputs->value.object.values[i];

            if (cfg->output_count >= ZPAPER_MAX_OUTPUTS) break;

            OutputEntry *entry = &cfg->outputs[cfg->output_count];
            entry->name = strdup(out_name);
            entry->has_mode = false;

            const char *img = z_json_get_string(out_cfg, "image", NULL);
            entry->image_path = img ? strdup(img) : NULL;

            const char *mode = z_json_get_string(out_cfg, "mode", NULL);
            if (mode) {
                entry->mode = strdup(mode);
                entry->has_mode = true;
            }

            cfg->output_count++;
        }
    }

    z_json_free(root);
}

int config_parse(ZpConfig *cfg, int argc, char **argv) {
    memset(cfg, 0, sizeof(*cfg));
    cfg->default_mode = strdup("cover");

    // CLI args
    z_cli_t cli;
    z_cli_init(&cli, "zpaper", "0.1.0");
    z_cli_set_description(&cli, "Wayland wallpaper daemon");

    char *cli_image = NULL;
    char *cli_output = NULL;
    char *cli_mode = NULL;
    char *cli_config = NULL;

    z_cli_add_option(&cli, 'o', "output", "Output name (e.g. eDP-1)", Z_CLI_STRING, &cli_output);
    z_cli_add_option(&cli, 'i', "image", "Path to wallpaper image", Z_CLI_STRING, &cli_image);
    z_cli_add_option(&cli, 'm', "mode", "Fit mode: cover/fill/fit/center/tile", Z_CLI_STRING, &cli_mode);
    z_cli_add_option(&cli, 'c', "config", "Config file path", Z_CLI_STRING, &cli_config);
    z_cli_add_flag(&cli, 'r', "reload", "Reload config and wallpapers", &cfg->reload);
    z_cli_add_flag(&cli, 'h', "help", "Show this help", NULL);

    if (z_cli_parse(&cli, argc, argv) != 0) {
        z_cli_print_help(&cli);
        z_cli_destroy(&cli);
        return -1;
    }

    // --help
    for (int i = 0; i < cli.arg_count; i++) {
        if (cli.args[i].found && cli.args[i].long_name &&
            strcmp(cli.args[i].long_name, "help") == 0) {
            z_cli_print_help(&cli);
            z_cli_destroy(&cli);
            return 1; // special: help shown
        }
    }

    // Config file path
    const char *home = getenv("HOME");
    if (cli_config) {
        cfg->config_path = strdup(cli_config);
    } else if (home) {
        char path[1024];
        snprintf(path, sizeof(path), "%s/.config/zpaper/config.json", home);
        cfg->config_path = strdup(path);
    }

    // Load JSON config first (CLI overrides)
    if (cfg->config_path) {
        FILE *f = fopen(cfg->config_path, "r");
        if (f) {
            fclose(f);
            config_merge_json(cfg, cfg->config_path);
        }
    }

    // CLI overrides
    if (cli_output && cli_image) {
        // CLI --output + --image creates/overrides one entry
        OutputEntry *entry = NULL;
        for (int i = 0; i < cfg->output_count; i++) {
            if (strcmp(cfg->outputs[i].name, cli_output) == 0) {
                entry = &cfg->outputs[i];
                break;
            }
        }
        if (!entry && cfg->output_count < ZPAPER_MAX_OUTPUTS) {
            entry = &cfg->outputs[cfg->output_count++];
            entry->name = strdup(cli_output);
        }
        if (entry) {
            free(entry->image_path);
            entry->image_path = strdup(cli_image);
            if (cli_mode) {
                free(entry->mode);
                entry->mode = strdup(cli_mode);
                entry->has_mode = true;
            }
        }
    } else if (cli_image && !cli_output) {
        // --image without --output: apply to all current outputs, or create unnamed
        for (int i = 0; i < cfg->output_count; i++) {
            free(cfg->outputs[i].image_path);
            cfg->outputs[i].image_path = strdup(cli_image);
            if (cli_mode) {
                free(cfg->outputs[i].mode);
                cfg->outputs[i].mode = strdup(cli_mode);
                cfg->outputs[i].has_mode = true;
            }
        }
    }

    // If --mode without --image/--output, set global default
    if (cli_mode && !cli_image) {
        free(cfg->default_mode);
        cfg->default_mode = strdup(cli_mode);
    }

    z_cli_destroy(&cli);
    return 0;
}

void config_free(ZpConfig *cfg) {
    free(cfg->default_mode);
    free(cfg->config_path);
    for (int i = 0; i < cfg->output_count; i++) {
        free(cfg->outputs[i].name);
        free(cfg->outputs[i].image_path);
        free(cfg->outputs[i].mode);
    }
    memset(cfg, 0, sizeof(*cfg));
}

void config_print(ZpConfig *cfg) {
    INFO("Config: mode=%s outputs=%d", cfg->default_mode, cfg->output_count);
    for (int i = 0; i < cfg->output_count; i++) {
        INFO("  output[%d]: name=%s image=%s mode=%s", i,
            cfg->outputs[i].name,
            cfg->outputs[i].image_path ? cfg->outputs[i].image_path : "(null)",
            cfg->outputs[i].has_mode ? cfg->outputs[i].mode : cfg->default_mode);
    }
}
```

---

### Task 3: Wayland Module

**Files:**
- Create: `src/wayland.h`
- Create: `src/wayland.c`

- [ ] **Step 1: Write `src/wayland.h`**

```c
#ifndef ZPAPER_WAYLAND_H
#define ZPAPER_WAYLAND_H

#include <wayland-client.h>
#include <stdbool.h>

struct zwlr_layer_shell_v1;
struct zwp_linux_dmabuf_v1;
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
    struct zwlr_layer_shell_v1 *layer_shell;
    struct zwp_linux_dmabuf_v1 *dmabuf;
    struct wp_viewporter *viewporter;
    void *output_mgr_data;                              /* opaque for output mgr */
    wayland_output_global_fn output_global_add;
    wayland_output_global_remove_fn output_global_remove;
} ZpWayland;

int  wayland_init(ZpWayland *wl);
void wayland_roundtrip(ZpWayland *wl);
void wayland_destroy(ZpWayland *wl);

#endif
```

- [ ] **Step 2: Write `src/wayland.c`**

```c
#define _POSIX_C_SOURCE 200809L
#include "wayland.h"

#include "wlr-layer-shell-unstable-v1-client.h"
#include "linux-dmabuf-v1-client.h"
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
    } else if (strcmp(interface, zwp_linux_dmabuf_v1_interface.name) == 0) {
        wl->dmabuf = wl_registry_bind(registry, name,
            &zwp_linux_dmabuf_v1_interface, 3);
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
    wl_registry_add_listener(wl->registry, &registry_listener, wl);

    wl_display_roundtrip(wl->display);  // get globals
    wl_display_roundtrip(wl->display);  // second round for bind + wl_output name/mode

    if (!wl->compositor || !wl->layer_shell || !wl->dmabuf || !wl->viewporter)
        return -1;

    return 0;
}

void wayland_roundtrip(ZpWayland *wl) {
    wl_display_roundtrip(wl->display);
}

void wayland_destroy(ZpWayland *wl) {
    if (wl->viewporter) wp_viewporter_destroy(wl->viewporter);
    if (wl->dmabuf) zwp_linux_dmabuf_v1_destroy(wl->dmabuf);
    if (wl->layer_shell) zwlr_layer_shell_v1_destroy(wl->layer_shell);
    if (wl->compositor) wl_compositor_destroy(wl->compositor);
    if (wl->registry) wl_registry_destroy(wl->registry);
    if (wl->display) {
        wl_display_flush(wl->display);
        wl_display_disconnect(wl->display);
    }
    memset(wl, 0, sizeof(*wl));
}
```

---

### Task 4: Image Module

**Files:**
- Create: `src/image.h`
- Create: `src/image.c`

- [ ] **Step 1: Write `src/image.h`**

```c
#ifndef ZPAPER_IMAGE_H
#define ZPAPER_IMAGE_H

typedef struct ZpImage {
    unsigned char *data; // RGBA pixels
    int width;
    int height;
} ZpImage;

ZpImage *image_load(const char *path);
void     image_free(ZpImage *img);

#endif
```

- [ ] **Step 2: Write `src/image.c`**

```c
#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"

#include "image.h"
#include <stdlib.h>

ZpImage *image_load(const char *path) {
    int w, h, channels;
    unsigned char *data = stbi_load(path, &w, &h, &channels, 4);
    if (!data) return NULL;

    ZpImage *img = malloc(sizeof(*img));
    if (!img) { stbi_image_free(data); return NULL; }
    img->data = data;
    img->width = w;
    img->height = h;
    return img;
}

void image_free(ZpImage *img) {
    if (!img) return;
    stbi_image_free(img->data);
    free(img);
}
```

---

### Task 5: DMABUF Module

**Files:**
- Create: `src/dmabuf.h`
- Create: `src/dmabuf.c`

- [ ] **Step 1: Write `src/dmabuf.h`**

```c
#ifndef ZPAPER_DMABUF_H
#define ZPAPER_DMABUF_H

#include <wayland-client.h>
#include "image.h"

struct zwp_linux_dmabuf_v1;

struct wl_buffer *dmabuf_create_buffer(struct zwp_linux_dmabuf_v1 *dmabuf,
                                       ZpImage *img);
void              dmabuf_destroy_buffer(struct wl_buffer *buffer);

#endif
```

- [ ] **Step 2: Write `src/dmabuf.c`**

```c
#define _POSIX_C_SOURCE 200809L
#include "dmabuf.h"
#include "z-log.h"

#include <fcntl.h>
#include <unistd.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <xf86drm.h>
#include <xf86drmMode.h>

#include "linux-dmabuf-v1-client.h"

/*
 * DRM format: ABGR8888 on little-endian = byte order R,G,B,A,
 * which matches stb_image RGBA output directly.
 */
#define DRM_FORMAT_ABGR8888 0x34374241

static int dumb_buffer_fill(int fd, int width, int height,
                            const unsigned char *pixels)
{
    struct drm_mode_create_dumb create = {0};
    create.width = width;
    create.height = height;
    create.bpp = 32;

    int ret = drmIoctl(fd, DRM_IOCTL_MODE_CREATE_DUMB, &create);
    if (ret < 0) return -1;

    uint32_t handle = create.handle;
    uint32_t stride = create.pitch;
    uint64_t size = create.size;

    // mmap
    struct drm_mode_map_dumb map = {0};
    map.handle = handle;
    ret = drmIoctl(fd, DRM_IOCTL_MODE_MAP_DUMB, &map);
    if (ret < 0) return -1;

    unsigned char *map_addr = mmap(NULL, size, PROT_READ | PROT_WRITE,
                                   MAP_SHARED, fd, map.offset);
    if (map_addr == MAP_FAILED) return -1;

    // Copy pixels row by row
    for (int y = 0; y < height; y++) {
        memcpy(map_addr + y * stride,
               pixels + y * width * 4,
               width * 4);
    }

    munmap(map_addr, size);

    // Export as dmabuf fd
    struct drm_prime_handle prime = {0};
    prime.handle = handle;
    prime.fd = -1;
    ret = drmIoctl(fd, DRM_IOCTL_PRIME_HANDLE_TO_FD, &prime);
    if (ret < 0) return -1;

    // Clean up dumb buffer (we only need the dmabuf fd now)
    struct drm_mode_destroy_dumb destroy = {0};
    destroy.handle = handle;
    drmIoctl(fd, DRM_IOCTL_MODE_DESTROY_DUMB, &destroy);

    return prime.fd;
}

static int open_render_node(void) {
    const char *nodes[] = {
        "/dev/dri/renderD129",
        "/dev/dri/renderD128",
        "/dev/dri/renderD130",
    };
    for (size_t i = 0; i < sizeof(nodes)/sizeof(nodes[0]); i++) {
        int fd = open(nodes[i], O_RDWR);
        if (fd >= 0) return fd;
    }
    return -1;
}

struct wl_buffer *dmabuf_create_buffer(struct zwp_linux_dmabuf_v1 *dmabuf,
                                       ZpImage *img)
{
    int drm_fd = open_render_node();
    if (drm_fd < 0) {
        ERROR("Cannot open DRM render node");
        return NULL;
    }

    int dmabuf_fd = dumb_buffer_fill(drm_fd, img->width, img->height, img->data);
    if (dmabuf_fd < 0) {
        ERROR("Failed to create dumb buffer / export dmabuf");
        close(drm_fd);
        return NULL;
    }

    // Create params object
    struct zwp_linux_buffer_params_v1 *params =
        zwp_linux_dmabuf_v1_create_params(dmabuf);

    zwp_linux_buffer_params_v1_add(params,
        dmabuf_fd,
        0, // plane_idx
        0, // offset
        img->width * 4, // stride (32bpp)
        0, 0  // modifier (linear)
    );

    struct wl_buffer *buffer = zwp_linux_buffer_params_v1_create_immed(
        params, img->width, img->height,
        DRM_FORMAT_ABGR8888, 0);

    zwp_linux_buffer_params_v1_destroy(params);
    close(dmabuf_fd);
    close(drm_fd);

    if (!buffer) {
        ERROR("Failed to create wl_buffer from dmabuf");
    }

    return buffer;
}

void dmabuf_destroy_buffer(struct wl_buffer *buffer) {
    if (buffer) wl_buffer_destroy(buffer);
}
```

---

### Task 6: Wallpaper Module

**Files:**
- Create: `src/wallpaper.h`
- Create: `src/wallpaper.c`

- [ ] **Step 1: Write `src/wallpaper.h`**

```c
#ifndef ZPAPER_WALLPAPER_H
#define ZPAPER_WALLPAPER_H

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
```

- [ ] **Step 2: Write `src/wallpaper.c`**

```c
#define _POSIX_C_SOURCE 200809L
#include "wallpaper.h"
#include "z-log.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "wlr-layer-shell-unstable-v1-client.h"
#include "viewporter-client.h"

static void layer_surface_configure(void *data,
    struct zwlr_layer_surface_v1 *surface,
    uint32_t serial, uint32_t width, uint32_t height)
{
    ZpWallpaper *wp = data;
    wp->output_width = width;
    wp->output_height = height;
    zwlr_layer_surface_v1_ack_configure(surface, serial);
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

static void apply_viewport(struct wp_viewport *vp,
    const char *mode, int img_w, int img_h, int out_w, int out_h)
{
    float src_x = 0, src_y = 0, src_w = img_w, src_h = img_h;
    int dst_x = 0, dst_y = 0, dst_w = out_w, dst_h = out_h;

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
            dst_y = (out_h - dst_h) / 2;
        } else {
            dst_h = out_h;
            dst_w = (int)(out_h * img_aspect);
            dst_x = (out_w - dst_w) / 2;
        }
    } else if (strcmp(mode, "center") == 0) {
        dst_x = (out_w - img_w) / 2;
        dst_y = (out_h - img_h) / 2;
        dst_w = img_w;
        dst_h = img_h;
    } else if (strcmp(mode, "tile") == 0) {
        dst_w = img_w;
        dst_h = img_h;
    }
    // "fill": use default (full output, full source)

    wp_viewport_set_source(vp, wl_fixed_from_double(src_x),
        wl_fixed_from_double(src_y),
        wl_fixed_from_double(src_w),
        wl_fixed_from_double(src_h));
    wp_viewport_set_destination(vp, dst_w, dst_h);
}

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

    wp->buffer = buffer;
    wp->output = output;
    wp->output_name = strdup(output_name);
    wp->output_width = output_width;
    wp->output_height = output_height;
    wp->img_width = img_width;
    wp->img_height = img_height;
    wp->mode = strdup(mode ? mode : "cover");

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
        apply_viewport(wp->viewport, wp->mode,
            img_width, img_height, output_width, output_height);
    }

    wl_surface_attach(wp->surface, wp->buffer, 0, 0);
    wl_surface_damage_buffer(wp->surface, 0, 0, output_width, output_height);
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
```

---

### Task 7: Output Module

**Files:**
- Create: `src/output.h`
- Create: `src/output.c`

- [ ] **Step 1: Write `src/output.h`**

```c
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
```

- [ ] **Step 2: Write `src/output.c`**

```c
#define _POSIX_C_SOURCE 200809L
#include "output.h"
#include "wayland.h"
#include "image.h"
#include "dmabuf.h"
#include "z-log.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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
            if (out->wallpaper) wallpaper_destroy(out->wallpaper);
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

        if (out->wallpaper) { wallpaper_destroy(out->wallpaper); out->wallpaper = NULL; }
        if (out->image)     { image_free(out->image);           out->image = NULL; }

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
        if (!img_path) continue;

        out->image = image_load(img_path);
        if (!out->image) {
            WARN("Cannot load image '%s' for %s", img_path, out->name);
            continue;
        }

        struct wl_buffer *buffer = dmabuf_create_buffer(wl->dmabuf, out->image);
        if (!buffer) {
            image_free(out->image); out->image = NULL;
            ERROR("Failed to create buffer for %s", out->name);
            continue;
        }

        out->wallpaper = wallpaper_create(
            wl->layer_shell, wl->viewporter, wl->compositor,
            out->wl_output, out->name,
            out->width, out->height,
            buffer,
            out->image->width, out->image->height,
            mode);

        if (!out->wallpaper) {
            wl_buffer_destroy(buffer);
            image_free(out->image); out->image = NULL;
            ERROR("Failed to create wallpaper for %s", out->name);
            continue;
        }

        INFO("Wallpaper set for %s: %s (mode=%s)", out->name, img_path, mode);
    }
}

void output_manager_destroy_all(ZpOutputManager *mgr) {
    ZpOutput *out, *tmp;
    wl_list_for_each_safe(out, tmp, &mgr->outputs, link) {
        if (out->wallpaper) wallpaper_destroy(out->wallpaper);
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
```

---

### Task 8: Main Module (with Z_LOG_IMPLEMENTATION)

**Files:**
- Create: `src/main.c`

- [ ] **Step 1: Write `src/main.c`**

```c
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <unistd.h>
#include <poll.h>
#include <errno.h>
#include <sys/inotify.h>
#include <limits.h>

// Z_LOG_IMPLEMENTATION in exactly one translation unit
#define Z_LOG_IMPLEMENTATION
#include "z-log.h"

#include "wayland.h"
#include "config.h"
#include "output.h"

static ZpWayland g_wl;
static ZpOutputManager g_output_mgr;
static ZpConfig g_config;
static int g_inotify_fd = -1;
static bool g_needs_reload = false;
static char *g_watch_path = NULL;

static void handle_signal(int sig) {
    (void)sig;
    g_wl.running = false;
}

static void setup_signals(void) {
    struct sigaction sa = {0};
    sa.sa_handler = handle_signal;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
}

static int setup_inotify(const char *path) {
    int fd = inotify_init1(IN_NONBLOCK);
    if (fd < 0) return -1;

    if (inotify_add_watch(fd, path, IN_CLOSE_WRITE | IN_MOVED_TO) < 0) {
        close(fd);
        return -1;
    }
    return fd;
}

static void handle_inotify(void) {
    char buf[4096]
        __attribute__((aligned(__alignof__(struct inotify_event))));
    if (read(g_inotify_fd, buf, sizeof(buf)) > 0) {
        g_needs_reload = true;
    }
}

static void reload_wallpapers(void) {
    INFO("Reloading wallpapers...");
    output_manager_destroy_all(&g_output_mgr);
    output_manager_init(&g_output_mgr);
    output_manager_apply_config(&g_output_mgr, &g_wl, &g_config);
    g_needs_reload = false;
}

int main(int argc, char **argv) {
    Z_LOG_INIT();

    int ret = config_parse(&g_config, argc, argv);
    if (ret < 0) { Z_LOG_EXIT(); return 1; }
    if (ret == 1) { Z_LOG_EXIT(); return 0; }
    config_print(&g_config);

    // Bridge wayland output globals → output manager
    g_wl.output_mgr_data = &g_output_mgr;
    g_wl.output_global_add = output_manager_global_add;
    g_wl.output_global_remove = output_manager_global_remove;

    if (wayland_init(&g_wl) < 0) {
        ERROR("Cannot connect to Wayland compositor");
        config_free(&g_config);
        Z_LOG_EXIT();
        return 1;
    }

    setup_signals();
    output_manager_init(&g_output_mgr);
    reload_wallpapers();

    // Setup inotify on first wallpaper image
    for (int i = 0; i < g_config.output_count; i++) {
        if (g_config.outputs[i].image_path) {
            g_watch_path = strdup(g_config.outputs[i].image_path);
            g_inotify_fd = setup_inotify(g_watch_path);
            if (g_inotify_fd < 0)
                WARN("Cannot watch file: %s", g_watch_path);
            break;
        }
    }

    // Event loop: proper poll() + wl_display_prepare_read pattern
    while (g_wl.running) {
        struct pollfd fds[2];
        int nfds = 0;

        // Prepare wayland display for reading
        while (wl_display_prepare_read(g_wl.display) < 0) {
            wl_display_dispatch_pending(g_wl.display);
        }
        wl_display_flush(g_wl.display);

        int wl_fd = wl_display_get_fd(g_wl.display);
        fds[nfds].fd = wl_fd;
        fds[nfds].events = POLLIN;
        nfds++;

        if (g_inotify_fd >= 0) {
            fds[nfds].fd = g_inotify_fd;
            fds[nfds].events = POLLIN;
            nfds++;
        }

        if (poll(fds, nfds, -1) < 0) {
            if (errno == EINTR) {
                wl_display_cancel_read(g_wl.display);
                continue;
            }
            wl_display_cancel_read(g_wl.display);
            break;
        }

        wl_display_read_events(g_wl.display);
        wl_display_dispatch_pending(g_wl.display);

        if (g_inotify_fd >= 0 && (fds[1].revents & POLLIN))
            handle_inotify();

        if (g_needs_reload) reload_wallpapers();
    }

    output_manager_destroy(&g_output_mgr);
    wayland_destroy(&g_wl);
    config_free(&g_config);
    free(g_watch_path);
    if (g_inotify_fd >= 0) close(g_inotify_fd);

    Z_LOG_EXIT();
    return 0;
}
```

---

### Task 9: Integration and Compile Test

**Files:** none (verification only)

- [ ] **Step 1: Build**

Run:
```bash
cd /home/paxseeker/Project/C/z-paper && meson setup build && ninja -C build
```

Expected: compiles without errors

- [ ] **Step 2: Verify binary exists**

Run:
```bash
ls -la build/src/zpaper
```

Expected: binary exists and is executable

- [ ] **Step 3: Verify help output**

Run:
```bash
./build/src/zpaper --help
```

Expected: prints help with all options
