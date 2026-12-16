// jpeg.c - the tiles of the picture arrive as JPEGs: decoded by stb_image (vendor/stb, public domain), JPEG only.
#include <stdint.h>
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#define STBI_NO_STDIO
#define STBI_NO_LINEAR
#define STBI_NO_HDR
#define STBI_MAX_DIMENSIONS 1024
#if defined(__clang__)
#pragma clang diagnostic ignored "-Wunused-function"
#endif
#include "vendor/stb/stb_image.h"
#include "link.h"

uint8_t *fs_jpeg(const uint8_t *data, int n, int *w, int *h) {
    int comp;
    return stbi_load_from_memory(data, n, w, h, &comp, 4);
}
void fs_jpeg_free(uint8_t *pixels) { stbi_image_free(pixels); }
