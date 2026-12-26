#define GD_PNG_ABI
#include "util/gd_png.h"

#include "tr_capture.h"

#undef NDEBUG
#include <assert.h>
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The picture of a screen as a PNG, read again with the same library. */

#define W 3u
#define H 2u
#define STRIDE 16u /* one pixel of filling */

static const uint8_t WANT[H][W][3] = {{{255, 0, 0}, {0, 255, 0}, {0, 0, 255}}, {{1, 2, 3}, {200, 100, 50}, {255, 255, 255}}};
static pfn_png_begin_read g_begin;
static pfn_png_finish_read g_finish;
static pfn_png_image_free g_free;

static void round_trip(uint32_t format, bool blue_first, uint8_t alpha, bool y_invert) {
    uint8_t pixels[H * STRIDE], back[H][W][3] = {{{0}}};
    memset(pixels, 0xee, sizeof(pixels));
    for (size_t y = 0; y < H; ++y) {
        for (size_t x = 0; x < W; ++x) {
            const uint8_t *c = WANT[y_invert ? H - 1 - y : y][x];
            uint8_t *p = pixels + y * STRIDE + 4 * x;
            p[0] = c[blue_first ? 2 : 0], p[1] = c[1], p[2] = c[blue_first ? 0 : 2], p[3] = alpha;
        }
    }
    uint8_t *png = NULL;
    size_t len = 0;
    assert(gd_png_encode(pixels, W, H, STRIDE, format, y_invert, &png, &len) && png && len > 33);
    assert(memcmp(png, "\x89PNG\r\n\x1a\n\0\0\0\rIHDR\0\0\0\3\0\0\0\2\x08\x02", 26) == 0); /* 8 bit, no alpha */
    gd_png_image_t image = {.version = GD_PNG_IMAGE_VERSION};
    assert(g_begin(&image, png, len) && image.width == W && image.height == H);
    image.format = GD_PNG_FORMAT_RGB;
    assert(g_finish(&image, NULL, back, W * 3, NULL) && memcmp(back, WANT, sizeof(back)) == 0);
    g_free(&image);
    free(png);
}

static void refused(uint32_t width, uint32_t height, uint32_t stride, uint32_t format) {
    static uint8_t pixels[64];
    uint8_t *png = pixels;
    size_t len = 1;
    assert(!gd_png_encode(pixels, width, height, stride, format, false, &png, &len) && !png && len == 0);
}

/* Noise does not get smaller: more than 32 MiB is no picture. */
static void too_large(void) {
    const uint32_t side = 3600;
    uint8_t *pixels = malloc((size_t)side * side * 4), *png = NULL;
    size_t len = 0;
    assert(pixels);
    uint32_t x = 1;
    for (size_t i = 0; i < (size_t)side * side * 4; ++i) {
        x ^= x << 13, x ^= x >> 17, x ^= x << 5;
        pixels[i] = (uint8_t)x;
    }
    assert(!gd_png_encode(pixels, side, side, side * 4, TR_DRM_FORMAT_XRGB8888, false, &png, &len) && !png);
    /* One that just takes more room than its pixels. */
    assert(gd_png_encode(pixels, 1000, 1000, 4000, TR_DRM_FORMAT_XRGB8888, false, &png, &len) && len > 3000000);
    free(png);
    free(pixels);
}

int main(void) {
    void *so = dlopen(GD_PNG_SONAME, RTLD_LAZY | RTLD_LOCAL);
    if (!so) {
        puts("test_png: skipped, no " GD_PNG_SONAME);
        return 77;
    }
    g_begin = (pfn_png_begin_read)dlsym(so, "png_image_begin_read_from_memory");
    g_finish = (pfn_png_finish_read)dlsym(so, "png_image_finish_read");
    g_free = (pfn_png_image_free)dlsym(so, "png_image_free");
    assert(g_begin && g_finish && g_free);
    for (int y_invert = 0; y_invert < 2; ++y_invert) {
        round_trip(TR_DRM_FORMAT_XRGB8888, true, 0, y_invert);
        round_trip(TR_DRM_FORMAT_ARGB8888, true, 7, y_invert);
        round_trip(TR_DRM_FORMAT_XBGR8888, false, 0, y_invert);
        round_trip(TR_DRM_FORMAT_ABGR8888, false, 7, y_invert);
    }
    refused(W, H, STRIDE, TR_DRM_FORMAT_NV12);
    refused(W, H, STRIDE, TR_DRM_FORMAT_RGBA8888);
    refused(0, H, STRIDE, TR_DRM_FORMAT_XRGB8888);
    refused(W, 0, STRIDE, TR_DRM_FORMAT_XRGB8888);
    refused(W, H, W * 4 - 1, TR_DRM_FORMAT_XRGB8888);
    refused(16385, 1, 16385 * 4, TR_DRM_FORMAT_XRGB8888);
    refused(1, 16385, 4, TR_DRM_FORMAT_XRGB8888);
    too_large();
    puts("test_png: ok");
    return 0;
}
