#include "tr_panel_nearby.h"
#include "tr_panel_pairing.h"
#include "nearby/tr_nearby_text.h"
#include "tr_json.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* A row that has just moved under the pointer must not take a click meant for
 * its predecessor: accepting the wrong files cannot be undone. */
#define SETTLE_MS 500
#define RESPONSE_CAP (128 * 1024)

/* ---- rows ---- */

static const char *str(const tr_jv_t *v, const char *key) { return tr_jv_str(tr_jv_get(v, key), ""); }

/* A name chosen by another device */
static void copy_name(const tr_jv_t *v, const char *key, char *out, size_t cap) {
    char shown[TR_NEARBY_DISPLAY_CAP];
    tr_nearby_display_name(str(v, key), shown, sizeof(shown));
    snprintf(out, cap, "%s", shown);
}

static bool over_tailscale(const tr_jv_t *v) { return strcmp(str(v, "via"), "tailscale") == 0; }

static tr_panel_nearby_row_t *add_row(tr_panel_state_t *st, tr_panel_nearby_kind_t kind,
                                      const char *id) {
    if (st->nearby_count >= sizeof(st->nearby) / sizeof(st->nearby[0])) return NULL;
    tr_panel_nearby_row_t *r = &st->nearby[st->nearby_count++];
    memset(r, 0, sizeof(*r));
    r->kind = kind;
    r->percent = -1;
    snprintf(r->id, sizeof(r->id), "%s", id);
    return r;
}

static void add_transfer(tr_panel_state_t *st, const tr_jv_t *v, bool request) {
    tr_panel_nearby_row_t *r = add_row(st, request ? TR_PANEL_NEARBY_REQUEST : TR_PANEL_NEARBY_TRANSFER,
                                       str(v, "peerId"));
    if (!r) return;
    copy_name(v, "name", r->name, sizeof(r->name));
    int64_t count = tr_jv_i64(tr_jv_get(v, "count"), 1);
    int64_t total = tr_jv_i64(tr_jv_get(v, "total"), 0), done = tr_jv_i64(tr_jv_get(v, "done"), 0);
    snprintf(r->transfer, sizeof(r->transfer), "%s", str(v, "id"));
    copy_name(v, "file", r->file, sizeof(r->file));
    if (count > 1) snprintf(r->more, sizeof(r->more), " and %lld more", (long long)count - 1);
    r->is_phone = strcmp(str(v, "type"), "phone") == 0;
    if (request) {
        tr_nearby_heading(count, r->heading);
        char size[24];
        tr_nearby_size_text(total > 0 ? (uint64_t)total : 0, size);
        /* Drawn after the code, or on the next line where the panel is narrow. */
        snprintf(r->size, sizeof(r->size), "%s%s", over_tailscale(v) ? "Tailscale · " : "", size);
        snprintf(r->detail, sizeof(r->detail), "Code %s", str(v, "code"));
    } else if (strcmp(str(v, "state"), "waiting") == 0) {
        snprintf(r->detail, sizeof(r->detail), "Waiting for an answer");
    } else {
        double part = total > 0 ? (double)done * 100.0 / (double)total : 100.0;
        r->percent = part < 0.0 ? 0 : part > 100.0 ? 100 : (int)part;
        snprintf(r->detail, sizeof(r->detail), "%s %d%% · ",
                 tr_jv_bool(tr_jv_get(v, "incoming"), false) ? "Receiving" : "Sending", r->percent);
    }
}

bool tr_panel_nearby_parse(const char *json, size_t len, tr_panel_state_t *st) {
    st->nearby_available = false;
    st->nearby_code[0] = '\0';
    st->nearby_count = 0;
    st->nearby_ended_count = 0;
    st->nearby_paired_count = 0;
    memset(&st->nearby_pairing, 0, sizeof(st->nearby_pairing));
    tr_jv_t *root = tr_json_parse(json, len);
    const tr_jv_t *devices = tr_jv_get(root, "devices"), *transfers = tr_jv_get(root, "transfers");
    if (!tr_jv_is_arr(devices) || !tr_jv_is_arr(transfers)) {
        tr_json_free(root);
        return false;
    }
    st->nearby_available = true;
    tr_panel_pairing_parse(root, st);
    snprintf(st->nearby_code, sizeof(st->nearby_code), "%s", str(root, "code"));

    /* The host lists the newest first. Oldest first, a new request appears below
     * the ones already on screen. */
    for (int requests = 1; requests >= 0; --requests) {
        for (size_t i = tr_jv_len(transfers); i-- > 0;) {
            const tr_jv_t *v = tr_jv_at(transfers, i);
            const char *state = str(v, "state");
            bool incoming = tr_jv_bool(tr_jv_get(v, "incoming"), false);
            bool waiting = strcmp(state, "waiting") == 0;
            if (waiting || strcmp(state, "active") == 0) {
                if ((incoming && waiting) == (requests == 1)) add_transfer(st, v, requests == 1);
            } else if (requests == 1 && st->nearby_ended_count < TR_PANEL_NEARBY_ENDED_MAX) {
                tr_panel_nearby_ended_t *e = &st->nearby_ended[st->nearby_ended_count++];
                e->ok = strcmp(state, "done") == 0;
                snprintf(e->transfer, sizeof(e->transfer), "%s", str(v, "id"));
                char name[TR_NEARBY_DISPLAY_CAP];
                copy_name(v, "name", name, sizeof(name));
                snprintf(e->text, sizeof(e->text), "%s: %s", name,
                         tr_nearby_outcome_text(incoming, state, str(v, "reason")));
            }
        }
    }
    size_t count = tr_jv_len(devices);
    for (size_t i = 0; i < 2 * count; ++i) { /* paired ones first */
        const tr_jv_t *v = tr_jv_at(devices, i % count);
        bool paired = tr_jv_bool(tr_jv_get(v, "paired"), false);
        if (paired != (i < count)) continue;
        tr_panel_nearby_row_t *r = add_row(st, TR_PANEL_NEARBY_DEVICE, str(v, "id"));
        if (!r) break;
        copy_name(v, "name", r->name, sizeof(r->name));
        r->is_phone = strcmp(str(v, "type"), "phone") == 0;
        r->paired = paired;
        r->tailscale = over_tailscale(v);
        snprintf(r->code, sizeof(r->code), "%s", str(v, "code"));
    }
    if (st->nearby_count == 0) {
        tr_panel_nearby_row_t *r = add_row(st, TR_PANEL_NEARBY_NONE, "");
        snprintf(r->name, sizeof(r->name), "No devices found nearby");
        snprintf(r->detail, sizeof(r->detail), "Devices must be on the same Wi-Fi or Tailscale network.");
    }
    tr_json_free(root);
    return true;
}

void tr_panel_nearby_fetch(tr_panel_state_t *st) {
    const char *body = NULL;
    size_t len = 0;
    int status = 0;
    char *buf = st->host_running ? malloc(RESPONSE_CAP) : NULL;
    bool ok = buf && tr_panel_local_http_request(st->host_port, "GET", "/api/nearby", NULL, 1000, buf,
                                                 RESPONSE_CAP, &body, &len, &status);
    if (!ok || status != 200) len = 0; /* also an older host, or one without nearby sharing */
    (void)tr_panel_nearby_parse(len ? body : "", len, st);
    free(buf);
}

void tr_panel_nearby_preview(tr_panel_state_t *st) {
    static const char json[] =
        "{\"visible\":true,\"who\":\"everyone\",\"code\":\"7A15-0CE4-B296-D83F\",\"devices\":["
        "{\"id\":\"b41d77e09a52c3f8b41d77e09a52c3f8\",\"name\":\"Lina's laptop\",\"type\":\"desktop\",\"code\":\"B41D-77E0-9A52-C3F8\",\"paired\":true},"
        "{\"id\":\"90ac3e51d2784b6f90ac3e51d2784b6f\",\"name\":\"Office PC\",\"type\":\"desktop\",\"code\":\"90AC-3E51-D278-4B6F\"}],"
        "\"transfers\":["
        "{\"id\":\"2\",\"incoming\":false,\"name\":\"Pixel 5\",\"peerId\":\"5c08e2f16b7a90d45c08e2f16b7a90d4\",\"type\":\"phone\","
        "\"code\":\"5C08-E2F1-6B7A-90D4\",\"file\":\"concert.mp4\",\"count\":1,\"total\":100,\"done\":42,\"state\":\"active\"},"
        "{\"id\":\"1\",\"incoming\":true,\"name\":\"Karim's phone\",\"peerId\":\"3f2a91bc44d0e8573f2a91bc44d0e857\",\"type\":\"phone\","
        "\"code\":\"3F2A-91BC-44D0-E857\",\"file\":\"holiday.zip\",\"count\":4,\"total\":24100000,\"done\":0,"
        "\"state\":\"waiting\"}]}";
    (void)tr_panel_nearby_parse(json, sizeof(json) - 1, st);
}

bool tr_panel_nearby_busy(const tr_panel_state_t *st) {
    /* Requests and transfers come first. */
    return tr_panel_pairing_busy(st) ||
           (st->nearby_count > 0 && (st->nearby[0].kind == TR_PANEL_NEARBY_REQUEST ||
                                     st->nearby[0].kind == TR_PANEL_NEARBY_TRANSFER));
}

const tr_panel_nearby_row_t *tr_panel_nearby_device(const tr_panel_state_t *st, const char *id) {
    for (size_t i = 0; id[0] && i < st->nearby_count; ++i) {
        if (st->nearby[i].kind == TR_PANEL_NEARBY_DEVICE && strcmp(st->nearby[i].id, id) == 0) {
            return &st->nearby[i];
        }
    }
    return NULL;
}

/* ---- following transfers ---- */

static bool unfollow(tr_panel_state_t *st, const char *transfer) {
    for (size_t i = 0; i < TR_PANEL_NEARBY_ENDED_MAX; ++i) {
        if (st->nearby_followed[i][0] && strcmp(st->nearby_followed[i], transfer) == 0) {
            st->nearby_followed[i][0] = '\0';
            return true;
        }
    }
    return false;
}

void tr_panel_nearby_follow(tr_panel_state_t *st, const char *transfer) {
    (void)unfollow(st, transfer);
    /* Newest first; the oldest falls out. */
    size_t free_slot = 0;
    while (free_slot < TR_PANEL_NEARBY_ENDED_MAX - 1 && st->nearby_followed[free_slot][0]) free_slot++;
    memmove(st->nearby_followed[1], st->nearby_followed[0], free_slot * sizeof(st->nearby_followed[0]));
    snprintf(st->nearby_followed[0], sizeof(st->nearby_followed[0]), "%s", transfer);
}

static bool rows_equal(const tr_panel_state_t *a, const tr_panel_state_t *b) {
    if (a->nearby_count != b->nearby_count) return false;
    for (size_t i = 0; i < a->nearby_count; ++i) {
        const tr_panel_nearby_row_t *x = &a->nearby[i], *y = &b->nearby[i];
        if (x->kind != y->kind || x->paired != y->paired || strcmp(x->id, y->id) != 0 ||
            strcmp(x->transfer, y->transfer) != 0) {
            return false;
        }
    }
    return true;
}

void tr_panel_nearby_merge(tr_panel_state_t *dst, const tr_panel_state_t *src) {
    int64_t now = tr_panel_monotonic_ms();
    if (dst->connected_session_count != src->connected_session_count || !rows_equal(dst, src)) {
        dst->nearby_moved_ms = now;
    }
    bool failure_shown = false;
    for (size_t i = 0; i < src->nearby_ended_count; ++i) {
        const tr_panel_nearby_ended_t *e = &src->nearby_ended[i];
        if (!unfollow(dst, e->transfer) || failure_shown) continue;
        failure_shown = !e->ok;
        snprintf(dst->toast_text, sizeof(dst->toast_text), "%s", e->text);
        dst->toast_until_ms = now + (e->ok ? 3000 : 6000);
    }
    dst->nearby_available = src->nearby_available;
    tr_panel_pairing_merge(dst, src, now);
    memcpy(dst->nearby_code, src->nearby_code, sizeof(dst->nearby_code));
    dst->nearby_count = src->nearby_count;
    memcpy(dst->nearby, src->nearby, sizeof(dst->nearby));
    for (size_t i = 0; i < src->nearby_count; ++i) {
        if (src->nearby[i].transfer[0]) tr_panel_nearby_follow(dst, src->nearby[i].transfer);
    }
}

/* ---- requests to the host ---- */

bool tr_panel_nearby_post(uint16_t port, const char *path, tr_jb_t *body, int timeout_ms, const char *key,
                          char out[17], char *err, size_t err_cap) {
    char resp[4096];
    const char *answer = NULL;
    size_t len = 0, json_len = 0;
    int status = 0;
    char *json = tr_jb_take(body, &json_len);
    bool ok = json && port && tr_panel_local_http_request(port, "POST", path, json, timeout_ms, resp,
                                                          sizeof(resp), &answer, &len, &status);
    if (json) explicit_bzero(json, json_len); /* may hold a passkey */
    free(json);
    tr_jv_t *root = ok ? tr_json_parse(answer, len) : NULL;
    if (out) snprintf(out, 17, "%s", str(root, key));
    snprintf(err, err_cap, "%s",
             ok ? tr_jv_str(tr_jv_get(root, "error"), "GhostDesk could not do that.")
                : "GhostDesk did not answer. Check that it is running.");
    tr_json_free(root);
    return ok && status == 200;
}

bool tr_panel_nearby_send(uint16_t port, const char *device_id, char *const *paths, size_t count,
                          char out_transfer[17], char *err, size_t err_cap) {
    tr_jb_t jb;
    tr_jb_init(&jb, 4096);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_str(&jb, "id", device_id);
    tr_jb_kv_arr_begin(&jb, "files");
    for (size_t i = 0; i < count; ++i) tr_jb_str(&jb, paths[i]);
    tr_jb_arr_end(&jb);
    tr_jb_obj_end(&jb);
    return tr_panel_nearby_post(port, "/api/nearby/send", &jb, 5000, "transfer", out_transfer, err, err_cap);
}

/* `answer` is NULL where there is nothing to accept. */
static bool post_choice(tr_wl_panel_t *p, const char *path, const char *transfer, const bool *answer) {
    if (p->cfg.fuzz_steps > 0) return true;
    char err[320];
    tr_jb_t jb;
    tr_jb_init(&jb, 128);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_str(&jb, "transfer", transfer);
    if (answer) tr_jb_kv_bool(&jb, "accept", *answer);
    tr_jb_obj_end(&jb);
    bool ok = tr_panel_nearby_post(p->state.host_running ? p->state.host_port : 0, path, &jb, 1500, NULL, NULL, err,
                                   sizeof(err));
    if (!ok) tr_panel_show_toast(p, err, 4000);
    tr_panel_invalidate_refresh(p);
    tr_panel_start_refresh_async(p);
    return ok;
}

void tr_panel_nearby_click(tr_wl_panel_t *p, tr_hit_t hit) {
    tr_panel_state_t *st = &p->state;
    if (hit.kind == TR_HIT_NEARBY_SETTINGS) {
        tr_panel_pairing_open_settings(p);
        return;
    }
    int64_t now = tr_panel_monotonic_ms();
    if (hit.kind == TR_HIT_NEARBY_ROW || hit.peer_index < 0 || (size_t)hit.peer_index >= st->nearby_count ||
        now - st->nearby_moved_ms < SETTLE_MS) {
        return;
    }
    tr_panel_nearby_row_t *r = &st->nearby[hit.peer_index];
    if (hit.kind == TR_HIT_NEARBY_PAIR) {
        if (r->kind == TR_PANEL_NEARBY_DEVICE && !r->paired) tr_panel_pairing_start(p, r);
        return;
    }
    bool accept = hit.kind == TR_HIT_NEARBY_ACCEPT, cancel = hit.kind == TR_HIT_NEARBY_CANCEL;
    if (r->kind != (cancel ? TR_PANEL_NEARBY_TRANSFER : TR_PANEL_NEARBY_REQUEST)) return;
    if (!post_choice(p, cancel ? "/api/nearby/cancel" : "/api/nearby/answer", r->transfer,
                     cancel ? NULL : &accept)) {
        return;
    }
    /* Show the choice at once; the refresh brings the rest. */
    if (accept) {
        r->kind = TR_PANEL_NEARBY_TRANSFER;
        r->percent = 0;
        snprintf(r->detail, sizeof(r->detail), "Receiving 0%% · ");
    } else {
        (void)unfollow(st, r->transfer);
        st->nearby_count--;
        memmove(r, r + 1, (st->nearby_count - (size_t)hit.peer_index) * sizeof(*r));
    }
    st->nearby_moved_ms = now;
    p->hovered = (tr_hit_t){TR_HIT_NONE, -1};
    tr_panel_relayout(p);
}
