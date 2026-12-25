#include "services/gd_vcam.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef GD_VCAM_TEST_HOOKS
#include <fcntl.h>
#include <linux/videodev2.h>
#include <sys/ioctl.h>
#include <unistd.h>
#ifdef GHOSTDESK_HAS_PIPEWIRE
#include <pipewire/pipewire.h>
#include <spa/param/video/format-utils.h>
#endif
#endif

struct gd_vcam {
    int width, height, fps;
    char name[192];
#ifndef GD_VCAM_TEST_HOOKS
    int fd; /* the loopback device, or -1 */
#ifdef GHOSTDESK_HAS_PIPEWIRE
    struct pw_thread_loop *loop;
    struct pw_context *context;
    struct pw_core *core;
    struct pw_stream *stream;
    struct spa_hook hook;
    uint8_t *latest; /* with the loop locked */
    size_t latest_len;
#endif
#endif
};

bool gd_vcam_size_ok(int width, int height) {
    return (width == 1280 && height == 720) || (width == 640 && height == 480);
}

bool gd_vcam_jpeg_ok(const uint8_t *p, size_t len, int width, int height) {
    if (!p || len < 4 || len > GD_VCAM_JPEG_MAX || p[0] != 0xff || p[1] != 0xd8 || p[len - 2] != 0xff
        || p[len - 1] != 0xd9) {
        return false;
    }
    for (size_t i = 2; i + 4 <= len;) {
        if (p[i] != 0xff) return false;
        const uint8_t marker = p[i + 1];
        if (marker == 0xff) { /* fill */
            ++i;
            continue;
        }
        if (marker == 0xda || marker == 0xd9) return false; /* the picture before its size */
        const size_t segment = (size_t)p[i + 2] << 8 | p[i + 3];
        if (segment < 2 || segment > len - i - 2) return false;
        if (marker >= 0xc0 && marker <= 0xcf && marker != 0xc4 && marker != 0xc8 && marker != 0xcc) {
            return segment >= 7 && (p[i + 5] << 8 | p[i + 6]) == height && (p[i + 7] << 8 | p[i + 8]) == width;
        }
        i += 2 + segment;
    }
    return false;
}

#ifndef GD_VCAM_TEST_HOOKS

/* The first v4l2loopback device nobody writes to. */
static int loopback_open(int width, int height, int fps) {
    for (int i = 0; i < 64; ++i) {
        char path[32];
        snprintf(path, sizeof(path), "/dev/video%d", i);
        const int fd = open(path, O_WRONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) continue;
        struct v4l2_capability cap = {0};
        if (ioctl(fd, VIDIOC_QUERYCAP, &cap) == 0 && strcmp((const char *)cap.driver, "v4l2 loopback") == 0
            && (cap.device_caps & V4L2_CAP_VIDEO_OUTPUT)) {
            struct v4l2_format f = {.type = V4L2_BUF_TYPE_VIDEO_OUTPUT};
            f.fmt.pix.width = (uint32_t)width;
            f.fmt.pix.height = (uint32_t)height;
            f.fmt.pix.pixelformat = V4L2_PIX_FMT_MJPEG;
            f.fmt.pix.field = V4L2_FIELD_NONE;
            f.fmt.pix.sizeimage = GD_VCAM_JPEG_MAX;
            f.fmt.pix.colorspace = V4L2_COLORSPACE_JPEG;
            if (ioctl(fd, VIDIOC_S_FMT, &f) == 0 && f.fmt.pix.pixelformat == V4L2_PIX_FMT_MJPEG) {
                struct v4l2_streamparm parm = {.type = V4L2_BUF_TYPE_VIDEO_OUTPUT};
                parm.parm.output.timeperframe.numerator = 1;
                parm.parm.output.timeperframe.denominator = (uint32_t)fps;
                (void)ioctl(fd, VIDIOC_S_PARM, &parm);
                return fd;
            }
        }
        close(fd);
    }
    return -1;
}

#ifdef GHOSTDESK_HAS_PIPEWIRE

static void on_process(void *user) {
    gd_vcam_t *v = user;
    struct pw_buffer *b = pw_stream_dequeue_buffer(v->stream);
    if (!b) return;
    struct spa_data *d = b->buffer->n_datas ? &b->buffer->datas[0] : NULL;
    if (d && d->data && d->chunk) {
        const size_t n = v->latest_len <= d->maxsize ? v->latest_len : 0;
        memcpy(d->data, v->latest, n);
        d->chunk->offset = 0;
        d->chunk->stride = 0;
        d->chunk->size = (uint32_t)n;
    }
    pw_stream_queue_buffer(v->stream, b);
}

/* The format is settled: says how large the buffers must be. */
static void on_param(void *user, uint32_t id, const struct spa_pod *param) {
    gd_vcam_t *v = user;
    if (!param || id != SPA_PARAM_Format) return;
    uint8_t pod[512];
    struct spa_pod_builder builder = SPA_POD_BUILDER_INIT(pod, sizeof(pod));
    const struct spa_pod *params[1] = {spa_pod_builder_add_object(&builder,
        SPA_TYPE_OBJECT_ParamBuffers, SPA_PARAM_Buffers,
        SPA_PARAM_BUFFERS_buffers, SPA_POD_CHOICE_RANGE_Int(4, 2, 8),
        SPA_PARAM_BUFFERS_blocks, SPA_POD_Int(1),
        SPA_PARAM_BUFFERS_size, SPA_POD_Int((int)GD_VCAM_JPEG_MAX),
        SPA_PARAM_BUFFERS_stride, SPA_POD_Int(0))};
    pw_stream_update_params(v->stream, params, 1);
}

static const struct pw_stream_events k_events = {
    PW_VERSION_STREAM_EVENTS,
    .param_changed = on_param,
    .process = on_process,
};

static void camera_close(gd_vcam_t *v) {
    if (v->loop) pw_thread_loop_stop(v->loop);
    if (v->stream) pw_stream_destroy(v->stream);
    if (v->core) pw_core_disconnect(v->core);
    if (v->context) pw_context_destroy(v->context);
    if (v->loop) pw_thread_loop_destroy(v->loop);
    free(v->latest);
    v->loop = NULL;
    v->context = NULL;
    v->core = NULL;
    v->stream = NULL;
    v->latest = NULL;
}

static bool camera_open(gd_vcam_t *v) {
    pw_init(NULL, NULL);
    v->latest = malloc(GD_VCAM_JPEG_MAX);
    v->loop = pw_thread_loop_new("gd-camera", NULL);
    v->context = v->loop ? pw_context_new(pw_thread_loop_get_loop(v->loop), NULL, 0) : NULL;
    v->core = v->context ? pw_context_connect(v->context, NULL, 0) : NULL;
    struct pw_properties *props = v->core && v->latest
        ? pw_properties_new(PW_KEY_MEDIA_CLASS, "Video/Source", PW_KEY_MEDIA_TYPE, "Video",
                            PW_KEY_MEDIA_ROLE, "Camera", PW_KEY_APP_NAME, "GhostDesk", PW_KEY_NODE_NAME, v->name,
                            PW_KEY_NODE_DESCRIPTION, v->name, PW_KEY_MEDIA_NAME, v->name, NULL)
        : NULL;
    v->stream = props ? pw_stream_new(v->core, "ghostdesk-camera", props) : NULL; /* takes props */
    if (!v->stream) return false;
    pw_stream_add_listener(v->stream, &v->hook, &k_events, v);
    uint8_t pod[512];
    struct spa_pod_builder builder = SPA_POD_BUILDER_INIT(pod, sizeof(pod));
    const struct spa_pod *params[1] = {spa_pod_builder_add_object(&builder,
        SPA_TYPE_OBJECT_Format, SPA_PARAM_EnumFormat,
        SPA_FORMAT_mediaType, SPA_POD_Id(SPA_MEDIA_TYPE_video),
        SPA_FORMAT_mediaSubtype, SPA_POD_Id(SPA_MEDIA_SUBTYPE_mjpg),
        SPA_FORMAT_VIDEO_size, SPA_POD_Rectangle(&SPA_RECTANGLE((uint32_t)v->width, (uint32_t)v->height)),
        SPA_FORMAT_VIDEO_framerate, SPA_POD_Fraction(&SPA_FRACTION((uint32_t)v->fps, 1)))};
    return pw_stream_connect(v->stream, PW_DIRECTION_OUTPUT, PW_ID_ANY,
                             (enum pw_stream_flags)(PW_STREAM_FLAG_DRIVER | PW_STREAM_FLAG_MAP_BUFFERS),
                             params, 1) >= 0
        && pw_thread_loop_start(v->loop) == 0;
}

#endif
#endif

gd_vcam_t *gd_vcam_open(const char *label, int width, int height, int fps) {
    if (!gd_vcam_size_ok(width, height)) return NULL;
    gd_vcam_t *v = calloc(1, sizeof(*v));
    if (!v) return NULL;
    v->width = width;
    v->height = height;
    v->fps = fps < 1 || fps > 30 ? 30 : fps;
    snprintf(v->name, sizeof(v->name), "GhostDesk: %s", label ? label : "camera");
    for (char *p = v->name; *p; p++)
        if ((unsigned char)*p < 0x20) *p = ' ';
#ifndef GD_VCAM_TEST_HOOKS
    v->fd = loopback_open(width, height, v->fps);
    bool camera = false;
#ifdef GHOSTDESK_HAS_PIPEWIRE
    camera = camera_open(v);
    if (!camera) camera_close(v);
#endif
    if (!camera && v->fd < 0) {
        free(v);
        return NULL;
    }
#endif
    return v;
}

bool gd_vcam_write(gd_vcam_t *v, const uint8_t *jpeg, size_t len) {
    if (!v || !gd_vcam_jpeg_ok(jpeg, len, v->width, v->height)) return false;
#ifdef GD_VCAM_TEST_HOOKS
    gd_vcam_test_frame(v->name, v->width, v->height, jpeg, len);
#else
    if (v->fd >= 0 && write(v->fd, jpeg, len) < 0) { /* nobody takes it: this picture is lost */ }
#ifdef GHOSTDESK_HAS_PIPEWIRE
    if (v->stream) {
        pw_thread_loop_lock(v->loop);
        memcpy(v->latest, jpeg, len);
        v->latest_len = len;
        if (pw_stream_get_state(v->stream, NULL) == PW_STREAM_STATE_STREAMING) pw_stream_trigger_process(v->stream);
        pw_thread_loop_unlock(v->loop);
    }
#endif
#endif
    return true;
}

void gd_vcam_close(gd_vcam_t *v) {
    if (!v) return;
#ifndef GD_VCAM_TEST_HOOKS
#ifdef GHOSTDESK_HAS_PIPEWIRE
    camera_close(v);
#endif
    if (v->fd >= 0) close(v->fd);
#endif
    free(v);
}
