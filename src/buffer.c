#define _POSIX_C_SOURCE 200809L
#include "buffer.h"
#include "z-log.h"

#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

static int create_shm_file(size_t size) {
    char name[] = "/tmp/zpaper-shm-XXXXXX";
    int fd = mkstemp(name);
    if (fd < 0) return -1;
    unlink(name);
    if (ftruncate(fd, (off_t)size) < 0) { close(fd); return -1; }
    return fd;
}

struct wl_buffer *buffer_create(struct wl_shm *shm, ZpImage *img) {
    int stride = img->width * 4;
    size_t size = (size_t)stride * img->height;

    int fd = create_shm_file(size);
    if (fd < 0) {
        ERROR("Cannot create shm file: %s", strerror(errno));
        return NULL;
    }

    unsigned char *data = mmap(NULL, size, PROT_READ | PROT_WRITE,
                               MAP_SHARED, fd, 0);
    if (data == MAP_FAILED) {
        ERROR("mmap failed: %s", strerror(errno));
        close(fd);
        return NULL;
    }

    // stb_image loads as RGBA; WL_SHM_FORMAT_ARGB8888 on LE expects BGRA
    for (int y = 0; y < img->height; y++) {
        for (int x = 0; x < img->width; x++) {
            int si = (y * img->width + x) * 4;
            unsigned char r = img->data[si + 0];
            unsigned char g = img->data[si + 1];
            unsigned char b = img->data[si + 2];
            unsigned char a = img->data[si + 3];
            data[si + 0] = b;
            data[si + 1] = g;
            data[si + 2] = r;
            data[si + 3] = a;
        }
    }

    munmap(data, size);

    // Note: do NOT close fd here. wl_shm_create_pool dups the fd internally,
    // so it must remain valid for the duration of the call.
    struct wl_shm_pool *pool = wl_shm_create_pool(shm, fd, (int32_t)size);
    close(fd);
    if (!pool) return NULL;

    struct wl_buffer *buffer = wl_shm_pool_create_buffer(pool, 0,
        img->width, img->height, stride,
        WL_SHM_FORMAT_ARGB8888);
    wl_shm_pool_destroy(pool);

    return buffer;
}

void buffer_destroy(struct wl_buffer *buffer) {
    if (buffer) wl_buffer_destroy(buffer);
}
