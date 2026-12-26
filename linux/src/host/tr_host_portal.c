#include "tr_host_internal.h"
#include "capture/tr_portal_session.h"

#include <stdlib.h>

/* The permission window belongs to the desktop, so there is one at a time. */
static atomic_flag g_asking = ATOMIC_FLAG_INIT;

void tr_host_handle_portal(tr_host_t *host, tailhttp_conn_t *conn, const tailhttp_req_t *req,
                           bool local) {
    (void)host;
    if (!local) {
        tailhttp_send_error(conn, 403, "Local access required.", NULL, false);
        return;
    }
    tr_jv_t *body = tr_json_parse(req->body ? req->body : "", req->body_len);
    bool want_virtual = tr_jv_bool(tr_jv_get(body, "virtual"), false);
    tr_json_free(body);

    if (atomic_flag_test_and_set(&g_asking)) {
        tailhttp_send_error(conn, 409, "A permission window is already open.", NULL, false);
        return;
    }
    /* The physical session stays open for the next viewer. */
    tr_portal_session_t *ps = tr_portal_phys_acquire(true);
    if (!ps) {
        atomic_flag_clear(&g_asking);
        tailhttp_send_error(conn, 409, "The permission was not given.", NULL, false);
        return;
    }
    bool has_virtual = tr_portal_session_has_virtual_stream(ps);
    tr_portal_session_unref(ps);
    if (want_virtual && !has_virtual) {
        tr_portal_session_t *vps = tr_portal_session_open_virtual(true);
        if (vps) {
            has_virtual = true;
            tr_portal_session_unref(vps);
        }
    }
    atomic_flag_clear(&g_asking);

    char token[256] = {0};
    bool saved = tr_portal_token_load(token, sizeof(token)) && token[0];
    explicit_bzero(token, sizeof(token));

    tr_jb_t jb;
    tr_jb_init(&jb, 96);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_bool(&jb, "ok", true);
    tr_jb_kv_bool(&jb, "saved", saved);
    tr_jb_kv_bool(&jb, "virtual", has_virtual);
    tr_jb_obj_end(&jb);
    size_t len = 0;
    char *json = tr_jb_take(&jb, &len);
    tailhttp_send_json(conn, 200, json, len, NULL);
    free(json);
}
