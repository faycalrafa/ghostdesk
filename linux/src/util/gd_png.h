#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* One picture of the screen as a PNG, made by libpng16.so.16, which is loaded when first needed. */

#define GD_PNG_SIDE_MAX 16384u
#define GD_PNG_BYTES_MAX (32u << 20)

/* `pixels` has 4 bytes each, in the DRM formats XRGB, ARGB, XBGR or ABGR 8888; alpha is ignored.
 * `y_invert`: the last row comes first. `out` is freed by the caller. False for another format, a
 * size or result above the limits, or without the library. */
bool gd_png_encode(const uint8_t *pixels, uint32_t width, uint32_t height, uint32_t stride,
                   uint32_t drm_format, bool y_invert, uint8_t **out, size_t *len);

#ifdef GD_PNG_ABI
/* libpng 1.6 minimal ABI declarations, for gd_png.c and its test. */

#define GD_PNG_SONAME "libpng16.so.16"
#define GD_PNG_IMAGE_VERSION 1u
#define GD_PNG_FORMAT_RGB 2u

typedef struct {
    void *opaque;
    uint32_t version, width, height, format, flags, colormap_entries, warning_or_error;
    char message[64];
} gd_png_image_t;

typedef int (*pfn_png_write_to_memory)(gd_png_image_t *image, void *memory, size_t *memory_bytes,
                                       int convert_to_8_bit, const void *buffer, int32_t row_stride,
                                       const void *colormap);
typedef int (*pfn_png_begin_read)(gd_png_image_t *image, const void *memory, size_t size);
typedef int (*pfn_png_finish_read)(gd_png_image_t *image, const void *background, void *buffer,
                                   int32_t row_stride, void *colormap);
typedef void (*pfn_png_image_free)(gd_png_image_t *image);
#endif
