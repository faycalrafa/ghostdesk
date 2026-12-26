#include "gd_link_internal.h"

#include <openssl/crypto.h>
#include <stdio.h>
#include <string.h>

static void offers(const tr_jv_t *args, bool *host, bool *join) {
    const tr_jv_t *can = tr_jv_get(args, "can");
    *host = *join = false;
    for (size_t i = 0; i < tr_jv_len(can); ++i) {
        const char *s = tr_jv_str(tr_jv_at(can, i), "");
        *host = *host || strcmp(s, "host") == 0;
        *join = *join || strcmp(s, "join") == 0;
    }
}

/* A computer hosts before a phone; between two computers the one without Wi-Fi in use. */
tr_nearby_verdict_t gd_link_judge(void *user, const tr_nearby_service_ask_t *ask, const char **reason,
                                 char **answer_args) {
    gd_link_t *l = user;
    bool their_host, their_join;
    offers(ask->args, &their_host, &their_join);
    if (ask->relation == TR_NEARBY_STRANGER) *reason = "unpaired";
    else if (strcmp(tr_jv_str(tr_jv_get(ask->args, "op"), ""), "wifi") != 0) *reason = "invalid";
    if (*reason) return TR_NEARBY_TURN_AWAY;
    pthread_mutex_lock(&l->mu);
    const bool taken = l->state != LINK_OFF;
    pthread_mutex_unlock(&l->mu);
    gd_wifi_t wifi = {0};
    const bool radio = !taken && gd_hotspot_probe(&wifi);
    const bool we_host = radio && wifi.can_host && their_join, we_join = radio && their_host;
    if (taken || (!we_host && !we_join)) {
        *reason = taken ? "busy" : "radio";
        return TR_NEARBY_TURN_AWAY;
    }
    const bool in_use = wifi.prior[0] && !wifi.wired;
    const bool host = we_host && (!we_join || strcmp(ask->type, "phone") == 0 || !in_use ||
                                  tr_jv_bool(tr_jv_get(ask->args, "inuse"), false));
    tr_jb_t jb;
    tr_jb_init(&jb, 160);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_str(&jb, "role", host ? "host" : "join");
    if (host) {
        char tail[5], ssid[GD_HOTSPOT_SSID_CAP], pass[17];
        if (!gd_link_random_word(tail, 4) || !gd_link_random_word(pass, 16)) {
            tr_jb_free(&jb);
            *reason = "radio";
            return TR_NEARBY_TURN_AWAY;
        }
        snprintf(ssid, sizeof(ssid), "GhostDesk-%s", tail);
        tr_jb_kv_str(&jb, "ssid", ssid);
        tr_jb_kv_str(&jb, "pass", pass);
        tr_jb_kv_uint(&jb, "port", tr_nearby_port(l->n));
        OPENSSL_cleanse(pass, sizeof(pass));
    }
    tr_jb_obj_end(&jb);
    size_t len = 0;
    *answer_args = tr_jb_take(&jb, &len);
    /* B5: opening or joining a network takes this computer off its own. Only the owner's devices
     * may make it join unasked: a friend could otherwise move it onto a network of theirs. */
    return in_use && (host || ask->relation != TR_NEARBY_OWN) ? TR_NEARBY_ASK_OWNER : TR_NEARBY_LET_IN;
}

void gd_link_on_open(void *user, tr_nearby_channel_t *ch, const tr_nearby_service_ask_t *ask,
                    const tr_jv_t *answer_args) {
    gd_link_t *l = user;
    const bool incoming = tr_nearby_channel_incoming(ch);
    const bool we_host_word = strcmp(tr_jv_str(tr_jv_get(answer_args, "role"), ""), "host") == 0;
    pthread_mutex_lock(&l->mu);
    const bool ours = incoming ? gd_link_begin_locked(l, ask->id, ask->name, ask->type, false)
                               : l->state == LINK_ASKING && strcmp(l->device, ask->id) == 0;
    if (!ours) {
        tr_nearby_channel_close(ch, "busy");
    } else {
        l->ch = tr_nearby_channel_ref(ch);
        memcpy(l->channel, tr_nearby_channel_id(ch), sizeof(l->channel));
        snprintf(l->name, sizeof(l->name), "%s", ask->name);
        snprintf(l->type, sizeof(l->type), "%s", ask->type);
        l->state = LINK_STARTING;
        l->deadline_ms = gd_link_now_ms() + gd_link_setup_ms;
        /* "role" says what the asked device does. */
        l->hosting = incoming ? we_host_word : !we_host_word;
        if (l->hosting) {
            const char *ssid = tr_jv_str(tr_jv_get(answer_args, "ssid"), "");
            const char *pass = tr_jv_str(tr_jv_get(answer_args, "pass"), "");
            char tail[5];
            bool made = true;
            if (incoming) {
                snprintf(l->ssid, sizeof(l->ssid), "%s", ssid);
                snprintf(l->pass, sizeof(l->pass), "%s", pass);
            } else {
                made = gd_link_random_word(tail, 4) && gd_link_random_word(l->pass, 16);
                snprintf(l->ssid, sizeof(l->ssid), "GhostDesk-%s", made ? tail : "");
            }
            if (made && gd_hotspot_valid(l->ssid, l->pass)) l->job = JOB_OPEN;
            else gd_link_fail_locked(l, "radio");
        }
        pthread_cond_broadcast(&l->cond);
    }
    pthread_mutex_unlock(&l->mu);
    gd_services_changed(l->services);
}

static bool current_locked(const gd_link_t *l, const tr_nearby_channel_t *ch) {
    return l->state != LINK_OFF && strcmp(l->channel, tr_nearby_channel_id(ch)) == 0;
}

void gd_link_on_packet(void *user, tr_nearby_channel_t *ch, uint8_t kind, const uint8_t *data, size_t len) {
    gd_link_t *l = user;
    if (kind != TR_NEARBY_PACKET_JSON) return;
    tr_jv_t *root = tr_json_parse((const char *)data, len);
    const char *t = tr_jv_str(tr_jv_get(root, "t"), "");
    const int64_t port = tr_jv_i64(tr_jv_get(root, "port"), 0);
    pthread_mutex_lock(&l->mu);
    if (current_locked(l, ch) && l->state == LINK_STARTING) {
        if (strcmp(t, "net") == 0 && !l->hosting && l->job == JOB_NONE) {
            const char *ssid = tr_jv_str(tr_jv_get(root, "ssid"), "");
            const char *pass = tr_jv_str(tr_jv_get(root, "pass"), "");
            if (gd_hotspot_valid(ssid, pass) && port > 0 && port <= 65535) {
                snprintf(l->ssid, sizeof(l->ssid), "%s", ssid);
                snprintf(l->pass, sizeof(l->pass), "%s", pass);
                l->port = (uint16_t)port;
                l->job = JOB_JOIN;
            } else {
                gd_link_fail_locked(l, "radio");
            }
        } else if (strcmp(t, "up") == 0 && l->hosting) {
            const char *ip = tr_jv_str(tr_jv_get(root, "ip"), "");
            snprintf(l->ip, sizeof(l->ip), "%s", ip);
            l->port = port > 0 && port <= 65535 ? (uint16_t)port : 0;
            l->job = JOB_VERIFY;
        } else if (strcmp(t, "up") == 0) {
            gd_link_up_locked(l);
        } else if (strcmp(t, "fail") == 0) {
            const char *why = tr_jv_str(tr_jv_get(root, "why"), "");
            gd_link_end_locked(l, !strcmp(why, "busy") || !strcmp(why, "denied") || !strcmp(why, "timeout") ? why : "radio");
        }
        pthread_cond_broadcast(&l->cond);
    }
    pthread_mutex_unlock(&l->mu);
    tr_json_free(root);
    gd_services_changed(l->services);
}

void gd_link_on_close(void *user, tr_nearby_channel_t *ch, const char *reason) {
    gd_link_t *l = user;
    pthread_mutex_lock(&l->mu);
    /* The asking side may hear of the end before it has stored the channel's id. */
    if (current_locked(l, ch) || (l->state == LINK_ASKING && !tr_nearby_channel_incoming(ch) &&
                                  strcmp(l->device, tr_nearby_channel_device(ch)) == 0)) {
        if (l->state == LINK_UP) gd_link_end_locked(l, "ended");
        else if (strcmp(reason, "declined") == 0) gd_link_end_locked(l, "denied");
        else if (!strcmp(reason, "busy") || !strcmp(reason, "denied") || !strcmp(reason, "timeout")) {
            gd_link_end_locked(l, reason);
        } else {
            gd_link_end_locked(l, "radio");
        }
    }
    pthread_mutex_unlock(&l->mu);
    gd_services_changed(l->services);
}
