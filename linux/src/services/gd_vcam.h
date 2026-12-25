#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* A virtual webcam fed with JPEG pictures: a PipeWire camera "GhostDesk: <label>" and, when one
 * is free, a v4l2loopback device. One thread at a time. */

#define GD_VCAM_JPEG_MAX (1u << 20)

typedef struct gd_vcam gd_vcam_t;

/* 1280x720 or 640x480. */
bool gd_vcam_size_ok(int width, int height);
/* A whole JPEG of at most GD_VCAM_JPEG_MAX bytes whose frame header says this size. */
bool gd_vcam_jpeg_ok(const uint8_t *jpeg, size_t len, int width, int height);

/* `fps` is brought into 1 to 30. NULL for another size, or when neither output can be made. */
gd_vcam_t *gd_vcam_open(const char *label, int width, int height, int fps);
/* False when the picture is dropped. */
bool gd_vcam_write(gd_vcam_t *v, const uint8_t *jpeg, size_t len);
void gd_vcam_close(gd_vcam_t *v);

#ifdef GD_VCAM_TEST_HOOKS
/* Given by the test, which takes the place of both outputs: nothing is opened. */
void gd_vcam_test_frame(const char *label, int width, int height, const uint8_t *jpeg, size_t len);
#endif
