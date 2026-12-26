#define GD_PNG_ABI
#include "gd_png.h"

#include "tr_capture.h"

#include <dlfcn.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

static pthread_once_t g_once = PTHREAD_ONCE_INIT;
static pfn_png_write_to_memory g_write;
static pfn_png_image_free g_free;

/* Stays loaded for the life of the process. */
static void load(void) {
    void *so = dlopen(GD_PNG_SONAME, RTLD_LAZY | RTLD_LOCAL);
    if (!so) return;
    g_free = (pfn_png_image_free)dlsym(so, "png_image_free");
    g_write = (pfn_png_write_to_memory)dlsym(so, "png_image_write_to_memory");
    if (!g_free) g_write = NULL;
}

bool gd_png_encode(const uint8_t *pixels, uint32_t width, uint32_t height, uint32_t stride,
                   uint32_t drm_format, bool y_invert, uint8_t **out, size_t *len) {
    if (!out || !len) return false;
    *out = NULL;
    *len = 0;
    if (!pixels || width == 0 || height == 0 || width > GD_PNG_SIDE_MAX || height > GD_PNG_SIDE_MAX ||
        stride < width * 4u) {
        return false;
    }
    size_t red; /* where it is in the four bytes of a pixel */
    if (drm_format == TR_DRM_FORMAT_XRGB8888 || drm_format == TR_DRM_FORMAT_ARGB8888) red = 2;
    else if (drm_format == TR_DRM_FORMAT_XBGR8888 || drm_format == TR_DRM_FORMAT_ABGR8888) red = 0;
    else return false;
    (void)pthread_once(&g_once, load);
    if (!g_write) return false;

    const size_t row = (size_t)width * 3, raw = row * height;
    /* The most a PNG of this size takes, with room for its headers: deflate adds 5 bytes to 16 KiB. */
    size_t cap = raw + height + (raw + height) / 1024 + 4096;
    if (cap > GD_PNG_BYTES_MAX) cap = GD_PNG_BYTES_MAX;
    uint8_t *rgb = malloc(raw), *png = malloc(cap);
    bool ok = rgb && png;
    for (uint32_t y = 0; ok && y < height; ++y) {
        const uint8_t *from = pixels + (size_t)stride * (y_invert ? height - 1 - y : y);
        uint8_t *to = rgb + row * y;
        for (uint32_t x = 0; x < width; ++x, from += 4, to += 3) {
            to[0] = from[red];
            to[1] = from[1];
            to[2] = from[2 - red];
        }
    }
    size_t size = cap;
    if (ok) {
        gd_png_image_t image = {.version = GD_PNG_IMAGE_VERSION, .width = width, .height = height,
                                .format = GD_PNG_FORMAT_RGB};
        /* Fails when the result does not fit. */
        ok = g_write(&image, png, &size, 0, rgb, (int32_t)row, NULL) != 0 && size > 0 && size <= cap;
        g_free(&image);
    }
    if (rgb) explicit_bzero(rgb, raw);
    free(rgb);
    if (!ok) {
        if (png) explicit_bzero(png, cap);
        free(png);
        return false;
    }
    *out = png;
    *len = size;
    return true;
}
