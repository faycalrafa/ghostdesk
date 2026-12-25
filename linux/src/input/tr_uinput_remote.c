#include "tr_uinput_remote.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/uinput.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#define UINPUT_PATH "/dev/uinput"
#define KEY_LAST_USED 248
#define NOTCH 120

static const uint16_t k_buttons[3] = {BTN_LEFT, BTN_MIDDLE, BTN_RIGHT};

struct tr_uinput_remote {
    int fd;
    bool keys[KEY_LAST_USED + 1];
    bool buttons[3];
    int rest_x, rest_y; /* wheel that has not made a whole notch yet */
};

static int open_uinput(void) {
    return open(UINPUT_PATH, O_WRONLY | O_NONBLOCK | O_CLOEXEC);
}

const char *tr_uinput_remote_unavailable_reason(void) {
    int fd = open_uinput();
    if (fd >= 0) {
        close(fd);
        return NULL;
    }
    if (errno == ENOENT || errno == ENODEV) return "missing";
    if (errno == EACCES || errno == EPERM) return "permission";
    return NULL;
}

static bool setup(int fd) {
    static const int rel[] = {REL_X, REL_Y, REL_WHEEL, REL_HWHEEL, REL_WHEEL_HI_RES, REL_HWHEEL_HI_RES};
    if (ioctl(fd, UI_SET_EVBIT, EV_KEY) != 0 || ioctl(fd, UI_SET_EVBIT, EV_REL) != 0) return false;
    for (int k = 1; k <= KEY_LAST_USED; ++k) {
        if (ioctl(fd, UI_SET_KEYBIT, k) != 0) return false;
    }
    for (size_t i = 0; i < 3; ++i) {
        if (ioctl(fd, UI_SET_KEYBIT, k_buttons[i]) != 0) return false;
    }
    for (size_t i = 0; i < sizeof(rel) / sizeof(rel[0]); ++i) {
        if (ioctl(fd, UI_SET_RELBIT, rel[i]) != 0) return false;
    }
    struct uinput_setup s;
    memset(&s, 0, sizeof(s));
    s.id.bustype = BUS_VIRTUAL;
    s.id.version = 1;
    snprintf(s.name, sizeof(s.name), "%s", "GhostDesk Remote");
    return ioctl(fd, UI_DEV_SETUP, &s) == 0 && ioctl(fd, UI_DEV_CREATE) == 0;
}

tr_uinput_remote_t *tr_uinput_remote_create(void) {
    tr_uinput_remote_t *d = calloc(1, sizeof(*d));
    if (!d) return NULL;
    d->fd = open_uinput();
    if (d->fd >= 0 && setup(d->fd)) return d;
    if (d->fd >= 0) close(d->fd);
    free(d);
    return NULL;
}

static void put(const tr_uinput_remote_t *d, uint16_t type, uint16_t code, int32_t value) {
    struct input_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = type;
    ev.code = code;
    ev.value = value;
    if (write(d->fd, &ev, sizeof(ev)) != (ssize_t)sizeof(ev)) return; /* nothing to retry with */
}

static void report(const tr_uinput_remote_t *d) { put(d, EV_SYN, SYN_REPORT, 0); }

void tr_uinput_remote_key(tr_uinput_remote_t *d, uint32_t code, bool down) {
    if (!d || code == 0 || code > KEY_LAST_USED || d->keys[code] == down) return;
    d->keys[code] = down;
    put(d, EV_KEY, (uint16_t)code, down);
    report(d);
}

void tr_uinput_remote_move(tr_uinput_remote_t *d, int dx, int dy) {
    if (!d || (!dx && !dy)) return;
    if (dx) put(d, EV_REL, REL_X, dx);
    if (dy) put(d, EV_REL, REL_Y, dy);
    report(d);
}

void tr_uinput_remote_button(tr_uinput_remote_t *d, int i, bool down) {
    if (!d || i < 0 || i > 2 || d->buttons[i] == down) return;
    d->buttons[i] = down;
    put(d, EV_KEY, k_buttons[i], down);
    report(d);
}

/* The fine value, and a notch for who reads only whole ones. */
static void turn(const tr_uinput_remote_t *d, uint16_t fine, uint16_t whole, int v, int *rest) {
    if (!v) return;
    put(d, EV_REL, fine, v);
    *rest += v;
    if (*rest / NOTCH) {
        put(d, EV_REL, whole, *rest / NOTCH);
        *rest %= NOTCH;
    }
}

void tr_uinput_remote_wheel(tr_uinput_remote_t *d, int dx, int dy) {
    if (!d || (!dx && !dy)) return;
    turn(d, REL_WHEEL_HI_RES, REL_WHEEL, -dy, &d->rest_y); /* evdev counts up as positive */
    turn(d, REL_HWHEEL_HI_RES, REL_HWHEEL, dx, &d->rest_x);
    report(d);
}

void tr_uinput_remote_release_all(tr_uinput_remote_t *d) {
    if (!d) return;
    for (uint32_t k = 1; k <= KEY_LAST_USED; ++k) tr_uinput_remote_key(d, k, false);
    for (int i = 0; i < 3; ++i) tr_uinput_remote_button(d, i, false);
}

void tr_uinput_remote_destroy(tr_uinput_remote_t *d) {
    if (!d) return;
    tr_uinput_remote_release_all(d);
    ioctl(d->fd, UI_DEV_DESTROY);
    close(d->fd);
    free(d);
}
