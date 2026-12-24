#include "tr_host_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#define TR_CLIP_POLL_MS          600
#define TR_CLIP_ECHO_WINDOW_MS   2000ULL
#define TR_CLIP_INLINE_MAX_BYTES 61440u /* 60 KiB */
#define TR_CLIP_MAX_SYNC_FILES   32

static uint64_t fnv1a_hash(const uint8_t *data, size_t len) {
    uint64_t h = 14695981039346656037ULL;
    for (size_t i = 0; i < len; ++i) {
        h ^= (uint64_t)data[i];
        h *= 1099511628211ULL;
    }
    return h;
}

static bool mime_list_has(const char *list, const char *target) {
    if (!list || !target) return false;
    size_t tlen = strlen(target);
    const char *p = list;
    while (*p) {
        const char *nl = strchr(p, '\n');
        size_t line_len = nl ? (size_t)(nl - p) : strlen(p);
        while (line_len > 0 && (p[line_len - 1] == '\r' || p[line_len - 1] == ' ')) {
            line_len--;
        }
        if (line_len == tlen && strncmp(p, target, tlen) == 0) {
            return true;
        }
        if (!nl) break;
        p = nl + 1;
    }
    return false;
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
                 (now - host->clip_last_write_ms) <= TR_CLIP_ECHO_WINDOW_MS &&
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

static void handle_uri_list_update(tr_host_t *host, uint64_t now) {
    char mime[128] = "text/uri-list";
    uint8_t *data = NULL;
    size_t len = 0;
    if (tr_clipboard_read(mime, sizeof(mime), &data, &len) != 0 || !data || len == 0) {
        free(data);
        return;
    }
    uint64_t hash = fnv1a_hash(data, len);
    if (is_recent_echo(host, hash, len, now) || !update_last_sent_if_changed(host, 3, hash, len)) {
        free(data);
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
    free(data);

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
        append_le64(frame + off, entries[i].size);
        off += 8;
        append_le16(frame + off, (uint16_t)tlen);
        off += 2;
        memcpy(frame + off, entries[i].token, tlen);
        off += tlen;
        append_le16(frame + off, (uint16_t)nlen);
        off += 2;
        memcpy(frame + off, entries[i].name, nlen);
        off += nlen;
    }
    broadcast_binary(host, frame, off);
    free(frame);
}

static void handle_text_update(tr_host_t *host, const char *types, uint64_t now) {
    char mime[128] = "text/plain;charset=utf-8";
    if (!mime_list_has(types, "text/plain;charset=utf-8")) {
        if (mime_list_has(types, "text/plain")) snprintf(mime, sizeof(mime), "%s", "text/plain");
        else if (mime_list_has(types, "UTF8_STRING")) snprintf(mime, sizeof(mime), "%s", "UTF8_STRING");
    }
    uint8_t *data = NULL;
    size_t len = 0;
    if (tr_clipboard_read(mime, sizeof(mime), &data, &len) != 0 || !data || len == 0) {
        free(data);
        return;
    }
    uint64_t hash = fnv1a_hash(data, len);
    if (is_recent_echo(host, hash, len, now) || !update_last_sent_if_changed(host, 1, hash, len)) {
        free(data);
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
    free(data);
}

static void *clipboard_monitor_main(void *arg) {
    tr_host_t *host = (tr_host_t *)arg;
    while (!atomic_load(&host->clip_stop)) {
        struct timespec nap = { .tv_sec = 0, .tv_nsec = TR_CLIP_POLL_MS * 1000000L };
        nanosleep(&nap, NULL);
        if (atomic_load(&host->clip_stop) || !has_connected_session(host)) {
            continue;
        }

        char types[4096];
        if (tr_clipboard_list_types(types, sizeof(types)) != 0 || !types[0]) {
            continue;
        }
        if (mime_list_has(types, "x-kde-passwordManagerHint")) {
            continue;
        }

        uint64_t now = tr_host_now_ms();
        bool has_uri = mime_list_has(types, "text/uri-list");
        bool has_img = mime_list_has(types, "image/png") ||
                       mime_list_has(types, "image/jpeg") ||
                       mime_list_has(types, "image/webp");
        bool has_text = mime_list_has(types, "text/plain;charset=utf-8") ||
                        mime_list_has(types, "text/plain") ||
                        mime_list_has(types, "UTF8_STRING");

        if (has_uri) {
            handle_uri_list_update(host, now);
        } else if (has_img && !has_text) {
            uint64_t thash = fnv1a_hash((const uint8_t *)types, strlen(types));
            if (update_last_sent_if_changed(host, 2, thash, strlen(types))) {
                const uint8_t rich[1] = { 0x15u }; /* BIN_CLIPBOARD_RICH */
                broadcast_binary(host, rich, sizeof(rich));
            }
        } else if (has_text) {
            handle_text_update(host, types, now);
        }
    }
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
