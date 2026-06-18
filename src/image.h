#ifndef ZPAPER_IMAGE_H
#define ZPAPER_IMAGE_H

typedef struct ZpImage {
    unsigned char *data;
    int width;
    int height;
} ZpImage;

ZpImage *image_load(const char *path);
void     image_free(ZpImage *img);

#endif
