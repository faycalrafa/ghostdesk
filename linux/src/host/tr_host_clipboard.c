#include "tr_host_internal.h"

#include "ext-data-control-v1-client-protocol.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <wayland-client.h>

#define TR_CLIP_OFFER_MAX_MIMES  64
#define TR_CLIP_MIME_CAP         128
#define TR_CLIP_RECV_TIMEOUT_MS  1500
#define TR_CLIP_MAX_BYTES        (16u * 1024u * 1024u)
#define TR_CLIP_INLINE_MAX_BYTES 61440u /* 60 KiB */
#define TR_CLIP_MAX_SYNC_FILES   32

typedef struct {
    struct ext_data_control_offer_v1 *offer;
    char mimes[TR_CLIP_OFFER_MAX_MIMES][TR_CLIP_MIME_CAP];
    size_t mime_count;
} clip_offer_t;

typedef struct {
    tr_host_t *host;
    struct wl_display *dpy;
    struct wl_registry *registry;
    struct wl_seat *seat;
    struct ext_data_control_manager_v1 *mgr;
    struct ext_data_control_device_v1 *dev;
    clip_offer_t *active_offer;
    bool finished;
} clip_mon_t;

static uint64_t fnv1a_hash(const uint8_t *data, size_t len) {
    uint64_t h = 14695981039346656037ULL;
    for (size_t i = 0; i < len; ++i) {
        h ^= (uint64_t)data[i];
        h *= 1099511628211ULL;
    }
    return h;
}

static bool offer_has_mime(const clip_offer_t *o, const char *target) {
    if (!o || !target) return false;
    for (size_t i = 0; i < o->mime_count; ++i) {
        if (strcmp(o->mimes[i], target) == 0) return true;
    }
    return false;
}

static void offer_destroy(clip_offer_t *o) {
    if (!o) return;
    if (o->offer) ext_data_control_offer_v1_destroy(o->offer);
    free(o);
}

static void append_le16(uint8_t *dst, uint16_t v) {
    dst[0] = (uint8_t)(v & 0xffu);
    dst[1] = (uint8_t)((v >> 8) & 0xffu);
}

static void append_le32(uint8_t *dst, uint32_t v) {
    dst[0] = (uint8_t)(v & 0xffu);
    dst[1] = (uint8_t)((v >> 8) & 0xffu);
    dst[2] = (uint8_t)((v >> 16) & 0xffu);
    dst[3] = (uint8_t)((v >> 24) & 0xffu);
}

static void append_le64(uint8_t *dst, uint64_t v) {
    append_le32(dst, (uint32_t)(v & 0xffffffffu));
    append_le32(dst + 4, (uint32_t)(v >> 32));
}

static bool has_connected_session(tr_host_t *host) {
    bool any = false;
    pthread_mutex_lock(&host->mu);
    for (int i = 0; i < TR_MAX_SESSIONS; ++i) {
        if (host->sessions[i] && atomic_load(&host->sessions[i]->connected) && host->sessions[i]->rtc) {
            any = true;
            break;
        }
    }
    pthread_mutex_unlock(&host->mu);
    return any;
}

static void broadcast_binary(tr_host_t *host, const uint8_t *frame, size_t len) {
    if (!host || !frame || len == 0) return;
    pthread_mutex_lock(&host->mu);
    for (int i = 0; i < TR_MAX_SESSIONS; ++i) {
        tr_session_t *s = host->sessions[i];
        if (s && atomic_load(&s->connected) && !atomic_load(&s->tearing_down) && s->rtc) {
            (void)tailrtc_send_datachannel_binary(s->rtc, frame, len);
        }
    }
    pthread_mutex_unlock(&host->mu);
}

void tr_host_clipboard_note_write(tr_host_t *host, const uint8_t *data, size_t len) {
    if (!host) return;
    uint64_t h = (data && len > 0) ? fnv1a_hash(data, len) : 0ULL;
    uint64_t now = tr_host_now_ms();
    pthread_mutex_lock(&host->clip_mu);
    host->clip_last_write_hash = h;
    host->clip_last_write_len = len;
    host->clip_last_write_ms = now;
    host->clip_last_sent_kind = 0;
    host->clip_last_sent_hash = h;
    host->clip_last_sent_len = len;
    pthread_mutex_unlock(&host->clip_mu);
}

static bool is_recent_echo(tr_host_t *host, uint64_t hash, size_t len, uint64_t now) {
    pthread_mutex_lock(&host->clip_mu);
    bool echo = (host->clip_last_write_ms > 0 &&
                 now >= host->clip_last_write_ms &&
                 (now - host->clip_last_write_ms) <= 2000ULL &&
                 host->clip_last_write_hash == hash &&
                 host->clip_last_write_len == len);
    pthread_mutex_unlock(&host->clip_mu);
    return echo;
}

static bool update_last_sent_if_changed(tr_host_t *host, int kind, uint64_t hash, size_t len) {
    pthread_mutex_lock(&host->clip_mu);
    bool same = (host->clip_last_sent_kind == kind &&
                 host->clip_last_sent_hash == hash &&
                 host->clip_last_sent_len == len);
    if (!same) {
        host->clip_last_sent_kind = kind;
        host->clip_last_sent_hash = hash;
        host->clip_last_sent_len = len;
    }
    pthread_mutex_unlock(&host->clip_mu);
    return !same;
}

static bool read_offer_bytes(clip_mon_t *mon, clip_offer_t *o, const char *mime,
                             uint8_t **data_out, size_t *len_out) {
    *data_out = NULL;
    *len_out = 0;
    int pfd[2];
    if (pipe2(pfd, O_CLOEXEC) != 0) return false;
    ext_data_control_offer_v1_receive(o->offer, mime, pfd[1]);
    (void)wl_display_flush(mon->dpy);
    close(pfd[1]);

    int fl = fcntl(pfd[0], F_GETFL, 0);
    if (fl >= 0) (void)fcntl(pfd[0], F_SETFL, fl | O_NONBLOCK);

    size_t cap = 4096, len = 0;
    uint8_t *buf = (uint8_t *)malloc(cap);
    if (!buf) {
        close(pfd[0]);
        return false;
    }
    uint64_t deadline = tr_host_now_ms() + TR_CLIP_RECV_TIMEOUT_MS;
    bool ok = false;
    for (;;) {
        uint64_t now = tr_host_now_ms();
        if (now >= deadline || atomic_load(&mon->host->clip_stop)) break;
        struct pollfd f = { .fd = pfd[0], .events = POLLIN, .revents = 0 };
        int pr = poll(&f, 1, (int)(deadline - now));
        if (pr < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (pr == 0) break;
        if (len + 4096 >= cap) {
            if (cap >= TR_CLIP_MAX_BYTES) break;
            size_t ncap = cap * 2;
            if (ncap > TR_CLIP_MAX_BYTES + 1) ncap = TR_CLIP_MAX_BYTES + 1;
            uint8_t *nb = (uint8_t *)realloc(buf, ncap);
            if (!nb) break;
            buf = nb;
            cap = ncap;
        }
        ssize_t n = read(pfd[0], buf + len, cap - 1 - len);
        if (n > 0) {
            len += (size_t)n;
        } else if (n == 0) {
            ok = true;
            break;
        } else if (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) {
            break;
        }
    }
    close(pfd[0]);
    if (!ok || len == 0) {
        free(buf);
        return false;
    }
    buf[len] = '\0';
    *data_out = buf;
    *len_out = len;
    return true;
}

static void handle_uri_list_bytes(tr_host_t *host, uint8_t *data, size_t len, uint64_t now) {
    uint64_t hash = fnv1a_hash(data, len);
    if (is_recent_echo(host, hash, len, now) || !update_last_sent_if_changed(host, 3, hash, len)) {
        return;
    }
    typedef struct {
        char token[36];
        char name[256];
        uint64_t size;
    } clip_file_entry_t;

    clip_file_entry_t entries[TR_CLIP_MAX_SYNC_FILES];
    size_t count = 0;
    char *p = (char *)data;
    while (*p && count < TR_CLIP_MAX_SYNC_FILES) {
        char *nl = strchr(p, '\n');
        if (nl) *nl = '\0';
        size_t l = strlen(p);
        while (l > 0 && (p[l - 1] == '\r' || p[l - 1] == ' ')) p[--l] = '\0';
        if (strncmp(p, "file://", 7) == 0) {
            char decoded[PATH_MAX];
            if (tailhttp_percent_decode(p + 7, decoded, sizeof(decoded)) && decoded[0] == '/') {
                clip_file_entry_t *e = &entries[count];
                if (tr_transfer_register_download_file(host->transfer, decoded,
                                                       e->token, sizeof(e->token),
                                                       e->name, sizeof(e->name),
                                                       &e->size) == 0) {
                    count++;
                }
            }
        }
        if (!nl) break;
        p = nl + 1;
    }
    if (count == 0) return;

    size_t frame_len = 3;
    for (size_t i = 0; i < count; ++i) {
        frame_len += 8 + 2 + strlen(entries[i].token) + 2 + strlen(entries[i].name);
    }
    uint8_t *frame = (uint8_t *)malloc(frame_len);
    if (!frame) return;
    frame[0] = 0x13u; /* BIN_CLIPBOARD_FILE */
    append_le16(frame + 1, (uint16_t)count);
    size_t off = 3;
    for (size_t i = 0; i < count; ++i) {
        size_t tlen = strlen(entries[i].token);
        size_t nlen = strlen(entries[i].name);
        append_le64(frame + off, entries[i].size); off += 8;
        append_le16(frame + off, (uint16_t)tlen); off += 2;
        memcpy(frame + off, entries[i].token, tlen); off += tlen;
        append_le16(frame + off, (uint16_t)nlen); off += 2;
        memcpy(frame + off, entries[i].name, nlen); off += nlen;
    }
    broadcast_binary(host, frame, off);
    free(frame);
}

static void handle_text_bytes(tr_host_t *host, const uint8_t *data, size_t len, uint64_t now) {
    uint64_t hash = fnv1a_hash(data, len);
    if (is_recent_echo(host, hash, len, now) || !update_last_sent_if_changed(host, 1, hash, len)) {
        return;
    }
    if (len <= TR_CLIP_INLINE_MAX_BYTES) {
        uint8_t *frame = (uint8_t *)malloc(6 + len);
        if (frame) {
            frame[0] = 0x12u; /* BIN_CLIPBOARD_TEXT */
            frame[1] = 0u;
            append_le32(frame + 2, (uint32_t)len);
            memcpy(frame + 6, data, len);
            broadcast_binary(host, frame, 6 + len);
            free(frame);
        }
    } else {
        uint8_t frame[6] = { 0x12u, 1u, 0u, 0u, 0u, 0u };
        broadcast_binary(host, frame, sizeof(frame));
    }
}

static void process_selection_offer(clip_mon_t *mon, clip_offer_t *o) {
    if (!o || o->mime_count == 0 || !has_connected_session(mon->host)) return;
    if (offer_has_mime(o, "x-kde-passwordManagerHint")) return;

    uint64_t now = tr_host_now_ms();
    bool has_uri = offer_has_mime(o, "text/uri-list");
    bool has_img = offer_has_mime(o, "image/png") ||
                   offer_has_mime(o, "image/jpeg") ||
                   offer_has_mime(o, "image/webp");
    const char *text_mime = NULL;
    if (offer_has_mime(o, "text/plain;charset=utf-8")) text_mime = "text/plain;charset=utf-8";
    else if (offer_has_mime(o, "text/plain")) text_mime = "text/plain";
    else if (offer_has_mime(o, "UTF8_STRING")) text_mime = "UTF8_STRING";

    if (has_uri) {
        uint8_t *data = NULL;
        size_t len = 0;
        if (read_offer_bytes(mon, o, "text/uri-list", &data, &len)) {
            handle_uri_list_bytes(mon->host, data, len, now);
            free(data);
        }
    } else if (has_img && !text_mime) {
        uint64_t thash = fnv1a_hash((const uint8_t *)o->mimes[0], strlen(o->mimes[0]));
        if (update_last_sent_if_changed(mon->host, 2, thash, o->mime_count)) {
            const uint8_t rich[1] = { 0x15u }; /* BIN_CLIPBOARD_RICH */
            broadcast_binary(mon->host, rich, sizeof(rich));
        }
    } else if (text_mime) {
        uint8_t *data = NULL;
        size_t len = 0;
        if (read_offer_bytes(mon, o, text_mime, &data, &len)) {
            handle_text_bytes(mon->host, data, len, now);
            free(data);
        }
    }
}

static void on_offer_mime(void *data, struct ext_data_control_offer_v1 *offer, const char *mime) {
    (void)offer;
    clip_offer_t *co = (clip_offer_t *)data;
    if (!co || !mime || !mime[0] || co->mime_count >= TR_CLIP_OFFER_MAX_MIMES) return;
    snprintf(co->mimes[co->mime_count++], TR_CLIP_MIME_CAP, "%s", mime);
}

static const struct ext_data_control_offer_v1_listener g_offer_listener = {
    .offer = on_offer_mime,
};

static void on_dev_data_offer(void *data, struct ext_data_control_device_v1 *dev,
                              struct ext_data_control_offer_v1 *id) {
    (void)data;
    (void)dev;
    if (!id) return;
    clip_offer_t *co = (clip_offer_t *)calloc(1, sizeof(*co));
    if (!co) return;
    co->offer = id;
    ext_data_control_offer_v1_add_listener(id, &g_offer_listener, co);
}

static void on_dev_selection(void *data, struct ext_data_control_device_v1 *dev,
                             struct ext_data_control_offer_v1 *id) {
    (void)dev;
    clip_mon_t *mon = (clip_mon_t *)data;
    if (mon->active_offer) {
        offer_destroy(mon->active_offer);
        mon->active_offer = NULL;
    }
    if (!id) return;
    clip_offer_t *co = (clip_offer_t *)ext_data_control_offer_v1_get_user_data(id);
    if (!co) {
        ext_data_control_offer_v1_destroy(id);
        return;
    }
    mon->active_offer = co;
    process_selection_offer(mon, co);
}

static void on_dev_primary_selection(void *data, struct ext_data_control_device_v1 *dev,
                                     struct ext_data_control_offer_v1 *id) {
    (void)data;
    (void)dev;
    if (!id) return;
    clip_offer_t *co = (clip_offer_t *)ext_data_control_offer_v1_get_user_data(id);
    if (co) offer_destroy(co);
    else ext_data_control_offer_v1_destroy(id);
}

static void on_dev_finished(void *data, struct ext_data_control_device_v1 *dev) {
    (void)dev;
    clip_mon_t *mon = (clip_mon_t *)data;
    mon->finished = true;
}

static const struct ext_data_control_device_v1_listener g_dev_listener = {
    .data_offer        = on_dev_data_offer,
    .selection         = on_dev_selection,
    .finished          = on_dev_finished,
    .primary_selection = on_dev_primary_selection,
};

static void on_reg_global(void *data, struct wl_registry *reg, uint32_t name,
                          const char *iface, uint32_t version) {
    (void)version;
    clip_mon_t *mon = (clip_mon_t *)data;
    if (!mon->seat && strcmp(iface, wl_seat_interface.name) == 0) {
        mon->seat = (struct wl_seat *)wl_registry_bind(reg, name, &wl_seat_interface, 1);
    } else if (!mon->mgr && strcmp(iface, ext_data_control_manager_v1_interface.name) == 0) {
        mon->mgr = (struct ext_data_control_manager_v1 *)wl_registry_bind(
            reg, name, &ext_data_control_manager_v1_interface, 1);
    }
}

static void on_reg_global_remove(void *data, struct wl_registry *reg, uint32_t name) {
    (void)data; (void)reg; (void)name;
}

static const struct wl_registry_listener g_reg_listener = {
    .global        = on_reg_global,
    .global_remove = on_reg_global_remove,
};

static void *clipboard_monitor_main(void *arg) {
    tr_host_t *host = (tr_host_t *)arg;
    clip_mon_t mon;
    memset(&mon, 0, sizeof(mon));
    mon.host = host;

    mon.dpy = wl_display_connect(NULL);
    if (!mon.dpy) return NULL;
    mon.registry = wl_display_get_registry(mon.dpy);
    wl_registry_add_listener(mon.registry, &g_reg_listener, &mon);
    (void)wl_display_roundtrip(mon.dpy);

    /* Never fall back to polling wl-paste (it creates popups and dismisses menus). */
    if (!mon.seat || !mon.mgr) {
        goto cleanup;
    }

    mon.dev = ext_data_control_manager_v1_get_data_device(mon.mgr, mon.seat);
    if (!mon.dev) goto cleanup;
    ext_data_control_device_v1_add_listener(mon.dev, &g_dev_listener, &mon);
    (void)wl_display_roundtrip(mon.dpy);

    int wl_fd = wl_display_get_fd(mon.dpy);
    while (!atomic_load(&host->clip_stop) && !mon.finished) {
        while (wl_display_prepare_read(mon.dpy) != 0) {
            if (wl_display_dispatch_pending(mon.dpy) < 0) goto cleanup;
        }
        if (wl_display_flush(mon.dpy) < 0 && errno != EAGAIN) {
            wl_display_cancel_read(mon.dpy);
            break;
        }
        struct pollfd pfd = { .fd = wl_fd, .events = POLLIN, .revents = 0 };
        int pr = poll(&pfd, 1, 200);
        if (pr > 0 && (pfd.revents & POLLIN)) {
            if (wl_display_read_events(mon.dpy) < 0) break;
            if (wl_display_dispatch_pending(mon.dpy) < 0) break;
        } else {
            wl_display_cancel_read(mon.dpy);
            if (pr < 0 && errno != EINTR) break;
        }
    }

cleanup:
    if (mon.active_offer) offer_destroy(mon.active_offer);
    if (mon.dev) ext_data_control_device_v1_destroy(mon.dev);
    if (mon.mgr) ext_data_control_manager_v1_destroy(mon.mgr);
    if (mon.seat) wl_seat_destroy(mon.seat);
    if (mon.registry) wl_registry_destroy(mon.registry);
    if (mon.dpy) wl_display_disconnect(mon.dpy);
    return NULL;
}

void tr_host_clipboard_start(tr_host_t *host) {
    if (!host || host->clip_started) return;
    atomic_store(&host->clip_stop, false);
    if (pthread_create(&host->clip_thread, NULL, clipboard_monitor_main, host) == 0) {
        host->clip_started = true;
    }
}

void tr_host_clipboard_stop(tr_host_t *host) {
    if (!host || !host->clip_started) return;
    atomic_store(&host->clip_stop, true);
    pthread_join(host->clip_thread, NULL);
    host->clip_started = false;
}
