/* servers.json persistence (0600), ordering, friend cards, people_set and admin calls (R22/R23). */
#define TR_NEARBY_INTERNAL
#include "gd_servers.h"
#include "gd_login.h"
#include "lo_reach.h"
#include "tr_settings.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define CMD_WAIT_MS 5000

typedef struct {
    gd_server_entry_t e;
    bool priv, up, need_people;
    int64_t retry_ms, last_people_ms;
    uint64_t last_people_hash;
    char role[16];
} srv_slot_t;

struct gd_servers {
    tr_nearby_t *n;
    tr_nearby_trust_t *trust;
    void (*changed)(void *user);
    void *user;
    pthread_mutex_t mu;
    pthread_cond_t cond;
    srv_slot_t items[GD_SERVERS_MAX];
    size_t count, wait_len;
    uint64_t friends_stamp;
    bool list_changed, waiting, wait_err;
    char wait_url[256], wait_type[16], *wait_reply;
};

static void save_locked(const gd_servers_t *s) {
    char dir[640], path[1024];
    if (!tr_settings_config_dir(dir, sizeof(dir)) || snprintf(path, sizeof(path), "%s/servers.json", dir) <= 0) return;
    tr_jb_t jb;
    tr_jb_init(&jb, 2048);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_int(&jb, "v", 1);
    tr_jb_kv_arr_begin(&jb, "servers");
    for (size_t i = 0; i < s->count; ++i) {
        const gd_server_entry_t *e = &s->items[i].e;
        tr_jb_obj_begin(&jb);
        tr_jb_kv_str(&jb, "id", e->id);
        tr_jb_kv_str(&jb, "signal_url", e->signal_url);
        tr_jb_kv_str(&jb, "api_url", e->api_url);
        tr_jb_kv_str(&jb, "region", e->region);
        tr_jb_kv_str(&jb, "by", e->by);
        if (e->code[0]) tr_jb_kv_str(&jb, "code", e->code);
        tr_jb_kv_bool(&jb, "friends", e->friends);
        tr_jb_obj_end(&jb);
    }
    tr_jb_arr_end(&jb);
    tr_jb_obj_end(&jb);
    size_t len = 0;
    char *json = tr_jb_take(&jb, &len);
    if (json) (void)tr_settings_write_atomic_0600(path, json, len);
    free(json);
}

static srv_slot_t *find_url(gd_servers_t *s, const char *url) {
    for (size_t i = 0; url && i < s->count; ++i)
        if (strcmp(s->items[i].e.signal_url, url) == 0) return &s->items[i];
    return NULL;
}

static srv_slot_t *find_id(gd_servers_t *s, const char *id) {
    for (size_t i = 0; id && i < s->count; ++i)
        if (strcmp(s->items[i].e.id, id) == 0) return &s->items[i];
    return NULL;
}

static size_t card_get_cb(void *user, char (*id)[33], char (*sig)[256], char (*api)[256], char (*reg)[33], size_t max) {
    gd_servers_t *s = user;
    size_t n = 0;
    pthread_mutex_lock(&s->mu);
    for (size_t i = 0; i < s->count && n < max; ++i) {
        const gd_server_entry_t *e = &s->items[i].e;
        const char *role = s->items[i].role; /* a guest does not pass on the server of another */
        if (e->by[0] || !e->friends || (strcmp(role, "owner") && strcmp(role, "own"))) continue;
        snprintf(id[n], 33, "%s", e->id);
        snprintf(sig[n], 256, "%s", e->signal_url);
        snprintf(api[n], 256, "%s", e->api_url);
        snprintf(reg[n], 33, "%s", e->region);
        ++n;
    }
    pthread_mutex_unlock(&s->mu);
    return n;
}

static void card_got_cb(void *user, const char *person_id, const tr_jv_t *arr) {
    gd_servers_t *s = user;
    if (!person_id || !person_id[0] || !tr_jv_is_arr(arr)) return;
    pthread_mutex_lock(&s->mu);
    bool diff = false;
    size_t kept = 0, added = 0;
    for (size_t i = 0; i < s->count; ++i) {
        if (strcmp(s->items[i].e.by, person_id) == 0) diff = true;
        else s->items[kept++] = s->items[i];
    }
    s->count = kept;
    for (size_t i = 0; i < tr_jv_len(arr) && added < 2 && s->count < GD_SERVERS_MAX; ++i) {
        const tr_jv_t *v = tr_jv_at(arr, i);
        gd_server_entry_t e = {0};
        snprintf(e.signal_url, sizeof(e.signal_url), "%s", tr_jv_str(tr_jv_get(v, "signal_url"), ""));
        snprintf(e.api_url, sizeof(e.api_url), "%s", tr_jv_str(tr_jv_get(v, "api_url"), ""));
        snprintf(e.region, sizeof(e.region), "%s", tr_jv_str(tr_jv_get(v, "region"), ""));
        snprintf(e.by, sizeof(e.by), "%s", person_id);
        gd_servers_id(e.signal_url, e.id); /* never the one the friend says */
        if (!gd_login_is_slug(e.region) || !gd_login_valid_url(e.signal_url, "wss://", true) ||
            !gd_login_valid_url(e.api_url, "https://", false) ||
            (!gd_login_test_build() && (gd_servers_host_private(e.signal_url) || gd_servers_host_private(e.api_url))) || find_url(s, e.signal_url)) continue;
        s->items[s->count++] = (srv_slot_t){.e = e};
        ++added;
        diff = true;
    }
    if (diff) { save_locked(s); s->list_changed = true; }
    pthread_mutex_unlock(&s->mu);
    if (diff && s->changed) s->changed(s->user);
}

gd_servers_t *gd_servers_new(tr_nearby_t *n, tr_nearby_trust_t *trust, void (*changed)(void *user), void *user) {
    gd_servers_t *s = calloc(1, sizeof(*s));
    if (!s) return NULL;
    s->n = n; s->trust = trust; s->changed = changed; s->user = user;
    pthread_mutex_init(&s->mu, NULL);
    pthread_condattr_t attr;
    pthread_condattr_init(&attr);
    pthread_condattr_setclock(&attr, CLOCK_MONOTONIC);
    pthread_cond_init(&s->cond, &attr);
    pthread_condattr_destroy(&attr);
    gd_server_entry_t tmp[GD_SERVERS_MAX];
    s->count = gd_servers_read_file(tmp);
    for (size_t i = 0; i < s->count; ++i) s->items[i].e = tmp[i];
    if (n) {
        tr_nearby_friends_t *f = tr_nearby_friends_of(n);
        if (f) s->friends_stamp = tr_nearby_friends_stamp(f);
        tr_nearby_friend_servers_hook(n, card_get_cb, card_got_cb, s);
    }
    return s;
}

void gd_servers_free(gd_servers_t *s) {
    if (!s) return;
    if (s->n) tr_nearby_friend_servers_hook(s->n, NULL, NULL, NULL);
    free(s->wait_reply);
    for (size_t i = 0; i < s->count; ++i) lo_wipe(s->items[i].e.code, sizeof(s->items[i].e.code));
    pthread_cond_destroy(&s->cond);
    pthread_mutex_destroy(&s->mu);
    free(s);
}

static bool present(const gd_masters_t *m, const char *id, const char *url) {
    for (size_t i = 0; i < m->count; ++i)
        if (strcmp(m->m[i].id, id) == 0 || strcmp(m->m[i].signal_url, url) == 0) return true;
    return false;
}

void gd_servers_order(gd_servers_t *s, const gd_masters_t *base, gd_masters_t *out) {
    memset(out, 0, sizeof(*out));
    if (s) {
        pthread_mutex_lock(&s->mu);
        for (int pass = 0; pass < 2; ++pass) {
            for (size_t i = 0; i < s->count && out->count < GD_MASTERS_MAX; ++i) {
                const gd_server_entry_t *e = &s->items[i].e;
                if ((pass == 0) != (e->by[0] == '\0') || present(out, e->id, e->signal_url)) continue;
                gd_master_t *m = &out->m[out->count++];
                snprintf(m->id, sizeof(m->id), "%s", e->id);
                snprintf(m->signal_url, sizeof(m->signal_url), "%s", e->signal_url);
                snprintf(m->api_url, sizeof(m->api_url), "%s", e->api_url);
                snprintf(m->region, sizeof(m->region), "%s", e->region);
                m->tier = 0;
            }
        }
        pthread_mutex_unlock(&s->mu);
    }
    for (size_t i = 0; base && i < base->count && out->count < GD_MASTERS_MAX; ++i)
        if (!present(out, base->m[i].id, base->m[i].signal_url)) out->m[out->count++] = base->m[i];
}

bool gd_servers_code(gd_servers_t *s, const char *url, char out[GD_SERVER_CODE_MAX + 1]) {
    if (!s || !out) return false;
    pthread_mutex_lock(&s->mu);
    srv_slot_t *it = find_url(s, url);
    bool has = it && it->e.code[0];
    snprintf(out, GD_SERVER_CODE_MAX + 1, "%s", has ? it->e.code : "");
    pthread_mutex_unlock(&s->mu);
    return has;
}

bool gd_servers_is_private(gd_servers_t *s, const char *url, int64_t now_ms) {
    if (!s) return false;
    pthread_mutex_lock(&s->mu);
    srv_slot_t *it = find_url(s, url);
    bool p = it && it->priv && now_ms < it->retry_ms;
    pthread_mutex_unlock(&s->mu);
    return p;
}

void gd_servers_mark_private(gd_servers_t *s, const char *url, int64_t now_ms) {
    if (!s || !url) return;
    pthread_mutex_lock(&s->mu);
    srv_slot_t *it = find_url(s, url);
    if (it) { it->priv = true; it->up = false; it->retry_ms = now_ms + GD_SERVER_RETRY_MS; }
    pthread_mutex_unlock(&s->mu);
    if (s->changed) s->changed(s->user);
}

void gd_servers_on_welcome(gd_servers_t *s, const char *url, const char *role, const char *region) {
    if (!s || !url) return;
    bool notify = false;
    pthread_mutex_lock(&s->mu);
    srv_slot_t *it = find_url(s, url);
    if (it) {
        it->priv = false; it->retry_ms = 0; it->up = true;
        snprintf(it->role, sizeof(it->role), "%s", role ? role : "");
        if (region && gd_login_is_slug(region)) snprintf(it->e.region, sizeof(it->e.region), "%s", region);
        if (it->e.code[0]) { lo_wipe(it->e.code, sizeof(it->e.code)); save_locked(s); }
        if (strcmp(it->role, "owner") == 0 || strcmp(it->role, "own") == 0) it->need_people = true;
        notify = true;
    }
    pthread_mutex_unlock(&s->mu);
    if (notify && s->changed) s->changed(s->user);
}

void gd_servers_on_down(gd_servers_t *s, const char *url) {
    if (!s || !url) return;
    pthread_mutex_lock(&s->mu);
    srv_slot_t *it = find_url(s, url);
    if (it) it->up = false;
    pthread_mutex_unlock(&s->mu);
}

void gd_servers_on_msg(gd_servers_t *s, const char *url, const char *type, const tr_jv_t *msg, const char *raw, size_t len) {
    (void)msg;
    if (!s || !url || !type || !raw) return;
    pthread_mutex_lock(&s->mu);
    if (s->waiting && strcmp(s->wait_url, url) == 0 && (strcmp(type, s->wait_type) == 0 || strcmp(type, "error") == 0)) {
        free(s->wait_reply);
        if ((s->wait_reply = malloc(len + 1))) {
            memcpy(s->wait_reply, raw, len); s->wait_reply[len] = '\0';
            s->wait_len = len; s->wait_err = strcmp(type, "error") == 0;
        }
        s->waiting = false;
        pthread_cond_broadcast(&s->cond);
    }
    pthread_mutex_unlock(&s->mu);
}

static int cmp_id(const void *a, const void *b) { return strcmp((const char *)a, (const char *)b); }
static size_t dedup_sort(char (*arr)[33], size_t n) {
    if (n > 1) qsort(arr, n, 33, cmp_id);
    size_t out = 0;
    for (size_t i = 0; i < n; ++i)
        if (!out || strcmp(arr[out - 1], arr[i]) != 0) memcpy(arr[out++], arr[i], 33);
    return out;
}

bool gd_servers_take_people_set(gd_servers_t *s, const char *url, int64_t now_ms, char *out, size_t cap, size_t *out_len) {
    if (!s || !url || !s->n) return false;
    bool fr_on = false, need = false, ok = false;
    int64_t last_ms = 0; uint64_t last_h = 0;
    pthread_mutex_lock(&s->mu);
    srv_slot_t *it = find_url(s, url);
    if (it && it->up && (strcmp(it->role, "owner") == 0 || strcmp(it->role, "own") == 0)) {
        ok = true; fr_on = it->e.friends; need = it->need_people;
        last_ms = it->last_people_ms; last_h = it->last_people_hash;
    }
    pthread_mutex_unlock(&s->mu);
    if (!ok || (last_ms && now_ms - last_ms < GD_PEOPLE_EVERY_MS)) return false;
    char own[64][33], (*fr)[33] = calloc(512, 33);
    size_t n_own = 0, n_fr = 0;
    snprintf(own[n_own++], 33, "%s", s->n->identity.id);
    tr_nearby_paired_t *paired = s->trust ? calloc(TR_NEARBY_PAIRED_MAX, sizeof(*paired)) : NULL;
    size_t pc = paired ? tr_nearby_trust_list(s->trust, paired) : 0;
    for (size_t i = 0; i < pc && n_own < 64; ++i) snprintf(own[n_own++], 33, "%s", paired[i].id);
    free(paired);
    n_own = dedup_sort(own, n_own);
    if (fr_on && fr) {
        tr_nearby_friends_t *ft = tr_nearby_friends_of(s->n);
        tr_nearby_friend_t *fl = ft ? calloc(TR_NEARBY_FRIENDS_MAX, sizeof(*fl)) : NULL;
        size_t fc = fl ? tr_nearby_friends_list(ft, fl) : 0;
        for (size_t i = 0; i < fc && n_fr < 512; ++i) {
            snprintf(fr[n_fr++], 33, "%s", fl[i].id);
            for (size_t k = 0; fl[i].card && k < fl[i].card->count && n_fr < 512; ++k)
                snprintf(fr[n_fr++], 33, "%s", fl[i].card->devices[k]);
        }
        if (fl) tr_nearby_friends_list_free(fl, fc);
        free(fl);
        n_fr = dedup_sort(fr, n_fr);
    }
    uint64_t h = 1469598103934665603ULL;
    for (size_t i = 0; i < n_own; ++i) for (const char *p = own[i]; *p; ++p) h = (h ^ (uint8_t)*p) * 1099511628211ULL;
    h ^= 0xff;
    for (size_t i = 0; i < n_fr; ++i) for (const char *p = fr[i]; *p; ++p) h = (h ^ (uint8_t)*p) * 1099511628211ULL;
    if (!need && h == last_h) { free(fr); return false; }
    tr_jb_t jb; tr_jb_init(&jb, 1024); tr_jb_obj_begin(&jb);
    tr_jb_kv_str(&jb, "type", "people_set");
    tr_jb_kv_arr_begin(&jb, "own");
    for (size_t i = 0; i < n_own; ++i) tr_jb_str(&jb, own[i]);
    tr_jb_arr_end(&jb);
    tr_jb_kv_arr_begin(&jb, "friends");
    for (size_t i = 0; i < n_fr; ++i) tr_jb_str(&jb, fr[i]);
    tr_jb_arr_end(&jb); tr_jb_obj_end(&jb);
    free(fr);
    size_t jlen = 0; char *json = tr_jb_take(&jb, &jlen);
    bool fit = json && jlen < cap;
    if (fit) {
        memcpy(out, json, jlen + 1);
        if (out_len) *out_len = jlen;
        pthread_mutex_lock(&s->mu);
        if ((it = find_url(s, url))) { it->need_people = false; it->last_people_ms = now_ms; it->last_people_hash = h; }
        pthread_mutex_unlock(&s->mu);
    }
    free(json);
    return fit;
}

void gd_servers_prune_friends(gd_servers_t *s) {
    tr_nearby_friends_t *ft = s && s->n ? tr_nearby_friends_of(s->n) : NULL;
    if (!ft) return;
    uint64_t stamp = tr_nearby_friends_stamp(ft);
    pthread_mutex_lock(&s->mu);
    bool diff = false;
    if (stamp != s->friends_stamp) {
        s->friends_stamp = stamp;
        size_t kept = 0;
        for (size_t i = 0; i < s->count; ++i) {
            if (s->items[i].e.by[0] && !tr_nearby_friends_find(ft, s->items[i].e.by, NULL)) diff = true;
            else s->items[kept++] = s->items[i];
        }
        s->count = kept;
        if (diff) { save_locked(s); s->list_changed = true; }
    }
    pthread_mutex_unlock(&s->mu);
    if (diff && s->changed) s->changed(s->user);
}

bool gd_servers_has_change(gd_servers_t *s) {
    if (!s) return false;
    pthread_mutex_lock(&s->mu);
    bool c = s->list_changed; s->list_changed = false;
    pthread_mutex_unlock(&s->mu);
    return c;
}

bool gd_servers_find_url(gd_servers_t *s, const char *id, char out_url[256]) {
    if (!s || !id || !out_url) return false;
    pthread_mutex_lock(&s->mu);
    srv_slot_t *it = find_id(s, id);
    if (it) snprintf(out_url, 256, "%s", it->e.signal_url);
    pthread_mutex_unlock(&s->mu);
    return it != NULL;
}

void gd_servers_state(gd_servers_t *s, tr_jb_t *jb) {
    tr_jb_kv_arr_begin(jb, "servers");
    if (s) {
        pthread_mutex_lock(&s->mu);
        for (size_t i = 0; i < s->count; ++i) {
            const srv_slot_t *it = &s->items[i];
            tr_jb_obj_begin(jb);
            tr_jb_kv_str(jb, "id", it->e.id); tr_jb_kv_str(jb, "url", it->e.signal_url);
            tr_jb_kv_str(jb, "apiUrl", it->e.api_url); tr_jb_kv_str(jb, "region", it->e.region);
            tr_jb_kv_str(jb, "by", it->e.by); tr_jb_kv_bool(jb, "friends", it->e.friends);
            tr_jb_kv_str(jb, "role", it->role);
            tr_jb_kv_str(jb, "state", it->priv ? "private" : it->up ? "up" : "off");
            tr_jb_kv_int(jb, "retryAt", it->retry_ms);
            tr_jb_obj_end(jb);
        }
        pthread_mutex_unlock(&s->mu);
    }
    tr_jb_arr_end(jb);
}

int gd_servers_add(gd_servers_t *s, const char *link, tr_jb_t *out, char *err, size_t cap) {
    gd_server_entry_t e;
    if (!gd_servers_parse_link(link, &e)) { snprintf(err, cap, "Invalid or private server link."); return 400; }
    pthread_mutex_lock(&s->mu);
    srv_slot_t *it = find_url(s, e.signal_url);
    if (it) {
        it->priv = false; it->retry_ms = 0; it->e.by[0] = '\0';
        if (e.code[0]) snprintf(it->e.code, sizeof(it->e.code), "%s", e.code);
    } else if (s->count >= GD_SERVERS_MAX) {
        pthread_mutex_unlock(&s->mu); snprintf(err, cap, "At most 8 servers are supported."); return 409;
    } else s->items[s->count++] = (srv_slot_t){.e = e};
    save_locked(s); s->list_changed = true;
    pthread_mutex_unlock(&s->mu);
    tr_jb_obj_begin(out); tr_jb_kv_str(out, "id", e.id); tr_jb_obj_end(out);
    if (s->changed) s->changed(s->user);
    return 200;
}

int gd_servers_remove(gd_servers_t *s, const char *id, char *err, size_t cap) {
    pthread_mutex_lock(&s->mu);
    bool found = false; size_t kept = 0;
    for (size_t i = 0; i < s->count; ++i) {
        if (strcmp(s->items[i].e.id, id) == 0) { lo_wipe(s->items[i].e.code, sizeof(s->items[i].e.code)); found = true; }
        else s->items[kept++] = s->items[i];
    }
    s->count = kept;
    if (found) { save_locked(s); s->list_changed = true; }
    pthread_mutex_unlock(&s->mu);
    if (!found) { snprintf(err, cap, "Server not found."); return 404; }
    if (s->changed) s->changed(s->user);
    return 200;
}

int gd_servers_set_friends(gd_servers_t *s, const char *id, bool on, char *err, size_t cap) {
    pthread_mutex_lock(&s->mu);
    srv_slot_t *it = find_id(s, id);
    if (it && !it->e.by[0]) { it->e.friends = on; it->need_people = true; it->last_people_ms = 0; save_locked(s); }
    else it = NULL;
    pthread_mutex_unlock(&s->mu);
    if (!it) { snprintf(err, cap, "Server not found."); return 404; }
    if (s->changed) s->changed(s->user);
    return 200;
}

int gd_servers_cmd(gd_servers_t *s, const char *action, const tr_jv_t *body, tr_jb_t *out, char *err, size_t cap,
                   gd_servers_send_fn send_to, void *send_user) {
    char url[256];
    if (!gd_servers_find_url(s, tr_jv_str(tr_jv_get(body, "id"), ""), url)) { snprintf(err, cap, "Server not found."); return 404; }
    const char *wt = NULL;
    tr_jb_t jb; tr_jb_init(&jb, 256); tr_jb_obj_begin(&jb);
    if (strcmp(action, "server-people") == 0) { tr_jb_kv_str(&jb, "type", "people"); wt = "people"; }
    else if (strcmp(action, "server-invite") == 0) {
        int64_t uses = tr_jv_i64(tr_jv_get(body, "uses"), 1), days = tr_jv_i64(tr_jv_get(body, "days"), 7);
        if (uses < 1 || uses > 50 || days < 1 || days > 90) { tr_jb_free(&jb); snprintf(err, cap, "Invalid invite limits."); return 400; }
        tr_jb_kv_str(&jb, "type", "invite"); tr_jb_kv_int(&jb, "uses", uses); tr_jb_kv_int(&jb, "days", days); wt = "invite";
    } else if (strcmp(action, "server-uninvite") == 0) {
        const char *code = tr_jv_str(tr_jv_get(body, "code"), "");
        if (!code[0] || strlen(code) > 64) { tr_jb_free(&jb); snprintf(err, cap, "Invalid invite code."); return 400; }
        tr_jb_kv_str(&jb, "type", "uninvite"); tr_jb_kv_str(&jb, "code", code);
    } else if (strcmp(action, "server-drop") == 0) {
        const char *dev = tr_jv_str(tr_jv_get(body, "device"), "");
        if (strlen(dev) != 32) { tr_jb_free(&jb); snprintf(err, cap, "Invalid device id."); return 400; }
        tr_jb_kv_str(&jb, "type", "remove"); tr_jb_kv_str(&jb, "device", dev);
    } else { tr_jb_free(&jb); snprintf(err, cap, "Endpoint not implemented"); return 404; }
    tr_jb_obj_end(&jb);
    size_t len = 0; char *json = tr_jb_take(&jb, &len);
    if (!json) return 500;
    if (wt) {
        pthread_mutex_lock(&s->mu); free(s->wait_reply); s->wait_reply = NULL; s->wait_len = 0; s->wait_err = false;
        s->waiting = true; snprintf(s->wait_url, sizeof(s->wait_url), "%s", url); snprintf(s->wait_type, sizeof(s->wait_type), "%s", wt);
        pthread_mutex_unlock(&s->mu);
    }
    bool sent = send_to && send_to(send_user, url, json, len); free(json);
    if (!sent) {
        if (wt) { pthread_mutex_lock(&s->mu); s->waiting = false; pthread_mutex_unlock(&s->mu); }
        snprintf(err, cap, "Server is not connected."); return 409;
    }
    if (!wt) return 200;
    int status = 504;
    pthread_mutex_lock(&s->mu);
    for (int64_t end = tr_nearby_now_ms() + CMD_WAIT_MS; s->waiting && tr_nearby_now_ms() < end;) {
        struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
        ts.tv_nsec += 100000000; ts.tv_sec += ts.tv_nsec / 1000000000; ts.tv_nsec %= 1000000000;
        (void)pthread_cond_timedwait(&s->cond, &s->mu, &ts);
    }
    if (!s->waiting && s->wait_reply) {
        if (s->wait_err) {
            tr_jv_t *v = tr_json_parse(s->wait_reply, s->wait_len);
            snprintf(err, cap, "%s", tr_jv_str(tr_jv_get(v, "error"), "Refused.")); tr_json_free(v); status = 403;
        } else {
            tr_jb_free(out); tr_jb_init(out, s->wait_len + 1);
            if (out->buf && out->cap > s->wait_len) { memcpy(out->buf, s->wait_reply, s->wait_len + 1); out->len = s->wait_len; status = 200; }
            else status = 500;
        }
    } else { s->waiting = false; snprintf(err, cap, "Server did not answer."); }
    free(s->wait_reply); s->wait_reply = NULL;
    pthread_mutex_unlock(&s->mu);
    return status;
}
