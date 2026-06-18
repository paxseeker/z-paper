#ifndef ZPAPER_BUFFER_H
#define ZPAPER_BUFFER_H

#include <wayland-client.h>
#include "image.h"

struct wl_buffer *buffer_create(struct wl_shm *shm, ZpImage *img);
void              buffer_destroy(struct wl_buffer *buffer);

#endif
