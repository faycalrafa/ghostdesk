#include "tr_panel_nearby.h"
#include "tr_panel_account.h"
#include "tr_panel_hub.h"
#include "tr_panel_peer_actions.h"
#include "tr_panel_rows.h"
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

/* A request must not be mistaken for one of an own device. */
static void mark_lookalike(const tr_panel_state_t *st, const tr_jv_t *v, tr_panel_nearby_row_t *r) {
    if (tr_panel_rows_lookalike(st, r->id, str(v, "user"))) {
        snprintf(r->heading, sizeof(r->heading), "Not yours, but has your username");
    }
}

static void add_transfer(tr_panel_state_t *st, const tr_jv_t *v, bool request) {
    tr_panel_nearby_row_t *r = add_row(st, request ? TR_PANEL_NEARBY_REQUEST : TR_PANEL_NEARBY_TRANSFER,
                                       str(v, "peerId"));
    if (!r) return;
    copy_name(v, "name", r->name, sizeof(r->name));
    if (str(v, "user")[0]) copy_name(v, "user", r->user, sizeof(r->user));
    int64_t count = tr_jv_i64(tr_jv_get(v, "count"), 1);
    int64_t total = tr_jv_i64(tr_jv_get(v, "total"), 0), done = tr_jv_i64(tr_jv_get(v, "done"), 0);
    snprintf(r->transfer, sizeof(r->transfer), "%s", str(v, "id"));
    copy_name(v, "file", r->file, sizeof(r->file));
    if (count > 1) snprintf(r->more, sizeof(r->more), " and %lld more", (long long)count - 1);
    r->is_phone = strcmp(str(v, "type"), "phone") == 0;
    if (request) {
        tr_nearby_heading(count, r->heading);
        mark_lookalike(st, v, r);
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

/* Requests to control: all are kept, the incoming ones that wait become rows. */
static void parse_access(const tr_jv_t *list, tr_panel_state_t *st) {
    for (size_t i = tr_jv_len(list); i-- > 0;) { /* the host lists the newest first */
        const tr_jv_t *v = tr_jv_at(list, i);
        bool incoming = tr_jv_bool(tr_jv_get(v, "incoming"), false);
        if (st->access_count < TR_PANEL_ACCESS_MAX) {
            tr_panel_access_t *a = &st->access[st->access_count++];
            snprintf(a->id, sizeof(a->id), "%s", str(v, "id"));
            snprintf(a->peer_id, sizeof(a->peer_id), "%s", str(v, "peerId"));
            snprintf(a->state, sizeof(a->state), "%s", str(v, "state"));
            snprintf(a->reason, sizeof(a->reason), "%s", str(v, "reason"));
            snprintf(a->url, sizeof(a->url), "%s", str(v, "url"));
            a->incoming = incoming;
        }
        if (!incoming || strcmp(str(v, "state"), "waiting") != 0) continue;
        tr_panel_nearby_row_t *r = add_row(st, TR_PANEL_NEARBY_CONTROL, str(v, "peerId"));
        if (!r) break;
        snprintf(r->transfer, sizeof(r->transfer), "%s", str(v, "id"));
        copy_name(v, "name", r->name, sizeof(r->name));
        if (str(v, "user")[0]) copy_name(v, "user", r->user, sizeof(r->user));
        r->is_phone = strcmp(str(v, "type"), "phone") == 0;
        snprintf(r->heading, sizeof(r->heading), "A nearby device asks for control");
        mark_lookalike(st, v, r);
        snprintf(r->detail, sizeof(r->detail), "Code %s", str(v, "code"));
        snprintf(r->size, sizeof(r->size), "Screen and input");
    }
}

bool tr_panel_nearby_parse(const char *json, size_t len, tr_panel_state_t *st) {
    st->nearby_available = false;
    st->nearby_code[0] = '\0';
    st->nearby_count = 0;
    st->nearby_ended_count = 0;
    st->nearby_paired_count = 0;
    st->access_count = 0;
    st->account_user[0] = st->suggested_user[0] = '\0';
    st->setup_done = false;
    memset(&st->nearby_pairing, 0, sizeof(st->nearby_pairing));
    tr_jv_t *root = tr_json_parse(json, len);
    const tr_jv_t *devices = tr_jv_get(root, "devices"), *transfers = tr_jv_get(root, "transfers");
    if (!tr_jv_is_arr(devices) || !tr_jv_is_arr(transfers)) {
        tr_json_free(root);
        return false;
    }
    st->nearby_available = true;
    tr_panel_account_parse(root, st);
    snprintf(st->nearby_code, sizeof(st->nearby_code), "%s", str(root, "code"));

    parse_access(tr_jv_get(root, "access"), st);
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
        if (str(v, "user")[0]) copy_name(v, "user", r->user, sizeof(r->user));
        r->mismatch = tr_jv_bool(tr_jv_get(v, "mismatch"), false);
        r->removed = tr_jv_bool(tr_jv_get(v, "removed"), false);
        snprintf(r->tailnet_address, sizeof(r->tailnet_address), "%s", str(v, "tailnetAddress"));
        r->tailscale = over_tailscale(v);
        snprintf(r->route, sizeof(r->route), "%s",
                 !strcmp(str(v, "via"), "bluetooth") ? "Bluetooth" : !strcmp(str(v, "via"), "direct") ? "Direct Wi-Fi" : "");
        snprintf(r->code, sizeof(r->code), "%s", str(v, "code"));
    }
    if (st->nearby_count == 0) {
        tr_panel_nearby_row_t *r = add_row(st, TR_PANEL_NEARBY_NONE, "");
        snprintf(r->name, sizeof(r->name), "No devices found nearby");
        snprintf(r->detail, sizeof(r->detail), "Devices need the same Wi-Fi or Tailscale network, or Bluetooth.");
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
        "{\"visible\":true,\"who\":\"everyone\",\"code\":\"7A15-0CE4-B296-D83F\",\"setupDone\":true,"
        "\"account\":{\"user\":\"Faycal\"},\"devices\":["
        "{\"id\":\"5c08e2f16b7a90d45c08e2f16b7a90d4\",\"name\":\"Pixel 5\",\"user\":\"Faycal\",\"type\":\"phone\","
        "\"code\":\"5C08-E2F1-6B7A-90D4\",\"paired\":true},"
        "{\"id\":\"b41d77e09a52c3f8b41d77e09a52c3f8\",\"name\":\"Studio desktop\",\"user\":\"Faycal\",\"type\":\"desktop\","
        "\"code\":\"B41D-77E0-9A52-C3F8\",\"paired\":true,\"tailnetAddress\":\"100.101.2.3\"},"
        "{\"id\":\"90ac3e51d2784b6f90ac3e51d2784b6f\",\"name\":\"Office PC\",\"user\":\"Karim\",\"type\":\"desktop\","
        "\"code\":\"90AC-3E51-D278-4B6F\"}],"
        "\"access\":[{\"id\":\"9\",\"peerId\":\"3f2a91bc44d0e8573f2a91bc44d0e857\",\"name\":\"Laptop\",\"user\":\"Lina\","
        "\"type\":\"desktop\",\"code\":\"3F2A-91BC-44D0-E857\",\"incoming\":true,\"state\":\"waiting\"}],"
        "\"transfers\":["
        "{\"id\":\"2\",\"incoming\":false,\"name\":\"Studio desktop\",\"peerId\":\"b41d77e09a52c3f8b41d77e09a52c3f8\","
        "\"type\":\"desktop\",\"code\":\"B41D-77E0-9A52-C3F8\",\"file\":\"concert.mp4\",\"count\":1,\"total\":100,\"done\":42,"
        "\"state\":\"active\"},"
        "{\"id\":\"1\",\"incoming\":true,\"name\":\"Galaxy S22\",\"user\":\"Karim\",\"peerId\":\"11112222333344441111222233334444\","
        "\"type\":\"phone\",\"code\":\"1111-2222-3333-4444\",\"file\":\"holiday.zip\",\"count\":4,\"total\":24100000,"
        "\"done\":0,\"state\":\"waiting\"}]}";
    (void)tr_panel_nearby_parse(json, sizeof(json) - 1, st);
}

bool tr_panel_nearby_busy(const tr_panel_state_t *st) {
    for (size_t i = 0; i < st->access_count; ++i) {
        if (strcmp(st->access[i].state, "waiting") == 0) return true;
    }
    for (size_t i = 0; i < sizeof(st->asking) / sizeof(st->asking[0]); ++i) {
        if (st->asking[i].id[0]) return true;
    }
    /* Requests and transfers come first. */
    return tr_panel_account_busy(st) ||
           (st->nearby_count > 0 && st->nearby[0].kind != TR_PANEL_NEARBY_DEVICE &&
            st->nearby[0].kind != TR_PANEL_NEARBY_NONE);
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

/* What became of the requests to control that this panel made. The page of one that was
 * granted is opened here, once. */
static void follow_access(tr_panel_state_t *dst, const tr_panel_state_t *src, int64_t now) {
    for (size_t k = 0; src->nearby_available && k < sizeof(dst->asking) / sizeof(dst->asking[0]); ++k) {
        if (!dst->asking[k].id[0]) continue;
        const tr_panel_access_t *a = NULL;
        for (size_t i = 0; i < src->access_count && !a; ++i) {
            if (strcmp(src->access[i].id, dst->asking[k].id) == 0) a = &src->access[i];
        }
        if (a && strcmp(a->state, "waiting") == 0) continue;
        dst->asking[k].id[0] = '\0';
        if (!a) continue;
        if (strcmp(a->state, "granted") == 0) {
            if (a->url[0]) launch_peer_url(a->url);
        } else if (strcmp(a->reason, "cancelled") != 0) {
            snprintf(dst->toast_text, sizeof(dst->toast_text), "%s", tr_nearby_access_failure_text(a->reason));
            dst->toast_until_ms = now + 6000;
        }
    }
    dst->access_count = src->access_count;
    memcpy(dst->access, src->access, sizeof(dst->access));
    /* The address carries the permission, and is not needed again. */
    for (size_t i = 0; i < TR_PANEL_ACCESS_MAX; ++i) explicit_bzero(dst->access[i].url, sizeof(dst->access[i].url));
}

void tr_panel_nearby_merge(tr_panel_state_t *dst, const tr_panel_state_t *src) {
    int64_t now = tr_panel_monotonic_ms();
    bool failure_shown = false;
    for (size_t i = 0; i < src->nearby_ended_count; ++i) {
        const tr_panel_nearby_ended_t *e = &src->nearby_ended[i];
        if (!unfollow(dst, e->transfer) || failure_shown) continue;
        failure_shown = !e->ok;
        snprintf(dst->toast_text, sizeof(dst->toast_text), "%s", e->text);
        dst->toast_until_ms = now + (e->ok ? 3000 : 6000);
    }
    follow_access(dst, src, now);
    dst->nearby_available = src->nearby_available;
    tr_panel_account_merge(dst, src, now);
    memcpy(dst->nearby_code, src->nearby_code, sizeof(dst->nearby_code));
    dst->nearby_count = src->nearby_count;
    memcpy(dst->nearby, src->nearby, sizeof(dst->nearby));
    for (size_t i = 0; i < src->nearby_count; ++i) {
        if (src->nearby[i].kind != TR_PANEL_NEARBY_CONTROL && src->nearby[i].transfer[0]) {
            tr_panel_nearby_follow(dst, src->nearby[i].transfer);
        }
    }
    tr_panel_rows_build(dst);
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

static void refresh(tr_wl_panel_t *p) {
    tr_panel_invalidate_refresh(p);
    tr_panel_start_refresh_async(p);
}

/* Posts {"id": device} and keeps the string `key` of the answer. */
static bool post_device(tr_wl_panel_t *p, const char *path, const char *device, const char *key, char out[17]) {
    char err[320];
    tr_jb_t jb;
    tr_jb_init(&jb, 128);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_str(&jb, "id", device);
    tr_jb_obj_end(&jb);
    bool ok = tr_panel_nearby_post(p->state.host_running ? p->state.host_port : 0, path, &jb, 1500, key, out, err,
                                   sizeof(err));
    if (!ok) tr_panel_show_toast(p, err, 5000);
    refresh(p);
    return ok;
}

static void connect_device(tr_wl_panel_t *p, const tr_panel_nearby_row_t *r) {
    tr_panel_state_t *st = &p->state;
    size_t free_slot = 0, slots = sizeof(st->asking) / sizeof(st->asking[0]);
    for (size_t i = 0; i < slots; ++i) {
        if (st->asking[i].id[0] && strcmp(st->asking[i].peer_id, r->id) == 0) return;
    }
    while (free_slot < slots - 1 && st->asking[free_slot].id[0]) free_slot++;
    char access[17];
    if (p->cfg.fuzz_steps > 0 || !post_device(p, "/api/nearby/connect", r->id, "access", access)) return;
    snprintf(st->asking[free_slot].id, sizeof(st->asking[free_slot].id), "%s", access);
    memcpy(st->asking[free_slot].peer_id, r->id, sizeof(r->id));
    p->dirty = true;
}

/* `answer` is NULL where there is nothing to accept. */
static bool post_choice(tr_wl_panel_t *p, const char *path, const char *key, const char *id, const bool *answer) {
    if (p->cfg.fuzz_steps > 0) return true;
    char err[320];
    tr_jb_t jb;
    tr_jb_init(&jb, 128);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_str(&jb, key, id);
    if (answer) tr_jb_kv_bool(&jb, "accept", *answer);
    tr_jb_obj_end(&jb);
    bool ok = tr_panel_nearby_post(p->state.host_running ? p->state.host_port : 0, path, &jb, 1500, NULL, NULL, err,
                                   sizeof(err));
    if (!ok) tr_panel_show_toast(p, err, 4000);
    refresh(p);
    return ok;
}

void tr_panel_nearby_click(tr_wl_panel_t *p, tr_hit_t hit) {
    tr_panel_state_t *st = &p->state;
    if (hit.kind == TR_HIT_NEARBY_SETTINGS) {
        tr_panel_account_open_settings(p);
        return;
    }
    int64_t now = tr_panel_monotonic_ms();
    if (hit.kind == TR_HIT_NEARBY_ROW || hit.peer_index < 0 || (size_t)hit.peer_index >= st->nearby_count ||
        now - st->nearby_moved_ms < SETTLE_MS) {
        return;
    }
    tr_panel_nearby_row_t *r = &st->nearby[hit.peer_index];
    if (hit.kind == TR_HIT_NEARBY_MORE) {
        if (p->cfg.fuzz_steps == 0 && r->kind == TR_PANEL_NEARBY_DEVICE) tr_panel_hub_open(p, r->id);
        return;
    }
    if (hit.kind == TR_HIT_NEARBY_PAIR) {
        if (p->cfg.fuzz_steps == 0 && r->kind == TR_PANEL_NEARBY_DEVICE && r->removed) {
            (void)post_device(p, "/api/nearby/pair", r->id, "pairing", st->pair_again);
        }
        return;
    }
    if (hit.kind == TR_HIT_NEARBY_CONNECT) {
        if (r->kind == TR_PANEL_NEARBY_DEVICE && !r->is_phone && !r->removed) connect_device(p, r);
        return;
    }
    bool control = hit.kind == TR_HIT_NEARBY_ACCESS_ALLOW || hit.kind == TR_HIT_NEARBY_ACCESS_REFUSE;
    bool accept = hit.kind == TR_HIT_NEARBY_ACCEPT || hit.kind == TR_HIT_NEARBY_ACCESS_ALLOW;
    bool cancel = hit.kind == TR_HIT_NEARBY_CANCEL;
    tr_panel_nearby_kind_t wanted = control ? TR_PANEL_NEARBY_CONTROL
                                    : cancel ? TR_PANEL_NEARBY_TRANSFER
                                             : TR_PANEL_NEARBY_REQUEST;
    if (r->kind != wanted) return;
    if (!post_choice(p,
                     control  ? "/api/nearby/access-answer"
                     : cancel ? "/api/nearby/cancel"
                              : "/api/nearby/answer",
                     control ? "access" : "transfer", r->transfer, cancel ? NULL : &accept)) {
        return;
    }
    /* Show the choice at once; the refresh brings the rest. */
    if (accept && !control) {
        r->kind = TR_PANEL_NEARBY_TRANSFER;
        r->percent = 0;
        snprintf(r->detail, sizeof(r->detail), "Receiving 0%% · ");
    } else {
        (void)unfollow(st, r->transfer);
        st->nearby_count--;
        memmove(r, r + 1, (st->nearby_count - (size_t)hit.peer_index) * sizeof(*r));
    }
    tr_panel_rows_build(st);
    st->nearby_moved_ms = now;
    p->hovered = (tr_hit_t){TR_HIT_NONE, -1};
    tr_panel_relayout(p);
}
