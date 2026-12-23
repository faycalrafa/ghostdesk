#include "tr_host_internal.h"
#include "session/tr_isolated_session.h"
#include "session/tr_kde_power.h"
#include "session/tr_session_lock.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void tr_host_handle_session_mode(tr_host_t *host, tailhttp_conn_t *conn,
                                 const tailhttp_req_t *req) {
    (void)host;
    if (strcmp(req->method, "GET") == 0) {
        gd_session_state_t st;
        gd_session_get_state(&st);
        tr_jb_t jb;
        tr_jb_init(&jb, 512);
        tr_jb_obj_begin(&jb);
        tr_jb_kv_str(&jb, "mode", gd_session_mode_str(st.mode));
        tr_jb_kv_bool(&jb, "isolatedRunning", st.isolated_running);
        if (st.isolated_socket[0]) tr_jb_kv_str(&jb, "isolatedSocket", st.isolated_socket);
        tr_jb_kv_str(&jb, "screenPower", gd_power_state_str(gd_power_get_screen_state()));
        tr_jb_kv_bool(&jb, "screenLocked", gd_session_is_locked());
        tr_jb_obj_end(&jb);
        size_t len = 0;
        char *json = tr_jb_take(&jb, &len);
        tailhttp_send_json(conn, 200, json, len, NULL);
        free(json);
        return;
    }

    if (strcmp(req->method, "POST") != 0) {
        tailhttp_send_error(conn, 405, "Method not allowed", NULL, false);
        return;
    }

    tr_jv_t *body = tr_json_parse(req->body ? req->body : "", req->body_len);
    const char *mode_raw = tr_jv_str(tr_jv_get(body, "mode"), "");
    gd_session_mode_t mode = GD_SESSION_OPEN_PHYSICAL;
    if (!gd_session_mode_parse(mode_raw, &mode)) {
        tr_json_free(body);
        tailhttp_send_error(conn, 400, "Invalid session mode (expected open_physical, open_virtual_privacy, or new_isolated)", NULL, false);
        return;
    }

    int width = (int)tr_jv_i64(tr_jv_get(body, "width"), 1280);
    int height = (int)tr_jv_i64(tr_jv_get(body, "height"), 720);
    tr_json_free(body);

    char err[160] = {0};
    if (gd_session_set_mode(mode, width, height, err, sizeof(err)) != 0) {
        tailhttp_send_error(conn, 500, err[0] ? err : "Failed to switch session mode", NULL, false);
        return;
    }

    gd_session_state_t st;
    gd_session_get_state(&st);
    tr_jb_t jb;
    tr_jb_init(&jb, 512);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_bool(&jb, "ok", true);
    tr_jb_kv_str(&jb, "mode", gd_session_mode_str(st.mode));
    tr_jb_kv_bool(&jb, "isolatedRunning", st.isolated_running);
    if (st.isolated_socket[0]) tr_jb_kv_str(&jb, "isolatedSocket", st.isolated_socket);
    tr_jb_kv_str(&jb, "screenPower", gd_power_state_str(gd_power_get_screen_state()));
    tr_jb_obj_end(&jb);
    size_t len = 0;
    char *json = tr_jb_take(&jb, &len);
    tailhttp_send_json(conn, 200, json, len, NULL);
    free(json);
}

void tr_host_handle_power_screen(tr_host_t *host, tailhttp_conn_t *conn,
                                 const tailhttp_req_t *req) {
    (void)host;
    if (strcmp(req->method, "GET") == 0) {
        tr_jb_t jb;
        tr_jb_init(&jb, 256);
        tr_jb_obj_begin(&jb);
        tr_jb_kv_str(&jb, "screenPower", gd_power_state_str(gd_power_get_screen_state()));
        tr_jb_kv_bool(&jb, "screenLocked", gd_session_is_locked());
        tr_jb_obj_end(&jb);
        size_t len = 0;
        char *json = tr_jb_take(&jb, &len);
        tailhttp_send_json(conn, 200, json, len, NULL);
        free(json);
        return;
    }

    if (strcmp(req->method, "POST") != 0) {
        tailhttp_send_error(conn, 405, "Method not allowed", NULL, false);
        return;
    }

    tr_jv_t *body = tr_json_parse(req->body ? req->body : "", req->body_len);
    const tr_jv_t *on_v = tr_jv_get(body, "on");
    const char *state_s = tr_jv_str(tr_jv_get(body, "state"), "");
    bool target_on = true;
    if (tr_jv_is_bool(on_v)) {
        target_on = tr_jv_bool(on_v, true);
    } else if (state_s[0]) {
        target_on = (strcmp(state_s, "on") == 0 || strcmp(state_s, "wake") == 0);
    } else {
        tr_json_free(body);
        tailhttp_send_error(conn, 400, "Missing 'on' boolean or 'state' ('on'|'off')", NULL, false);
        return;
    }
    tr_json_free(body);

    if (gd_power_set_screen_dpms(target_on) != 0) {
        tailhttp_send_error(conn, 500, "Display power command unavailable or failed", NULL, false);
        return;
    }

    tr_jb_t jb;
    tr_jb_init(&jb, 256);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_bool(&jb, "ok", true);
    tr_jb_kv_str(&jb, "screenPower", gd_power_state_str(gd_power_get_screen_state()));
    tr_jb_obj_end(&jb);
    size_t len = 0;
    char *json = tr_jb_take(&jb, &len);
    tailhttp_send_json(conn, 200, json, len, NULL);
    free(json);
}

void tr_host_handle_session_unlock(tr_host_t *host, tailhttp_conn_t *conn,
                                   const tailhttp_req_t *req) {
    (void)host;
    if (strcmp(req->method, "POST") != 0) {
        tailhttp_send_error(conn, 405, "Method not allowed", NULL, false);
        return;
    }

    tr_jv_t *body = tr_json_parse(req->body ? req->body : "", req->body_len);
    const char *pw = tr_jv_str(tr_jv_get(body, "password"), NULL);
    char pw_buf[257] = {0};
    if (pw && pw[0]) {
        size_t l = strlen(pw);
        if (l > sizeof(pw_buf) - 1) l = sizeof(pw_buf) - 1;
        memcpy(pw_buf, pw, l);
    }
    /* Scrub parsed JSON string memory before returning */
    if (req->body && req->body_len > 0) {
        gd_secure_zero((void *)req->body, req->body_len);
    }
    tr_json_free(body);

    int retry_after = 0;
    char err[160] = {0};
    gd_unlock_result_t rc = gd_session_unlock_with_password(pw_buf, &retry_after, err, sizeof(err));
    gd_secure_zero(pw_buf, sizeof(pw_buf));

    if (rc == GD_UNLOCK_OK) {
        /* Wake display after unlocking so the viewer immediately gets frames */
        (void)gd_power_set_screen_dpms(true);
        static const char ok_body[] = "{\"ok\":true,\"screenLocked\":false}";
        tailhttp_send_json(conn, 200, ok_body, sizeof(ok_body) - 1, "Cache-Control: no-store\r\n");
        return;
    }
    if (rc == GD_UNLOCK_RATE_LIMITED) {
        char hdr[96];
        snprintf(hdr, sizeof(hdr), "Cache-Control: no-store\r\nRetry-After: %d\r\n",
                 retry_after > 0 ? retry_after : 60);
        static const char body429[] = "{\"error\":\"Too many unlock attempts.\"}";
        tailhttp_send_json(conn, 429, body429, sizeof(body429) - 1, hdr);
        return;
    }
    if (rc == GD_UNLOCK_BAD_PASSWORD) {
        tailhttp_send_error(conn, 401, err[0] ? err : "Incorrect password.", NULL, false);
        return;
    }
    if (rc == GD_UNLOCK_UNAVAILABLE) {
        tailhttp_send_error(conn, 503, err[0] ? err : "Remote unlock unavailable.", NULL, false);
        return;
    }
    tailhttp_send_error(conn, 500, err[0] ? err : "Unlock failed.", NULL, false);
}
