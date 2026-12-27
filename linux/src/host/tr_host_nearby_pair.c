#include "tr_host_nearby_internal.h"

#include "nearby/tr_nearby_identity.h"
#include "nearby/tr_nearby_qr.h"
#include "nearby/tr_nearby_text.h"
#include "MiniQr.h"

#include <string.h>
#include <time.h>

/* Weak: tests that fake the nearby engine show no QR code. */
#pragma weak tr_nearby_qr_new
#pragma weak tr_nearby_qr_end

/* ---- callbacks ---- */

void tr_host_nearby_on_pairing(void *user, const tr_nearby_pairing_t *p) {
    struct tr_host_nearby *h = user;
    pthread_mutex_lock(&h->mu);
    tr_nearby_notify_pairing(h->notify, p);
    pthread_mutex_unlock(&h->mu);
    if (p->state == TR_NEARBY_PAIR_PAIRED) tr_host_nearby_refresh(h);
}

void tr_host_nearby_on_passkey_pause(void *user) {
    struct tr_host_nearby *h = user;
    pthread_mutex_lock(&h->mu);
    tr_nearby_notify_pause(h->notify);
    pthread_mutex_unlock(&h->mu);
}

/* ---- what is listed ---- */

static void add_pairing(tr_nearby_t *n, tr_jb_t *jb) {
    tr_nearby_pairing_t p;
    if (!tr_nearby_pairing(n, &p)) {
        tr_jb_key(jb, "pairing");
        tr_jb_null(jb);
        return;
    }
    tr_jb_kv_obj_begin(jb, "pairing");
    tr_jb_kv_str(jb, "id", p.id);
    tr_jb_kv_str(jb, "peerId", p.peer_id);
    tr_host_nearby_kv_code(jb, p.peer_id);
    tr_jb_kv_str(jb, "name", p.peer_name);
    tr_jb_kv_str(jb, "type", p.peer_type);
    tr_jb_kv_bool(jb, "incoming", p.incoming);
    tr_jb_kv_str(jb, "state", tr_nearby_pair_state_name(p.state));
    tr_jb_kv_str(jb, "reason", p.reason);
    tr_jb_obj_end(jb);
}

void tr_host_nearby_list_pairing(struct tr_host_nearby *h, tr_jb_t *jb) {
    tr_nearby_paired_t paired[TR_NEARBY_PAIRED_MAX];
    size_t count = tr_nearby_trust_list(h->trust, paired);
    tr_jb_kv_str(jb, "who", tr_nearby_who_name(tr_nearby_trust_who(h->trust)));
    tr_jb_kv_arr_begin(jb, "pairedDevices");
    for (size_t i = 0; i < count; ++i) {
        tr_jb_obj_begin(jb);
        tr_jb_kv_str(jb, "id", paired[i].id);
        tr_host_nearby_kv_code(jb, paired[i].id);
        tr_jb_kv_str(jb, "name", paired[i].name);
        tr_jb_kv_str(jb, "user", paired[i].user);
        tr_jb_kv_str(jb, "type", paired[i].type);
        tr_jb_kv_int(jb, "since", paired[i].since);
        tr_jb_obj_end(jb);
    }
    tr_jb_arr_end(jb);
    add_pairing(h->n, jb);
}

/* ---- routes ---- */

/* The texts below are fixed: nothing from a body may come back in an error. */

static void invalid(tailhttp_conn_t *conn) {
    tailhttp_send_error(conn, 400, "Invalid request.", NULL, false);
}

static void not_saved(tailhttp_conn_t *conn) {
    tailhttp_send_error(conn, 500, "This setting could not be saved.", NULL, false);
}

/* "Pair again": also for a device that was removed. */
static void handle_pair(struct tr_host_nearby *h, tailhttp_conn_t *conn, const tr_jv_t *body) {
    const char *id = tr_jv_str(tr_jv_get(body, "id"), "");
    char pairing[17], err[320], code[TR_NEARBY_CODE_LEN + 1];
    if (tr_nearby_code(id, code) && !tr_nearby_trust_allow(h->trust, id)) {
        not_saved(conn);
        return;
    }
    if (!tr_nearby_pair_account(h->n, id, pairing, err, sizeof(err))) {
        tailhttp_send_error(conn, strcmp(err, TR_HOST_NEARBY_GONE) == 0 ? 404 : 400, err, NULL, false);
        return;
    }
    tr_jb_t jb;
    tr_jb_init(&jb, 64);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_str(&jb, "pairing", pairing);
    tr_jb_obj_end(&jb);
    tr_host_nearby_send_built(conn, &jb);
}

static void handle_unpair(struct tr_host_nearby *h, tailhttp_conn_t *conn, const tr_jv_t *body) {
    const char *id = tr_jv_str(tr_jv_get(body, "id"), "");
    if (!tr_nearby_trust_find(h->trust, id, NULL)) {
        tailhttp_send_error(conn, 404, "That device is not paired.", NULL, false);
    } else if (!tr_nearby_unpair(h->n, id) && tr_nearby_trust_find(h->trust, id, NULL)) {
        not_saved(conn);
    } else {
        tr_host_nearby_refresh(h);
        tr_host_nearby_send_ok(conn);
    }
}

static void handle_who(struct tr_host_nearby *h, tailhttp_conn_t *conn, const tr_jv_t *body) {
    tr_nearby_who_t who;
    if (!tr_nearby_who_parse(tr_jv_str(tr_jv_get(body, "who"), NULL), &who)) {
        invalid(conn);
    } else if (!tr_nearby_set_who(h->n, who)) {
        not_saved(conn);
    } else {
        tr_host_nearby_send_ok(conn);
    }
}

static bool qr_kind(const tr_jv_t *body, tr_nearby_qr_kind_t *kind) {
    const char *k = tr_jv_str(tr_jv_get(body, "kind"), "");
    *kind = strcmp(k, "d") == 0 ? TR_NEARBY_QR_DEVICE : TR_NEARBY_QR_FRIEND;
    return strcmp(k, "d") == 0 || strcmp(k, "f") == 0;
}

/* {"text","until" in Unix ms,"rows":["0101…"]}: the code and the modules of its picture. */
static void handle_qr(struct tr_host_nearby *h, tailhttp_conn_t *conn, const tr_jv_t *body) {
    tr_nearby_qr_kind_t kind;
    if (!qr_kind(body, &kind)) {
        invalid(conn);
        return;
    }
    char text[TR_NEARBY_QR_TEXT_MAX + 1];
    uint8_t code[MINIQR_BUF_LEN];
    const char *why = tr_nearby_qr_new ? tr_nearby_qr_new(h->n, kind, text) : "No code could be made.";
    if (!why && !miniqr_encode((const uint8_t *)text, strlen(text), code)) why = "No code could be made.";
    if (why) {
        tailhttp_send_error(conn, 400, why, NULL, false);
        return;
    }
    tr_jb_t jb;
    tr_jb_init(&jb, 4096);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_str(&jb, "text", text);
    tr_jb_kv_int(&jb, "until", (int64_t)time(NULL) * 1000 + TR_NEARBY_QR_LIFE_MS);
    tr_jb_kv_arr_begin(&jb, "rows");
    const int size = miniqr_getSize(code);
    for (int y = 0; y < size; ++y) {
        char row[MINIQR_MAX_SIZE + 1] = "";
        for (int x = 0; x < size; ++x) row[x] = miniqr_getModule(code, x, y) ? '1' : '0';
        tr_jb_str(&jb, row);
    }
    tr_jb_arr_end(&jb);
    tr_jb_obj_end(&jb);
    tr_host_nearby_send_built(conn, &jb);
}

static void handle_qr_hide(struct tr_host_nearby *h, tailhttp_conn_t *conn, const tr_jv_t *body) {
    tr_nearby_qr_kind_t kind;
    if (!qr_kind(body, &kind)) {
        invalid(conn);
        return;
    }
    if (tr_nearby_qr_end) tr_nearby_qr_end(h->n, kind);
    tr_host_nearby_send_ok(conn);
}

/* Every string, since a passkey may also have been sent under another name. */
static void wipe(tr_jv_t *v) {
    if (!v) return;
    if (v->type == TR_JV_STRING) explicit_bzero(v->u.str.s, v->u.str.len);
    for (size_t i = 0; v->type == TR_JV_ARRAY && i < v->u.arr.count; ++i) wipe(v->u.arr.items[i]);
    for (size_t i = 0; v->type == TR_JV_OBJECT && i < v->u.obj.count; ++i) wipe(v->u.obj.pairs[i].val);
}

bool tr_host_nearby_pair_route(struct tr_host_nearby *h, tailhttp_conn_t *conn, const tailhttp_req_t *req,
                               const char *action) {
    static const struct {
        const char *action;
        void (*handle)(struct tr_host_nearby *, tailhttp_conn_t *, const tr_jv_t *);
    } routes[] = {{"pair", handle_pair},
                  {"unpair", handle_unpair},
                  {"who", handle_who},
                  {"qr", handle_qr},
                  {"qr-hide", handle_qr_hide},
                  {"account", tr_host_nearby_handle_account},
                  {"connect", tr_host_nearby_handle_connect},
                  {"access-answer", tr_host_nearby_handle_access_answer},
                  {"access-cancel", tr_host_nearby_handle_access_cancel}};
    for (size_t i = 0; i < sizeof(routes) / sizeof(routes[0]); ++i) {
        if (strcmp(action, routes[i].action) != 0) continue;
        tr_jv_t *body = tr_json_parse(req->body ? req->body : "", req->body_len);
        if (req->body) explicit_bzero(req->body, req->body_len);
        routes[i].handle(h, conn, body);
        wipe(body);
        tr_json_free(body);
        return true;
    }
    return false;
}
