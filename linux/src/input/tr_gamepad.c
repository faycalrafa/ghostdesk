#include "tr_gamepad.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/uinput.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

#define GD_UINPUT_PATH     "/dev/uinput"
#define GD_MAX_PADS        4
#define GD_MAX_EVENTS      32
#define GD_STATE_MSG_LEN   17
#define GD_BUTTON_COUNT    11
#define GD_BIT_UP          11
#define GD_BIT_DOWN        12
#define GD_BIT_LEFT        13
#define GD_BIT_RIGHT       14
#define GD_STALE_MS        1000u

struct gd_gamepad {
    int fd;
    gd_gamepad_type_t type;
    pthread_t thread;
    pthread_mutex_t mu;
    pthread_cond_t cond;
    gd_gamepad_state_t state;
    uint64_t updated_ms;
    bool stop;
};

static atomic_int s_pad_count;

static const gd_gamepad_state_t k_neutral;

static const uint16_t k_xbox_keys[GD_BUTTON_COUNT] = {
    BTN_SOUTH, BTN_EAST, BTN_X, BTN_Y, BTN_TL, BTN_TR,
    BTN_SELECT, BTN_START, BTN_MODE, BTN_THUMBL, BTN_THUMBR
};

static const uint16_t k_ps_keys[GD_BUTTON_COUNT] = {
    BTN_SOUTH, BTN_EAST, BTN_WEST, BTN_NORTH, BTN_TL, BTN_TR,
    BTN_SELECT, BTN_START, BTN_MODE, BTN_THUMBL, BTN_THUMBR
};

static uint16_t get_le16(const uint8_t *p) {
    return (uint16_t)((uint16_t)p[0] | (uint16_t)((uint16_t)p[1] << 8));
}

bool gd_gamepad_decode(const uint8_t *data, size_t len, uint32_t *seq,
                       gd_gamepad_state_t *out) {
    if (!data || !seq || !out || len != GD_STATE_MSG_LEN || data[0] != 0x21u) {
        return false;
    }
    *seq = (uint32_t)get_le16(data + 1) | ((uint32_t)get_le16(data + 3) << 16);
    out->buttons = (uint16_t)(get_le16(data + 5) & 0x7FFFu);
    out->lx = (int16_t)get_le16(data + 7);
    out->ly = (int16_t)get_le16(data + 9);
    out->rx = (int16_t)get_le16(data + 11);
    out->ry = (int16_t)get_le16(data + 13);
    out->lt = data[15];
    out->rt = data[16];
    return true;
}

bool gd_gamepad_seq_newer(uint32_t seq, uint32_t last) {
    return last == 0 || (int32_t)(seq - last) > 0;
}

static void push_event(struct input_event *ev, size_t *n, uint16_t type,
                       uint16_t code, int32_t value) {
    memset(&ev[*n], 0, sizeof(ev[*n]));
    ev[*n].type = type;
    ev[*n].code = code;
    ev[*n].value = value;
    (*n)++;
}

static void push_changed(struct input_event *ev, size_t *n, uint16_t type,
                         uint16_t code, int32_t prev, int32_t next) {
    if (prev != next) push_event(ev, n, type, code, next);
}

static int32_t bit(uint16_t buttons, int index) {
    return (buttons >> index) & 1;
}

static int32_t stick_value(gd_gamepad_type_t type, int16_t v) {
    return type == GD_GAMEPAD_PLAYSTATION ? ((int32_t)v + 32768) >> 8 : v;
}

size_t gd_gamepad_events(gd_gamepad_type_t type, const gd_gamepad_state_t *prev,
                         const gd_gamepad_state_t *next,
                         struct input_event *out, size_t cap) {
    if (!prev || !next || !out) return 0;
    struct input_event ev[GD_MAX_EVENTS];
    size_t n = 0;
    bool ps = type == GD_GAMEPAD_PLAYSTATION;
    const uint16_t *keys = ps ? k_ps_keys : k_xbox_keys;
    uint16_t a = prev->buttons;
    uint16_t b = next->buttons;

    for (int i = 0; i < GD_BUTTON_COUNT; ++i) {
        push_changed(ev, &n, EV_KEY, keys[i], bit(a, i), bit(b, i));
    }
    push_changed(ev, &n, EV_ABS, ABS_X, stick_value(type, prev->lx), stick_value(type, next->lx));
    push_changed(ev, &n, EV_ABS, ABS_Y, stick_value(type, prev->ly), stick_value(type, next->ly));
    push_changed(ev, &n, EV_ABS, ABS_RX, stick_value(type, prev->rx), stick_value(type, next->rx));
    push_changed(ev, &n, EV_ABS, ABS_RY, stick_value(type, prev->ry), stick_value(type, next->ry));
    push_changed(ev, &n, EV_ABS, ABS_Z, prev->lt, next->lt);
    push_changed(ev, &n, EV_ABS, ABS_RZ, prev->rt, next->rt);
    if (ps) {
        push_changed(ev, &n, EV_KEY, BTN_TL2, prev->lt != 0, next->lt != 0);
        push_changed(ev, &n, EV_KEY, BTN_TR2, prev->rt != 0, next->rt != 0);
    }
    push_changed(ev, &n, EV_ABS, ABS_HAT0X,
                 bit(a, GD_BIT_RIGHT) - bit(a, GD_BIT_LEFT),
                 bit(b, GD_BIT_RIGHT) - bit(b, GD_BIT_LEFT));
    push_changed(ev, &n, EV_ABS, ABS_HAT0Y,
                 bit(a, GD_BIT_DOWN) - bit(a, GD_BIT_UP),
                 bit(b, GD_BIT_DOWN) - bit(b, GD_BIT_UP));

    if (n == 0) return 0;
    push_event(ev, &n, EV_SYN, SYN_REPORT, 0);
    if (n > cap) return 0;
    memcpy(out, ev, n * sizeof(ev[0]));
    return n;
}

static uint64_t monotonic_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}

static bool is_neutral(const gd_gamepad_state_t *s) {
    return s->buttons == 0 && s->lx == 0 && s->ly == 0 && s->rx == 0 &&
           s->ry == 0 && s->lt == 0 && s->rt == 0;
}

/* Caller holds pad->mu, or the pad thread has been joined. */
static void emit_locked(gd_gamepad_t *pad, const gd_gamepad_state_t *next) {
    struct input_event ev[GD_MAX_EVENTS];
    size_t n = gd_gamepad_events(pad->type, &pad->state, next, ev, GD_MAX_EVENTS);
    if (n > 0) {
        ssize_t want = (ssize_t)(n * sizeof(ev[0]));
        if (write(pad->fd, ev, (size_t)want) != want) return;
    }
    pad->state = *next;
}

/* Releases everything when a held state stops being refreshed. It takes only
 * pad->mu, so destroy can join it while the session holds its own lock. */
static void *pad_thread(void *arg) {
    gd_gamepad_t *pad = (gd_gamepad_t *)arg;
    pthread_mutex_lock(&pad->mu);
    while (!pad->stop) {
        if (is_neutral(&pad->state)) {
            pthread_cond_wait(&pad->cond, &pad->mu);
            continue;
        }
        uint64_t due = pad->updated_ms + GD_STALE_MS;
        if (monotonic_ms() >= due) {
            emit_locked(pad, &k_neutral);
            pad->updated_ms = monotonic_ms(); /* retry later if the write failed */
            continue;
        }
        struct timespec ts = {
            .tv_sec = (time_t)(due / 1000u),
            .tv_nsec = (long)(due % 1000u) * 1000000L
        };
        pthread_cond_timedwait(&pad->cond, &pad->mu, &ts);
    }
    pthread_mutex_unlock(&pad->mu);
    return NULL;
}

static bool setup_axis(int fd, uint16_t code, int32_t min, int32_t max,
                       int32_t value, int32_t fuzz, int32_t flat) {
    struct uinput_abs_setup abs;
    memset(&abs, 0, sizeof(abs));
    abs.code = code;
    abs.absinfo.minimum = min;
    abs.absinfo.maximum = max;
    abs.absinfo.value = value;
    abs.absinfo.fuzz = fuzz;
    abs.absinfo.flat = flat;
    return ioctl(fd, UI_SET_ABSBIT, code) == 0 && ioctl(fd, UI_ABS_SETUP, &abs) == 0;
}

static bool setup_device(int fd, gd_gamepad_type_t type) {
    bool ps = type == GD_GAMEPAD_PLAYSTATION;
    const uint16_t *keys = ps ? k_ps_keys : k_xbox_keys;
    if (ioctl(fd, UI_SET_EVBIT, EV_KEY) != 0 || ioctl(fd, UI_SET_EVBIT, EV_ABS) != 0) {
        return false;
    }
    for (int i = 0; i < GD_BUTTON_COUNT; ++i) {
        if (ioctl(fd, UI_SET_KEYBIT, keys[i]) != 0) return false;
    }
    if (ps && (ioctl(fd, UI_SET_KEYBIT, BTN_TL2) != 0 ||
               ioctl(fd, UI_SET_KEYBIT, BTN_TR2) != 0)) {
        return false;
    }

    static const uint16_t k_sticks[] = { ABS_X, ABS_Y, ABS_RX, ABS_RY };
    for (size_t i = 0; i < sizeof(k_sticks) / sizeof(k_sticks[0]); ++i) {
        bool ok = ps ? setup_axis(fd, k_sticks[i], 0, 255, 128, 0, 0)
                     : setup_axis(fd, k_sticks[i], -32768, 32767, 0, 16, 128);
        if (!ok) return false;
    }
    if (!setup_axis(fd, ABS_Z, 0, 255, 0, 0, 0) ||
        !setup_axis(fd, ABS_RZ, 0, 255, 0, 0, 0) ||
        !setup_axis(fd, ABS_HAT0X, -1, 1, 0, 0, 0) ||
        !setup_axis(fd, ABS_HAT0Y, -1, 1, 0, 0, 0)) {
        return false;
    }

    struct uinput_setup setup;
    memset(&setup, 0, sizeof(setup));
    setup.id.bustype = BUS_USB;
    setup.id.vendor = ps ? 0x054c : 0x045e;
    setup.id.product = ps ? 0x09cc : 0x028e;
    setup.id.version = ps ? 0x8111 : 0x0110;
    snprintf(setup.name, sizeof(setup.name), "%s",
             ps ? "Sony Interactive Entertainment Wireless Controller"
                : "Microsoft X-Box 360 pad");
    return ioctl(fd, UI_DEV_SETUP, &setup) == 0 && ioctl(fd, UI_DEV_CREATE) == 0;
}

static int open_uinput(void) {
    return open(GD_UINPUT_PATH, O_WRONLY | O_NONBLOCK | O_CLOEXEC);
}

static bool start_thread(gd_gamepad_t *pad) {
    pthread_condattr_t attr;
    if (pthread_condattr_init(&attr) != 0) return false;
    bool ok = pthread_condattr_setclock(&attr, CLOCK_MONOTONIC) == 0 &&
              pthread_cond_init(&pad->cond, &attr) == 0;
    pthread_condattr_destroy(&attr);
    if (!ok) return false;
    pthread_mutex_init(&pad->mu, NULL);
    if (pthread_create(&pad->thread, NULL, pad_thread, pad) == 0) return true;
    pthread_mutex_destroy(&pad->mu);
    pthread_cond_destroy(&pad->cond);
    return false;
}

gd_gamepad_t *gd_gamepad_create(gd_gamepad_type_t type) {
    if (type != GD_GAMEPAD_XBOX && type != GD_GAMEPAD_PLAYSTATION) return NULL;
    if (atomic_fetch_add(&s_pad_count, 1) >= GD_MAX_PADS) {
        atomic_fetch_sub(&s_pad_count, 1);
        return NULL;
    }
    gd_gamepad_t *pad = (gd_gamepad_t *)calloc(1, sizeof(*pad));
    if (pad) {
        pad->type = type;
        pad->fd = open_uinput();
        if (pad->fd >= 0) {
            if (setup_device(pad->fd, type)) {
                if (start_thread(pad)) return pad;
                ioctl(pad->fd, UI_DEV_DESTROY);
            }
            close(pad->fd);
        }
        free(pad);
    }
    atomic_fetch_sub(&s_pad_count, 1);
    return NULL;
}

void gd_gamepad_update(gd_gamepad_t *pad, const gd_gamepad_state_t *state) {
    if (!pad || !state) return;
    pthread_mutex_lock(&pad->mu);
    emit_locked(pad, state);
    pad->updated_ms = monotonic_ms();
    pthread_cond_signal(&pad->cond);
    pthread_mutex_unlock(&pad->mu);
}

void gd_gamepad_destroy(gd_gamepad_t *pad) {
    if (!pad) return;
    pthread_mutex_lock(&pad->mu);
    emit_locked(pad, &k_neutral);
    pad->stop = true;
    pthread_cond_signal(&pad->cond);
    pthread_mutex_unlock(&pad->mu);
    pthread_join(pad->thread, NULL);
    ioctl(pad->fd, UI_DEV_DESTROY);
    close(pad->fd);
    pthread_cond_destroy(&pad->cond);
    pthread_mutex_destroy(&pad->mu);
    free(pad);
    atomic_fetch_sub(&s_pad_count, 1);
}

const char *gd_gamepad_unavailable_reason(void) {
    int fd = open_uinput();
    if (fd >= 0) {
        close(fd);
        return NULL;
    }
    if (errno == ENOENT || errno == ENODEV) return "missing";
    if (errno == EACCES || errno == EPERM) return "permission";
    return NULL;
}
