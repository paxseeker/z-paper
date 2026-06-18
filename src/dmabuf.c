#define _POSIX_C_SOURCE 200809L
#include "dmabuf.h"
#include "z-log.h"

#include <errno.h>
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
                            const unsigned char *pixels,
                            uint32_t *out_stride)
{
    struct drm_mode_create_dumb create = {0};
    create.width = width;
    create.height = height;
    create.bpp = 32;

    int ret = drmIoctl(fd, DRM_IOCTL_MODE_CREATE_DUMB, &create);
    if (ret < 0) { ERROR("CREATE_DUMB failed: %s", strerror(errno)); return -1; }

    uint32_t handle = create.handle;
    uint32_t stride = create.pitch;
    uint64_t size = create.size;
    struct drm_mode_destroy_dumb destroy = {0};

    struct drm_mode_map_dumb map = {0};
    map.handle = handle;
    ret = drmIoctl(fd, DRM_IOCTL_MODE_MAP_DUMB, &map);
    if (ret < 0) {
        destroy.handle = handle;
        drmIoctl(fd, DRM_IOCTL_MODE_DESTROY_DUMB, &destroy);
        ERROR("MAP_DUMB failed: %s", strerror(errno));
        return -1;
    }

    unsigned char *map_addr = mmap(NULL, size, PROT_READ | PROT_WRITE,
                                   MAP_SHARED, fd, map.offset);
    if (map_addr == MAP_FAILED) {
        destroy.handle = handle;
        drmIoctl(fd, DRM_IOCTL_MODE_DESTROY_DUMB, &destroy);
        ERROR("mmap failed: %s", strerror(errno));
        return -1;
    }

    for (int y = 0; y < height; y++) {
        memcpy(map_addr + y * stride,
               pixels + y * width * 4,
               width * 4);
    }

    munmap(map_addr, size);

    struct drm_prime_handle prime = {0};
    prime.handle = handle;
    prime.fd = -1;
    ret = drmIoctl(fd, DRM_IOCTL_PRIME_HANDLE_TO_FD, &prime);
    if (ret < 0) {
        destroy.handle = handle;
        drmIoctl(fd, DRM_IOCTL_MODE_DESTROY_DUMB, &destroy);
        ERROR("PRIME_HANDLE_TO_FD failed: %s", strerror(errno));
        return -1;
    }

    // Clean up dumb buffer (we only need the dmabuf fd now)
    destroy.handle = handle;
    drmIoctl(fd, DRM_IOCTL_MODE_DESTROY_DUMB, &destroy);

    if (out_stride) *out_stride = stride;
    return prime.fd;
}

static int open_drm_node(void) {
    const char *nodes[] = {
        "/dev/dri/card0", "/dev/dri/card1", "/dev/dri/card2",
        "/dev/dri/renderD129", "/dev/dri/renderD128",
        "/dev/dri/renderD130", "/dev/dri/renderD131",
        "/dev/dri/renderD132", "/dev/dri/renderD133",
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
    int drm_fd = open_drm_node();
    if (drm_fd < 0) {
        ERROR("Cannot open DRM render node");
        return NULL;
    }

    uint32_t stride;
    int dmabuf_fd = dumb_buffer_fill(drm_fd, img->width, img->height,
                                     img->data, &stride);
    if (dmabuf_fd < 0) {
        ERROR("Failed to create dumb buffer / export dmabuf");
        close(drm_fd);
        return NULL;
    }

    // Create params object
    struct zwp_linux_buffer_params_v1 *params =
        zwp_linux_dmabuf_v1_create_params(dmabuf);
    if (!params) {
        ERROR("Failed to create dmabuf params");
        close(dmabuf_fd);
        close(drm_fd);
        return NULL;
    }

    zwp_linux_buffer_params_v1_add(params,
        dmabuf_fd,
        0, // plane_idx
        0, // offset
        stride, // stride
        0, 0  // modifier (linear)
    );

    struct wl_buffer *buffer = zwp_linux_buffer_params_v1_create_immed(
        params, img->width, img->height,
        DRM_FORMAT_ABGR8888, 0);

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
