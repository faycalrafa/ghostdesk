#include "tr_host_internal.h"
#include "tr_host_nearby_internal.h"

#include <pwd.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <openssl/crypto.h>

/* The account, and requests to control: what the nearby engine asks the host, and the routes. */

/* ---- callbacks ---- */

void tr_host_nearby_on_unpaired(void *user, const char *device_id) {
    struct tr_host_nearby *h = user;
    tr_host_access_revoke(h->host, device_id);
    tr_host_nearby_refresh(h);
}

bool tr_host_nearby_grant(void *user, const tr_nearby_access_ask_t *ask, tr_nearby_access_grant_t *out) {
    struct tr_host_nearby *h = user;
    if (!tr_host_access_grant(h->host, ask, out)) return false;
    /* A name that the other side would refuse must not spoil the permission itself. */
    if (out->url[0] && !tr_nearby_access_url_ok(out->url)) out->url[0] = '\0';
    return out->port || out->url[0];
}

void tr_host_nearby_on_access(void *user, const tr_nearby_access_t *access) {
    struct tr_host_nearby *h = user;
    pthread_mutex_lock(&h->mu);
    tr_nearby_notify_access(h->notify, access);
    pthread_mutex_unlock(&h->mu);
}

/* The engine, or NULL while it starts or stops. It stops only after the notifications. */
static tr_nearby_t *engine(struct tr_host_nearby *h) {
    pthread_mutex_lock(&h->mu);
    tr_nearby_t *n = h->n;
    pthread_mutex_unlock(&h->mu);
    return n;
}

void tr_host_nearby_on_access_answer(void *user, const char *access_id, bool accept) {
    tr_nearby_t *n = engine(user);
    if (n) (void)tr_nearby_access_answer(n, access_id, accept);
}

bool tr_host_nearby_on_unpair(void *user, const char *device_id) {
    tr_nearby_t *n = engine(user);
    /* Without the lock: this reports back, which takes it. */
    return n && tr_nearby_unpair(n, device_id);
}

bool tr_host_nearby_on_stranger(void *user, const char *device_id, const char *peer_user) {
    struct tr_host_nearby *h = user;
    char own[TR_NEARBY_USER_CAP];
    tr_nearby_trust_user(h->trust, own);
    return tr_nearby_user_equal(own, peer_user) && !tr_nearby_trust_find(h->trust, device_id, NULL);
}

void tr_host_nearby_device_at(struct tr_host_nearby *h, const char *ip, char out_id[33]) {
    out_id[0] = '\0';
    tr_nearby_t *n = h ? engine(h) : NULL;
    if (n && !tr_nearby_device_at(n, ip, out_id)) out_id[0] = '\0';
}

/* A request of a service started or stopped waiting. The lock keeps an older list from winning. */
void tr_host_nearby_on_prompts(void *user) {
    struct tr_host_nearby *h = user;
    tr_nearby_prompt_t list[TR_NEARBY_PROMPTS_MAX];
    pthread_mutex_lock(&h->mu);
    if (h->n) tr_nearby_notify_prompts(h->notify, list, tr_nearby_prompts(h->n, list, TR_NEARBY_PROMPTS_MAX));
    gd_services_changed(h->services);
    pthread_mutex_unlock(&h->mu);
}

void tr_host_nearby_on_prompt_answer(void *user, const char *prompt_id, bool accept) {
    struct tr_host_nearby *h = user;
    tr_nearby_t *n = engine(h);
    if (h->services) (void)gd_services_answer(h->services, prompt_id, accept);
    else if (n) (void)tr_nearby_prompt_answer(n, prompt_id, accept);
}

/* ---- what is listed ---- */

/* The login name, when it can be a username. */
static void suggested_user(const char *own, char out[TR_NEARBY_USER_CAP]) {
    if (own[0]) {
        memcpy(out, own, TR_NEARBY_USER_CAP);
        return;
    }
    struct passwd pw, *found = NULL;
    char buf[1024];
    const char *name = getpwuid_r(getuid(), &pw, buf, sizeof(buf), &found) == 0 && found ? pw.pw_name : getenv("USER");
    if (!name || !tr_nearby_user_clean(name, out)) out[0] = '\0';
}

void tr_host_nearby_list_access(struct tr_host_nearby *h, tr_jb_t *jb) {
    static const char *const states[] = {"waiting", "granted", "refused", "failed"};
    char own[TR_NEARBY_USER_CAP], suggested[TR_NEARBY_USER_CAP];
    tr_nearby_trust_user(h->trust, own);
    suggested_user(own, suggested);
    if (own[0]) {
        tr_jb_kv_obj_begin(jb, "account");
        tr_jb_kv_str(jb, "user", own);
        tr_jb_obj_end(jb);
    } else {
        tr_jb_key(jb, "account");
        tr_jb_null(jb);
    }
    tr_jb_kv_str(jb, "suggestedUser", suggested);
    tr_jb_kv_bool(jb, "setupDone", tr_nearby_trust_setup_done(h->trust));
    tr_nearby_access_t list[TR_NEARBY_ACCESS_MAX];
    size_t count = tr_nearby_accesses(h->n, list, TR_NEARBY_ACCESS_MAX);
    tr_jb_kv_arr_begin(jb, "access");
    for (size_t i = 0; i < count; ++i) {
        const tr_nearby_access_t *a = &list[i];
        tr_jb_obj_begin(jb);
        tr_jb_kv_str(jb, "id", a->id);
        tr_jb_kv_str(jb, "peerId", a->peer_id);
        tr_host_nearby_kv_code(jb, a->peer_id);
        tr_jb_kv_str(jb, "name", a->name);
        tr_jb_kv_str(jb, "user", a->user);
        tr_jb_kv_str(jb, "type", a->type);
        tr_jb_kv_bool(jb, "incoming", a->incoming);
        tr_jb_kv_str(jb, "state", (size_t)a->state < 4 ? states[a->state] : "failed");
        tr_jb_kv_str(jb, "reason", a->reason);
        tr_jb_kv_str(jb, "url", a->url);
        tr_jb_obj_end(jb);
    }
    tr_jb_arr_end(jb);
    OPENSSL_cleanse(list, sizeof(list));
}

/* ---- routes ---- */

/* A whole string, or NULL: cut short by a NUL, it would be something else. */
static const char *whole(const tr_jv_t *v) {
    const char *s = tr_jv_str(v, NULL);
    return s && strlen(s) == v->u.str.len ? s : NULL;
}

void tr_host_nearby_handle_account(struct tr_host_nearby *h, tailhttp_conn_t *conn, const tr_jv_t *body) {
    const tr_jv_t *user = tr_jv_get(body, "user"), *later = tr_jv_get(body, "later");
    if (tr_jv_is_bool(later) && tr_jv_bool(later, false) && !user) {
        if (tr_nearby_trust_set_setup_done(h->trust, true)) tr_host_nearby_send_ok(conn);
        else tailhttp_send_error(conn, 500, "This setting could not be saved.", NULL, false);
        return;
    }
    bool remove = user && user->type == TR_JV_NULL;
    const char *name = whole(user), *passkey = whole(tr_jv_get(body, "passkey"));
    if (!remove && (!name || !passkey)) {
        tailhttp_send_error(conn, 400, "Invalid request.", NULL, false);
        return;
    }
    tr_nearby_account_t account = {0};
    const char *problem = remove ? NULL : tr_nearby_account_problem(name, passkey);
    if (problem) {
        tailhttp_send_error(conn, 400, problem, NULL, false);
        return;
    }
    bool ok = remove || tr_nearby_account_make(name, passkey, &account);
    ok = ok && tr_nearby_set_account(h->n, remove ? NULL : &account) && tr_nearby_trust_set_setup_done(h->trust, true);
    OPENSSL_cleanse(&account, sizeof(account));
    if (!ok) {
        tailhttp_send_error(conn, 500, "This setting could not be saved.", NULL, false);
        return;
    }
    /* Strangers too: whoever was let in belonged to what was before. */
    tr_host_access_revoke(h->host, NULL);
    tr_host_nearby_refresh(h);
    tr_host_nearby_send_ok(conn);
}

void tr_host_nearby_handle_connect(struct tr_host_nearby *h, tailhttp_conn_t *conn, const tr_jv_t *body) {
    char access[17], err[320];
    if (!tr_nearby_connect(h->n, tr_jv_str(tr_jv_get(body, "id"), ""), access, err, sizeof(err))) {
        tailhttp_send_error(conn, strcmp(err, TR_HOST_NEARBY_GONE) == 0 ? 404 : 400, err, NULL, false);
        return;
    }
    tr_jb_t jb;
    tr_jb_init(&jb, 64);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_str(&jb, "access", access);
    tr_jb_obj_end(&jb);
    tr_host_nearby_send_built(conn, &jb);
}

static void gone(tailhttp_conn_t *conn) {
    tailhttp_send_error(conn, 404, "That request is no longer waiting.", NULL, false);
}

void tr_host_nearby_handle_access_answer(struct tr_host_nearby *h, tailhttp_conn_t *conn, const tr_jv_t *body) {
    const tr_jv_t *accept = tr_jv_get(body, "accept");
    if (!tr_jv_is_bool(accept)) {
        tailhttp_send_error(conn, 400, "Invalid request.", NULL, false);
    } else if (tr_nearby_access_answer(h->n, tr_jv_str(tr_jv_get(body, "access"), ""), tr_jv_bool(accept, false))) {
        tr_host_nearby_send_ok(conn);
    } else {
        gone(conn);
    }
}

void tr_host_nearby_handle_access_cancel(struct tr_host_nearby *h, tailhttp_conn_t *conn, const tr_jv_t *body) {
    if (tr_nearby_access_cancel(h->n, tr_jv_str(tr_jv_get(body, "access"), ""))) tr_host_nearby_send_ok(conn);
    else gone(conn);
}
