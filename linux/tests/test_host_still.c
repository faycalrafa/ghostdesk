#include "capture/tr_portal_session.h"
#include "host/tr_host_internal.h"
#include "host/tr_host_still.h"
#include "session/tr_kde_power.h"
#include "session/tr_session_lock.h"
#include "tr_capture.h"
#include "util/gd_png.h"

#undef NDEBUG
#include <assert.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* When a picture may be taken. The capture, the desktop's permission and the lock are faked: no
 * screen is read and no window can open. */

static bool g_locked, g_portal, g_token, g_session, g_no_display, g_virtual, g_bad_frame, g_start_fails;
static atomic_bool g_silent;
static gd_dpms_state_t g_power;
static atomic_int g_created, g_live, g_acquired, g_held;
static char g_any;

struct tr_capture {
    tr_frame_cb fn;
    void *user;
    pthread_t thread;
    bool no_dmabuf, cursor, started;
};

bool gd_session_is_locked(void) { return g_locked; }
gd_dpms_state_t gd_power_get_screen_state(void) { return g_power; }
tr_capture_backend_t tr_capture_detect_backend(void) { return g_portal ? TR_CAPTURE_BACKEND_PORTAL : TR_CAPTURE_BACKEND_WLR; }
bool tr_portal_virtual_is_id(const char *id) { return strcmp(id, "VIRTUAL-1") == 0; }
bool tr_portal_token_load(char *out, size_t cap) { return snprintf(out, cap, "%s", g_token ? "token" : "") > 0; }
tr_portal_session_t *tr_portal_phys_acquire(bool cursor) {
    assert(cursor && g_token); /* as viewers open it, and never without a saved permission */
    ++g_acquired;
    if (!g_session) return NULL;
    ++g_held;
    return (tr_portal_session_t *)(void *)&g_any;
}
void tr_portal_session_unref(tr_portal_session_t *s) { assert(s), --g_held; }

int tr_capture_list_displays(tr_display_t *out, int max) {
    assert(max >= 2);
    if (g_no_display) return 0;
    out[0] = (tr_display_t){.id = "LEFT", .primary = false};
    out[1] = (tr_display_t){.id = "MAIN", .primary = true};
    if (g_virtual) snprintf(out[1].id, sizeof(out[1].id), "VIRTUAL-1");
    return 2;
}
tr_capture_t *tr_capture_create(const char *id, int fps, tr_frame_cb fn, void *user) {
    assert(strcmp(id, g_virtual ? "VIRTUAL-1" : "MAIN") == 0 && fps == 30);
    tr_capture_t *c = calloc(1, sizeof(*c));
    assert(c);
    c->fn = fn, c->user = user, c->cursor = true;
    ++g_live;
    ++g_created;
    return c;
}
void tr_capture_disable_dmabuf(tr_capture_t *c) { c->no_dmabuf = true; }
void tr_capture_set_show_cursor(tr_capture_t *c, bool show) { c->cursor = show; }
static void *frames(void *arg) {
    tr_capture_t *c = arg;
    static const uint8_t px[2 * 2 * 4] = {3, 2, 1, 0, 3, 2, 1, 0, 3, 2, 1, 0, 3, 2, 1, 0};
    tr_frame_t f = {.width = 2, .height = 2, .stride = 8, .drm_format = TR_DRM_FORMAT_XRGB8888, .is_dmabuf = true};
    c->fn(&f, c->user); /* one without pixels is passed over */
    f.is_dmabuf = false, f.shm_data = px, f.shm_size = g_bad_frame ? 15 : 16;
    c->fn(&f, c->user);
    c->fn(&f, c->user);
    return NULL;
}
int tr_capture_start(tr_capture_t *c) {
    assert(c->no_dmabuf && !c->cursor);
    if (g_start_fails) return -1;
    if (!atomic_load(&g_silent)) c->started = pthread_create(&c->thread, NULL, frames, c) == 0;
    return 0;
}
void tr_capture_stop(tr_capture_t *c) {
    if (c->started) pthread_join(c->thread, NULL);
    c->started = false;
}
void tr_capture_destroy(tr_capture_t *c) { tr_capture_stop(c), free(c), --g_live; }

bool gd_png_encode(const uint8_t *px, uint32_t w, uint32_t h, uint32_t stride, uint32_t format, bool y_invert,
                   uint8_t **out, size_t *len) {
    assert(px[0] == 3 && w == 2 && h == 2 && stride == 8 && format == TR_DRM_FORMAT_XRGB8888 && !y_invert);
    assert(g_live == 0 && g_held == 0); /* the capture is over by then */
    *out = (uint8_t *)strdup("png");
    *len = 3;
    return *out != NULL;
}

static tr_host_t *g_host;

static void gives(const char *want, int captures) {
    uint8_t *png = (uint8_t *)&g_any;
    size_t len = 9;
    uint32_t w = 9, h = 9;
    const int before = g_created;
    const char *why = tr_host_still(g_host, &png, &len, &w, &h);
    assert(want ? why && strcmp(why, want) == 0 && !png && !len && !w && !h : !why && png && len == 3 && w == 2 && h == 2);
    assert(g_created == before + captures && g_live == 0 && g_held == 0);
    free(png);
}

static void put(const char *leaf, const char *text) {
    char path[256];
    snprintf(path, sizeof(path), "%s/%s", GD_STILL_DRM_DIR, leaf);
    FILE *f = fopen(path, "w");
    assert(f && fputs(text, f) >= 0 && fclose(f) == 0);
}

static void *silent_main(void *arg) {
    (void)arg;
    gives("unavailable", 1);
    return NULL;
}

int main(void) {
    alarm(60);
    g_host = calloc(1, sizeof(*g_host));
    assert(g_host);
    pthread_mutex_init(&g_host->mu, NULL);
    (void)mkdir(GD_STILL_DRM_DIR, 0700);
    (void)mkdir(GD_STILL_DRM_DIR "/card1", 0700);
    (void)mkdir(GD_STILL_DRM_DIR "/card1-eDP-1", 0700);
    (void)mkdir(GD_STILL_DRM_DIR "/card1-DP-1", 0700);
    put("card1-DP-1/status", "disconnected\n"), put("card1-DP-1/dpms", "On\n");
    put("card1-eDP-1/status", "connected\n"), put("card1-eDP-1/dpms", "On\n");
    gives(NULL, 1);

    g_locked = true;
    gives("unavailable", 0);
    g_locked = false;
    put("card1-eDP-1/dpms", "Off\n");
    gives("unavailable", 0); /* and the screen is not woken for it */
    put("card1-eDP-1/dpms", "On\n");
    g_power = GD_DPMS_OFF; /* what GhostDesk did last is older than what the kernel says */
    gives(NULL, 1);
    put("card1-eDP-1/status", "disconnected\n");
    gives("unavailable", 0);
    g_power = GD_DPMS_UNKNOWN;
    gives(NULL, 1);
    g_no_display = true;
    gives("unavailable", 0);
    g_no_display = false;

    g_portal = true;
    gives("permission", 0);
    assert(g_acquired == 0); /* the desktop was not asked */
    g_token = true;
    gives("permission", 0);
    g_session = true;
    gives(NULL, 1);
    assert(g_acquired == 2);
    g_virtual = true, g_token = false;
    gives(NULL, 1);
    g_virtual = g_portal = false;

    g_start_fails = true;
    gives("unavailable", 1);
    g_start_fails = false;
    g_bad_frame = true;
    gives("unavailable", 1);
    g_bad_frame = false;

    /* One at a time, and a host that stops does not wait for a frame. */
    atomic_store(&g_silent, true);
    const int before = g_created;
    pthread_t t;
    assert(pthread_create(&t, NULL, silent_main, NULL) == 0);
    while (g_created == before) usleep(1000);
    uint8_t *png;
    size_t len;
    uint32_t w, h;
    assert(strcmp(tr_host_still(g_host, &png, &len, &w, &h), "full") == 0 && !png);
    pthread_mutex_lock(&g_host->mu);
    g_host->stopping = true;
    pthread_mutex_unlock(&g_host->mu);
    pthread_join(t, NULL);
    free(g_host);
    puts("test_host_still: ok");
    return 0;
}
