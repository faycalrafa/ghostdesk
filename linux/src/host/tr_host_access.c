#include "tr_host_internal.h"

#include <arpa/inet.h>
#include <stdio.h>
#include <string.h>

/* Letting a nearby device control this computer: its permission, the port it comes in by,
 * and the end of both. */

bool tr_host_access_listener(tr_host_t *host, uint16_t *out_port) {
    pthread_mutex_lock(&host->direct_ctrl_mu);
    pthread_mutex_lock(&host->mu);
    bool stopping = host->stopping;
    tailhttp_server_t *srv = host->direct_http;
    uint16_t port = host->direct_port; /* the configured one */
    pthread_mutex_unlock(&host->mu);
    if (!stopping && !srv) {
        srv = tr_host_start_direct_listener(host, port);
        if (srv) { /* nothing is saved: it lasts as long as somebody is let in by it */
            pthread_mutex_lock(&host->mu);
            host->direct_http = srv;
            host->direct_access_only = true;
            pthread_mutex_unlock(&host->mu);
        }
    }
    bool ok = !stopping && srv;
    if (ok) *out_port = tailhttp_port(srv);
    pthread_mutex_unlock(&host->direct_ctrl_mu);
    return ok;
}

bool tr_host_access_grant(tr_host_t *host, const tr_nearby_access_ask_t *ask,
                          tr_nearby_access_grant_t *out) {
    memset(out, 0, sizeof(*out));
    char url[sizeof(out->url)] = "";
    pthread_mutex_lock(&host->mu);
    bool stopping = host->stopping;
    if (host->serve_started && strncmp(host->ts.url, "https://", 8) == 0 &&
        strlen(host->ts.url) < sizeof(url)) {
        memcpy(url, host->ts.url, strlen(host->ts.url));
    }
    pthread_mutex_unlock(&host->mu);
    if (stopping) return false;
    memcpy(out->url, url, sizeof(url));
    /* Over Tailscale prefer the served HTTPS URL; fall back to direct IP-bound grant. */
    if (ask->via_tailnet && url[0] != '\0') return true;
    struct in_addr in = {.s_addr = ask->addr};
    char ip[INET_ADDRSTRLEN];
    if (!inet_ntop(AF_INET, &in, ip, sizeof(ip))) return false;
    /* The permission first: a port without one is closed again by the tick. */
    return tr_host_grants_issue(&host->grants, ask->id, ip, ask->paired, tr_host_now_ms(), out->token) &&
           tr_host_access_listener(host, &out->port);
}

void tr_host_access_revoke(tr_host_t *host, const char *device_id) {
    tr_session_t *to_close[TR_MAX_SESSIONS];
    int count = 0;
    bool need_wake = false;
    if (device_id) tr_host_grants_forget(&host->grants, device_id);
    else tr_host_grants_forget_all(&host->grants);
    pthread_mutex_lock(&host->mu);
    host->direct_auth_gen++; /* also ends what is being set up right now */
    for (int i = 0; i < TR_MAX_SESSIONS; ++i) {
        tr_session_t *s = host->sessions[i];
        if (!s || !s->device_id[0] || (device_id && strcmp(s->device_id, device_id) != 0)) continue;
        tr_host_detach_session_locked(host, s);
        to_close[count++] = s;
    }
    if (count > 0) {
        tr_host_refresh_idle_inhibit_locked(host);
        need_wake = tr_host_update_idle_state_locked(host);
    }
    pthread_mutex_unlock(&host->mu);
    if (count > 0) tr_host_sync_sleep_inhibit(host);
    for (int i = 0; i < count; ++i) tr_host_teardown_session_resources(to_close[i]);
    if (need_wake) tr_host_wake_reaper(host);
}

void tr_host_access_dismiss(tr_host_t *host, const char *session_id) {
    char device_id[33] = "";
    pthread_mutex_lock(&host->mu);
    for (int i = 0; i < TR_MAX_SESSIONS; ++i) {
        const tr_session_t *s = host->sessions[i];
        if (s && strcmp(s->id, session_id) == 0) memcpy(device_id, s->device_id, sizeof(device_id));
    }
    pthread_mutex_unlock(&host->mu);
    if (device_id[0]) tr_host_grants_forget_stranger(&host->grants, device_id);
}

void tr_host_access_tick(tr_host_t *host) {
    char ids[TR_MAX_SESSIONS][33];
    int count = 0;
    uint64_t now = tr_host_now_ms();
    pthread_mutex_lock(&host->mu);
    for (int i = 0; i < TR_MAX_SESSIONS; ++i) {
        const tr_session_t *s = host->sessions[i];
        if (s && s->device_id[0]) memcpy(ids[count++], s->device_id, sizeof(ids[0]));
    }
    pthread_mutex_unlock(&host->mu);
    for (int i = 0; i < count; ++i) (void)tr_host_grants_used(&host->grants, ids[i], now);
    tr_host_grants_expire(&host->grants, now);

    tailhttp_server_t *to_stop = NULL;
    pthread_mutex_lock(&host->direct_ctrl_mu);
    pthread_mutex_lock(&host->mu);
    if (host->direct_access_only && host->direct_http && tr_host_grants_count(&host->grants) == 0) {
        bool served = false;
        for (int i = 0; i < TR_MAX_SESSIONS; ++i) served = served || (host->sessions[i] && host->sessions[i]->direct);
        if (!served) {
            to_stop = host->direct_http;
            host->direct_http = NULL;
            host->direct_access_only = false;
        }
    }
    pthread_mutex_unlock(&host->mu);
    pthread_mutex_unlock(&host->direct_ctrl_mu);
    if (to_stop) {
        tailhttp_stop(to_stop);
        tailhttp_destroy(to_stop);
    }
}
