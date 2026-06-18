#ifndef ZPAPER_DMABUF_H
#define ZPAPER_DMABUF_H

#include <wayland-client.h>
#include "image.h"

struct zwp_linux_dmabuf_v1;

struct wl_buffer *dmabuf_create_buffer(struct zwp_linux_dmabuf_v1 *dmabuf,
                                       ZpImage *img);
void              dmabuf_destroy_buffer(struct wl_buffer *buffer);

#endif
