#include "tr_host_nearby_internal.h"

#include "nearby/tr_nearby_text.h"

#include <string.h>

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

/* Refusing also gives up a pairing that does not wait for an answer here. */
static bool answer(tr_nearby_t *n, const char *pairing_id, bool match) {
    return tr_nearby_pair_answer(n, pairing_id, match) || (!match && tr_nearby_pair_cancel(n, pairing_id));
}

void tr_host_nearby_on_pair_answer(void *user, const char *pairing_id, bool match) {
    struct tr_host_nearby *h = user;
    pthread_mutex_lock(&h->mu);
    if (h->n) (void)answer(h->n, pairing_id, match);
    pthread_mutex_unlock(&h->mu);
}

bool tr_host_nearby_on_unpair(void *user, const char *device_id) {
    struct tr_host_nearby *h = user;
    if (!tr_nearby_trust_remove(h->trust, device_id)) return false;
    tr_host_nearby_refresh(h);
    return tr_nearby_trust_verifier(h->trust, NULL);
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
    tr_jb_kv_str(jb, "number", p.number);
    tr_jb_kv_str(jb, "reason", p.reason);
    tr_jb_obj_end(jb);
}

void tr_host_nearby_list_pairing(struct tr_host_nearby *h, tr_jb_t *jb) {
    tr_nearby_paired_t paired[TR_NEARBY_PAIRED_MAX];
    size_t count = tr_nearby_trust_list(h->trust, paired);
    tr_jb_kv_str(jb, "who", tr_nearby_who_name(tr_nearby_trust_who(h->trust)));
    tr_jb_kv_bool(jb, "passkey", tr_nearby_trust_verifier(h->trust, NULL));
    tr_jb_kv_arr_begin(jb, "pairedDevices");
    for (size_t i = 0; i < count; ++i) {
        tr_jb_obj_begin(jb);
        tr_jb_kv_str(jb, "id", paired[i].id);
        tr_host_nearby_kv_code(jb, paired[i].id);
        tr_jb_kv_str(jb, "name", paired[i].name);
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

/* The passkey in a body. False when it is neither a whole string nor null, where null and, if
 * `optional`, nothing at all give NULL. */
static bool read_passkey(const tr_jv_t *body, bool optional, const char **out) {
    const tr_jv_t *v = tr_jv_get(body, "passkey");
    *out = tr_jv_str(v, NULL);
    if (!v) return optional;
    /* Cut short by a NUL, it would be another passkey. */
    return tr_jv_is_str(v) ? strlen(*out) == v->u.str.len : v->type == TR_JV_NULL;
}

static void handle_pair(struct tr_host_nearby *h, tailhttp_conn_t *conn, const tr_jv_t *body) {
    const char *passkey, *id = tr_jv_str(tr_jv_get(body, "id"), "");
    if (!read_passkey(body, true, &passkey)) {
        invalid(conn);
        return;
    }
    char pairing[17], err[320];
    if (!tr_nearby_pair(h->n, id, passkey, pairing, err, sizeof(err))) {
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

static void handle_pair_answer(struct tr_host_nearby *h, tailhttp_conn_t *conn, const tr_jv_t *body) {
    const tr_jv_t *accept = tr_jv_get(body, "accept");
    if (!tr_jv_is_bool(accept)) {
        invalid(conn);
    } else if (answer(h->n, tr_jv_str(tr_jv_get(body, "pairing"), ""), tr_jv_bool(accept, false))) {
        tr_host_nearby_send_ok(conn);
    } else {
        tailhttp_send_error(conn, 404, "That request to pair is no longer waiting.", NULL, false);
    }
}

static void handle_unpair(struct tr_host_nearby *h, tailhttp_conn_t *conn, const tr_jv_t *body) {
    const char *id = tr_jv_str(tr_jv_get(body, "id"), "");
    if (!tr_nearby_trust_find(h->trust, id, NULL)) {
        tailhttp_send_error(conn, 404, "That device is not paired.", NULL, false);
    } else if (!tr_nearby_trust_remove(h->trust, id) && tr_nearby_trust_find(h->trust, id, NULL)) {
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

static void handle_passkey(struct tr_host_nearby *h, tailhttp_conn_t *conn, const tr_jv_t *body) {
    const char *passkey;
    if (!read_passkey(body, false, &passkey)) {
        invalid(conn);
        return;
    }
    const char *problem = passkey ? tr_nearby_passkey_problem(passkey) : NULL;
    if (passkey && !problem) problem = tr_nearby_easy_passkey(passkey);
    if (problem) {
        tailhttp_send_error(conn, 400, problem, NULL, false);
    } else if (!tr_nearby_trust_set_passkey(h->trust, passkey)) {
        not_saved(conn);
    } else {
        tr_host_nearby_send_ok(conn);
    }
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
                  {"pair-answer", handle_pair_answer},
                  {"unpair", handle_unpair},
                  {"who", handle_who},
                  {"passkey", handle_passkey}};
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
