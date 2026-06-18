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
