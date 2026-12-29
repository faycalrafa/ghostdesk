/* The settings file internet.json, the switch, what the hub page sees and does, and the object's
 * life. */
#define TR_NEARBY_INTERNAL
#define GD_NET_INTERNAL
#include "gd_dir.h"
#include "gd_net.h"

#include "tr_settings.h"

#include <errno.h>
#include <openssl/crypto.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>
#include <unistd.h>

#define FIND_MS 18000

static const char *const k_relays[] = {"wss://relay.damus.io", "wss://nos.lol", "wss://relay.primal.net",
                                       "wss://nostr.mom", "wss://offchain.pub"};
size_t gd_net_relay_count(const struct gd_net *net) {
    if (net->relay_count) return net->relay_count;
    return gd_net_test_servers() ? 0 : sizeof(k_relays) / sizeof(k_relays[0]); /* a test never uses the real ones */
}

const char *gd_net_relay(const struct gd_net *net, size_t i) { return net->relay_count ? net->relays[i] : k_relays[i]; }

/* ---- the settings file ---- */

bool gd_net_file(const char *name, char out[1024]) {
    char dir[640];
    if (!tr_settings_config_dir(dir, sizeof(dir))) return false;
    snprintf(out, 1024, "%s/%s", dir, name);
    return true;
}

void gd_net_save(const struct gd_net *net) {
    char path[1024];
    tr_jb_t jb;
    tr_jb_init(&jb, 512);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_bool(&jb, "on", net->on);
    tr_jb_kv_arr_begin(&jb, "relays");
    for (size_t i = 0; i < net->relay_count; ++i) tr_jb_str(&jb, net->relays[i]);
    tr_jb_arr_end(&jb);
    tr_jb_kv_int(&jb, "mailSeen", net->mail_seen);
    tr_jb_obj_end(&jb);
    size_t len = 0;
    char *json = tr_jb_take(&jb, &len);
    if (json && gd_net_file("internet.json", path)) (void)tr_settings_write_atomic_0600(path, json, len);
    free(json);
}

void gd_net_load_nodes(struct gd_net *net) {
    char path[1024], line[64];
    FILE *f = gd_net_file("dht-nodes", path) ? fopen(path, "r") : NULL;
    for (int i = 0; f && i < LO_DHT_SAVE_MAX && fgets(line, sizeof(line), f); ++i) {
        unsigned b[5];
        if (sscanf(line, "%3u.%3u.%3u.%3u:%5u", &b[0], &b[1], &b[2], &b[3], &b[4]) != 5) continue;
        lo_addr_t a = {.ip = {(uint8_t)b[0], (uint8_t)b[1], (uint8_t)b[2], (uint8_t)b[3]}, .port = (uint16_t)b[4]};
        lo_net_dht_add(net->lo, &a);
    }
    if (f) fclose(f);
}

void gd_net_save_nodes(struct gd_net *net) {
    lo_addr_t good[LO_DHT_SAVE_MAX];
    size_t count = net->lo ? lo_net_dht_good(net->lo, good, LO_DHT_SAVE_MAX) : 0;
    char path[1024], text[LO_DHT_SAVE_MAX * 24];
    size_t len = 0;
    for (size_t i = 0; i < count; ++i) {
        len += (size_t)snprintf(text + len, sizeof(text) - len, "%u.%u.%u.%u:%u\n", good[i].ip[0], good[i].ip[1],
                                good[i].ip[2], good[i].ip[3], good[i].port);
    }
    if (count && gd_net_file("dht-nodes", path)) (void)tr_settings_write_atomic_0600(path, text, len);
}

static tr_jv_t *read_file(const char *path) {
    char text[4096];
    FILE *f = fopen(path, "r");
    size_t len = f ? fread(text, 1, sizeof(text), f) : 0;
    if (f) fclose(f);
    return len ? tr_json_parse(text, len) : NULL;
}

static bool set_relays(struct gd_net *net, const tr_jv_t *list) {
    char relays[NET_RELAY_LIST][NET_URL_CAP];
    size_t count = 0;
    for (size_t i = 0; i < tr_jv_len(list); ++i) {
        const char *url = tr_jv_str(tr_jv_at(list, i), "");
        if (count == NET_RELAY_LIST || !gd_net_relay_url(url)) return false;
        snprintf(relays[count++], NET_URL_CAP, "%s", url);
    }
    memcpy(net->relays, relays, sizeof(relays));
    net->relay_count = count;
    return true;
}

static void load(struct gd_net *net) {
    char path[1024];
    bool known = gd_net_file("internet.json", path);
    tr_jv_t *v = known ? read_file(path) : NULL;
    /* No file: on. A stored "off" stays, and a file that cannot be read counts as off. */
    const tr_jv_t *on = tr_jv_get(v, "on");
    if (tr_jv_is_obj(v)) net->on = on ? tr_jv_is_bool(on) && tr_jv_bool(on, false) : true;
    else net->on = known && access(path, F_OK) != 0 && errno == ENOENT;
    (void)set_relays(net, tr_jv_get(v, "relays"));
    net->mail_seen = tr_jv_i64(tr_jv_get(v, "mailSeen"), 0);
    tr_json_free(v);
}

/* ---- state and actions ---- */

void gd_net_state(void *self, tr_jb_t *jb) {
    static const char *const states[] = {"off", "starting", "ready", "offline"};
    static const char *const nats[] = {"", "steady", "changing"};
    struct gd_net *net = self;
    pthread_mutex_lock(&net->mu);
    size_t relays = 0, good = 0;
    for (size_t i = 0; i < net->ws_count; ++i) relays += gd_net_ws_open(net->ws[i]);
    const char *nat = "";
    if (net->active) {
        lo_addr_t a;
        good = lo_net_dht_good(net->lo, &a, 1);
        nat = nats[lo_net_nat(net->lo)];
        if (lo_net_outside(net->lo, &a)) {
            for (size_t i = 0; i < net->local_count; ++i) {
                if (memcmp(a.ip, &net->local[i], 4) == 0) nat = "open";
            }
        }
    }
    tr_jb_kv_bool(jb, "on", net->on);
    tr_jb_kv_str(jb, "state", states[gd_net_state_of(net, tr_nearby_now_ms())]);
    tr_jb_kv_int(jb, "relays", (int64_t)relays);
    tr_jb_kv_bool(jb, "dht", good > 0);
    tr_jb_kv_str(jb, "nat", nat); /* "": not known yet */
    tr_jb_kv_arr_begin(jb, "relayList");
    size_t count = net->relay_count ? net->relay_count : sizeof(k_relays) / sizeof(k_relays[0]);
    for (size_t i = 0; i < count; ++i) tr_jb_str(jb, gd_net_relay(net, i));
    tr_jb_arr_end(jb);
    pthread_mutex_unlock(&net->mu);
    gd_dir_state(net->dir, jb);
}

static int fail(int status, const char *why, char *err, size_t cap) {
    snprintf(err, cap, "%s", why);
    return status;
}

static int set(struct gd_net *net, const tr_jv_t *body, char *err, size_t cap) {
    const tr_jv_t *on = tr_jv_get(body, "on"), *relays = tr_jv_get(body, "relays");
    if ((on && !tr_jv_is_bool(on)) || (relays && !tr_jv_is_arr(relays)) || (!on && !relays)) {
        return fail(400, "Invalid request.", err, cap);
    }
    pthread_mutex_lock(&net->mu);
    int status = relays && !set_relays(net, relays) ? fail(400, "This is not a relay address.", err, cap) : 200;
    if (status == 200) {
        if (on) net->on = tr_jv_bool(on, false);
        gd_net_save(net);
        if (relays) gd_net_deactivate(net); /* the thread starts again with the new list */
        net->news = true;
    }
    pthread_mutex_unlock(&net->mu);
    gd_net_wake(net);
    gd_dir_wake(net->dir);
    return status;
}

/* 16 hex digits, with or without dashes. */
static bool code_of(const char *in, char out[17]) {
    size_t n = 0;
    for (; *in; ++in) {
        char c = *in >= 'A' && *in <= 'F' ? (char)(*in - 'A' + 'a') : *in;
        if (c == '-' || c == ' ') continue;
        if (n == 16 || !((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
        out[n++] = c;
    }
    out[n] = '\0';
    return n == 16;
}

/* Waits for the search, at most FIND_MS. */
static int find(struct gd_net *net, const tr_jv_t *body, tr_jb_t *out, char *err, size_t cap) {
    char code[17], user[TR_NEARBY_USER_CAP];
    if (!tr_nearby_user_clean(tr_jv_str(tr_jv_get(body, "user"), ""), user) ||
        !code_of(tr_jv_str(tr_jv_get(body, "code"), ""), code)) {
        return fail(400, "Enter a username and a device code.", err, cap);
    }
    char own[TR_NEARBY_USER_CAP] = "";
    tr_nearby_trust_user(net->trust, own);
    if (!own[0]) return fail(409, "Set a username and passkey first.", err, cap);
    static const char nobody[] = "Nobody was found under this name and code. They must have \"Reach me over the "
                                 "internet\" on.";
    pthread_mutex_lock(&net->mu);
    if (!net->on) {
        pthread_mutex_unlock(&net->mu);
        return fail(409, "Turn on \"Reach me over the internet\" first.", err, cap);
    }
    net_target_t *t = gd_net_target_search(net, user, code, NULL);
    gd_net_wake(net);
    int64_t end = tr_nearby_now_ms() + FIND_MS;
    while (t && !t->found && t->used && tr_nearby_now_ms() < end) {
        struct timespec ts;
        clock_gettime(CLOCK_MONOTONIC, &ts);
        ts.tv_nsec += 100 * 1000000;
        ts.tv_sec += ts.tv_nsec / 1000000000;
        ts.tv_nsec %= 1000000000;
        (void)pthread_cond_timedwait(&net->cond, &net->mu, &ts);
    }
    int status = 200;
    if (t && t->used && (t->found > 0 || (!t->found && t->has_record))) {
        tr_jb_obj_begin(out);
        tr_jb_kv_obj_begin(out, "found");
        tr_jb_kv_str(out, "id", t->id);
        tr_jb_kv_str(out, "name", t->name[0] ? t->name : user);
        tr_jb_kv_str(out, "user", user);
        tr_jb_obj_end(out);
        tr_jb_obj_end(out);
    } else {
        status = fail(404, nobody, err, cap);
    }
    pthread_mutex_unlock(&net->mu);
    return status;
}

int gd_net_action(void *self, const char *action, const tr_jv_t *body, tr_jb_t *out, char *err, size_t cap) {
    struct gd_net *net = self;
    if (strcmp(action, "set") == 0) return set(net, body, err, cap);
    if (strcmp(action, "find") == 0) return find(net, body, out, err, cap);
    if (strcmp(action, "code") == 0) return gd_net_code(net, out, err, cap);
    if (strcmp(action, "open") == 0) return gd_net_open(net, body, out, err, cap);
    return fail(404, "Endpoint not implemented", err, cap);
}
/* ---- life ---- */

gd_net_t *gd_net_new(tr_nearby_t *n, tr_nearby_trust_t *trust, void (*changed)(void *user), void *user) {
    struct gd_net *net = n && trust ? calloc(1, sizeof(*net)) : NULL;
    if (!net || (net->wake_fd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK)) < 0) {
        free(net);
        return NULL;
    }
    net->n = n;
    net->trust = trust;
    net->changed = changed;
    net->user = user;
    net->udp = -1;
    pthread_mutex_init(&net->mu, NULL);
    pthread_condattr_t attr;
    pthread_condattr_init(&attr);
    pthread_condattr_setclock(&attr, CLOCK_MONOTONIC);
    pthread_cond_init(&net->cond, &attr);
    pthread_condattr_destroy(&attr);
    load(net);
    net->dir = gd_dir_new(net, n, changed, user);
    if (!tr_nearby_spawn(n, gd_net_main, net)) fprintf(stderr, "Internet: no thread\n");
    return net;
}

void gd_net_free(gd_net_t *net) {
    if (!net) return;
    gd_dir_free(net->dir);
    net->dir = NULL;
    gd_net_deactivate(net);
    for (size_t i = 0; i < NET_QUEUE; ++i) free(net->inbox[i].data);
    lo_wipe(&net->own, sizeof(net->own));
    lo_wipe(net->target, sizeof(net->target));
    close(net->wake_fd);
    pthread_cond_destroy(&net->cond);
    pthread_mutex_destroy(&net->mu);
    free(net);
}

void gd_net_hooks(gd_net_t *net, gd_net_mail_fn mail, gd_net_done_fn done, void *user) {
    pthread_mutex_lock(&net->mu);
    net->mail = mail;
    net->done = done;
    net->hook_user = user;
    pthread_mutex_unlock(&net->mu);
}

bool gd_net_on(gd_net_t *net) {
    if (!net) return false;
    pthread_mutex_lock(&net->mu);
    char user[TR_NEARBY_USER_CAP] = "";
    if (net->on) tr_nearby_trust_user(net->trust, user);
    bool on = user[0] != '\0';
    pthread_mutex_unlock(&net->mu);
    return on;
}

gd_dir_t *gd_net_dir(gd_net_t *net) { return net ? net->dir : NULL; }

bool gd_net_outside(gd_net_t *net, uint8_t ip[4], uint16_t *port) {
    if (!net) return false;
    pthread_mutex_lock(&net->mu);
    lo_addr_t a = {0};
    bool ok = net->active && net->lo && lo_net_outside(net->lo, &a);
    pthread_mutex_unlock(&net->mu);
    if (ok) {
        if (ip) memcpy(ip, a.ip, 4);
        if (port) *port = a.port;
    }
    return ok;
}

