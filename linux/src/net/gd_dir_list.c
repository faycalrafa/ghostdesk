/* Directory queries, place hint from zoneinfo, distance probing and sorting (R16). */
#define TR_NEARBY_INTERNAL
#define GD_DIR_INTERNAL
#include "gd_dir.h"

#include <arpa/inet.h>
#include <ctype.h>
#include <math.h>
#include <openssl/rand.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#define PROBE_GAP_MS 100

static int64_t wall_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static bool parse_dms(const char *s, size_t len, bool is_lon, double *out) {
    size_t deg_len = is_lon ? 3 : 2;
    if (len != 1 + deg_len + 2 && len != 1 + deg_len + 4) return false;
    if (s[0] != '+' && s[0] != '-') return false;
    for (size_t i = 1; i < len; ++i) {
        if (!isdigit((unsigned char)s[i])) return false;
    }
    double deg = 0, min = 0, sec = 0;
    for (size_t i = 0; i < deg_len; ++i) deg = deg * 10 + (s[1 + i] - '0');
    min = (s[1 + deg_len] - '0') * 10 + (s[2 + deg_len] - '0');
    if (len == 1 + deg_len + 4) sec = (s[3 + deg_len] - '0') * 10 + (s[4 + deg_len] - '0');
    double v = deg + min / 60.0 + sec / 3600.0;
    if (s[0] == '-') v = -v;
    if (is_lon ? (v < -180.0 || v > 180.0) : (v < -90.0 || v > 90.0)) return false;
    *out = round(v);
    return true;
}

static bool parse_coords(const char *coords, double *lat, double *lon) {
    if (!coords || (coords[0] != '+' && coords[0] != '-')) return false;
    const char *second = coords + 1;
    while (*second && *second != '+' && *second != '-') ++second;
    if (!*second) return false;
    return parse_dms(coords, (size_t)(second - coords), false, lat) && parse_dms(second, strlen(second), true, lon);
}

static bool local_zone(char out[128]) {
    FILE *f = fopen("/etc/timezone", "r");
    bool got = f && fgets(out, 128, f) != NULL;
    if (f) fclose(f);
    if (got) {
        size_t len = strlen(out);
        while (len && isspace((unsigned char)out[len - 1])) out[--len] = '\0';
        if (len) return true;
    }
    char link[256];
    ssize_t n = readlink("/etc/localtime", link, sizeof(link) - 1);
    if (n <= 0) return false;
    link[n] = '\0';
    const char *pos = strstr(link, "zoneinfo/");
    if (!pos) return false;
    snprintf(out, 128, "%s", pos + 9);
    return out[0] != '\0';
}

void gd_dir_place_load(gd_dir_t *d) {
    char zone[128];
    if (!local_zone(zone)) return;
    FILE *f = fopen("/usr/share/zoneinfo/zone1970.tab", "r");
    if (!f) return;
    char line[512];
    while (fgets(line, sizeof(line), f)) {
        if (line[0] == '#' || line[0] == '\n') continue;
        char *t1 = strchr(line, '\t');
        char *t2 = t1 ? strchr(t1 + 1, '\t') : NULL;
        if (!t2) continue;
        char *t3 = strchr(t2 + 1, '\t');
        if (t3) *t3 = '\0';
        *t2 = '\0';
        char *tz = t2 + 1;
        size_t len = strlen(tz);
        while (len && isspace((unsigned char)tz[len - 1])) tz[--len] = '\0';
        if (strcmp(tz, zone) != 0) continue;
        double lat = 0, lon = 0;
        if (parse_coords(t1 + 1, &lat, &lon)) {
            d->lat = lat;
            d->lon = lon;
            d->placed = true;
        }
        break;
    }
    fclose(f);
}

void gd_dir_send_directory(gd_dir_t *d) {
    tr_jb_t jb;
    tr_jb_init(&jb, 128);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_str(&jb, "type", "directory");
    if (d->placed) {
        tr_jb_kv_int(&jb, "lat", (int64_t)d->lat);
        tr_jb_kv_int(&jb, "lon", (int64_t)d->lon);
    }
    tr_jb_obj_end(&jb);
    size_t len = 0;
    char *json = tr_jb_take(&jb, &len);
    if (json) (void)gd_dir_send_raw(d, json, len);
    free(json);
}

static bool parse_ep(const char *ep, lo_addr_t *out) {
    if (!ep || !ep[0] || strlen(ep) > 21) return false;
    const char *colon = strrchr(ep, ':');
    if (!colon || colon == ep || !colon[1]) return false;
    char host[20];
    size_t hlen = (size_t)(colon - ep);
    if (hlen >= sizeof(host)) return false;
    memcpy(host, ep, hlen);
    host[hlen] = '\0';
    struct in_addr in;
    if (inet_pton(AF_INET, host, &in) != 1) return false;
    char *end = NULL;
    long port = strtol(colon + 1, &end, 10);
    if (end == colon + 1 || *end != '\0' || port < 1 || port > 65535) return false;
    memcpy(out->ip, &in, 4);
    if (out->ip[0] == 0) return false;
    out->port = (uint16_t)port;
    return true;
}

static unsigned parse_caps(const tr_jv_t *arr) {
    unsigned caps = 0;
    for (size_t i = 0; i < tr_jv_len(arr); ++i) {
        const char *s = tr_jv_str(tr_jv_at(arr, i), "");
        if (strcmp(s, "stun") == 0) caps |= GD_DIR_CAP_STUN;
        else if (strcmp(s, "turn") == 0) caps |= GD_DIR_CAP_TURN;
        else if (strcmp(s, "cache_node") == 0) caps |= GD_DIR_CAP_CACHE;
    }
    return caps;
}

static size_t parse_nodes(gd_dir_t *d, const tr_jv_t *arr, bool need_ep, gd_dir_cand_t out[GD_DIR_MAX_NODES]) {
    if (!tr_jv_is_arr(arr)) return 0;
    size_t count = 0;
    for (size_t i = 0; i < tr_jv_len(arr) && count < GD_DIR_MAX_NODES; ++i) {
        const tr_jv_t *item = tr_jv_at(arr, i);
        if (!tr_jv_is_obj(item)) continue;
        const char *id = tr_jv_str(tr_jv_get(item, "node_id"), "");
        if (!id[0] || strlen(id) > 32 || strcmp(id, d->n->identity.id) == 0) continue;
        const char *ep = tr_jv_str(tr_jv_get(item, "endpoint"), "");
        lo_addr_t addr = {0};
        if (need_ep) {
            if (!parse_ep(ep, &addr)) continue;
        } else if (ep[0] && !parse_ep(ep, &addr)) {
            continue;
        }
        gd_dir_cand_t *c = &out[count++];
        memset(c, 0, sizeof(*c));
        snprintf(c->node.id, sizeof(c->node.id), "%s", id);
        snprintf(c->node.endpoint, sizeof(c->node.endpoint), "%s", ep);
        snprintf(c->node.region, sizeof(c->node.region), "%s", tr_jv_str(tr_jv_get(item, "region"), ""));
        c->node.caps = parse_caps(tr_jv_get(item, "capabilities"));
        int64_t load = tr_jv_i64(tr_jv_get(item, "active_allocations"), 0);
        c->node.load = load > 0 ? (uint32_t)load : 0;
        int64_t score = tr_jv_i64(tr_jv_get(item, "reliability"), 0);
        c->node.score = score < 0 ? 0 : (score > 100 ? 100 : (int)score);
        c->node.rtt = -1;
        c->addr = addr;
    }
    return count;
}

static void update_masters(gd_dir_t *d, const tr_jv_t *arr) {
    pthread_mutex_lock(&d->mu);
    for (size_t i = 0; i < d->masters.count; ++i) d->master_up[i] = (i == d->cur_idx);
    for (size_t i = 0; tr_jv_is_arr(arr) && i < tr_jv_len(arr); ++i) {
        const tr_jv_t *m = tr_jv_at(arr, i);
        const char *id = tr_jv_str(tr_jv_get(m, "id"), "");
        const char *sig = tr_jv_str(tr_jv_get(m, "signal_url"), "");
        const char *api = tr_jv_str(tr_jv_get(m, "api_url"), "");
        const char *reg = tr_jv_str(tr_jv_get(m, "region"), "");
        bool found = false;
        for (size_t k = 0; k < d->masters.count; ++k) {
            if (strcmp(d->masters.m[k].id, id) == 0) {
                d->master_up[k] = true;
                found = true;
                break;
            }
        }
        if (found || !id[0] || !sig[0] || !api[0] || d->masters.count >= GD_MASTERS_MAX) continue;
        if (strpbrk(id, "\"\\") || strpbrk(sig, "\"\\") || strpbrk(api, "\"\\") || strpbrk(reg, "\"\\")) continue;
        char doc[768];
        int dlen = snprintf(doc, sizeof(doc),
                            "{\"version\":1,\"masters\":[{\"id\":\"%s\",\"signal_url\":\"%s\","
                            "\"api_url\":\"%s\",\"region\":\"%s\"}]}",
                            id, sig, api, reg);
        size_t before = d->masters.count;
        if (dlen > 0 && (size_t)dlen < sizeof(doc) && gd_masters_parse(doc, (size_t)dlen, 3, &d->masters)) {
            d->master_up[before] = true;
        }
    }
    pthread_mutex_unlock(&d->mu);
}

static bool list_diff(const gd_dir_node_t *a, size_t na, const gd_dir_node_t *b, size_t nb) {
    if (na != nb) return true;
    for (size_t i = 0; i < na; ++i) {
        if (strcmp(a[i].id, b[i].id) != 0) return true;
        if ((a[i].rtt < 0) != (b[i].rtt < 0)) return true;
        if (a[i].rtt >= 0 && abs(a[i].rtt - b[i].rtt) >= 10) return true;
    }
    return false;
}

static void init_rank(lo_rank_t *r, const gd_dir_cand_t *c, bool use_addr) {
    memset(r, 0, sizeof(*r));
    snprintf(r->id, sizeof(r->id), "%s", c->node.id);
    if (use_addr) r->addr = c->addr;
    r->load = c->node.load;
    r->median = -1;
    for (int j = 0; j < LO_RANK_TRIES; ++j) r->rtt[j] = -1;
}

static void map_ranked(const lo_rank_t *ranked, const gd_dir_cand_t *cands, size_t n, gd_dir_node_t *out) {
    for (size_t i = 0; i < n; ++i) {
        for (size_t k = 0; k < n; ++k) {
            if (strcmp(ranked[i].id, cands[k].node.id) == 0) {
                out[i] = cands[k].node;
                out[i].rtt = ranked[i].median;
                break;
            }
        }
    }
}

static void finish_probe(gd_dir_t *d) {
    gd_dir_probe_t *p = &d->probe;
    lo_rank_sort(p->rrank, p->relay_n);
    lo_rank_sort(p->crank, p->cache_n);
    gd_dir_node_t nr[GD_DIR_MAX_NODES], nc[GD_DIR_MAX_NODES];
    map_ranked(p->rrank, p->relays, p->relay_n, nr);
    map_ranked(p->crank, p->caches, p->cache_n, nc);
    pthread_mutex_lock(&d->mu);
    bool diff = !d->dir_at_ms || list_diff(d->relays, d->relay_count, nr, p->relay_n) ||
                list_diff(d->caches, d->cache_count, nc, p->cache_n);
    memcpy(d->relays, nr, p->relay_n * sizeof(nr[0]));
    d->relay_count = p->relay_n;
    memcpy(d->caches, nc, p->cache_n * sizeof(nc[0]));
    d->cache_count = p->cache_n;
    d->dir_at_ms = wall_ms();
    if (diff) d->dirty = true;
    pthread_mutex_unlock(&d->mu);
    p->active = false;
}

void gd_dir_probe_clear(gd_dir_t *d) { memset(&d->probe, 0, sizeof(d->probe)); }

void gd_dir_list_reset(gd_dir_t *d) {
    gd_dir_probe_clear(d);
    pthread_mutex_lock(&d->mu);
    d->relay_count = d->cache_count = 0;
    d->dir_at_ms = 0;
    pthread_mutex_unlock(&d->mu);
}

void gd_dir_on_directory(gd_dir_t *d, const tr_jv_t *msg, int64_t now_ms) {
    update_masters(d, tr_jv_get(msg, "masters"));
    gd_dir_probe_t *p = &d->probe;
    memset(p, 0, sizeof(*p));
    p->relay_n = parse_nodes(d, tr_jv_get(msg, "relays"), true, p->relays);
    p->cache_n = parse_nodes(d, tr_jv_get(msg, "caches"), false, p->caches);
    for (size_t i = 0; i < p->relay_n; ++i) init_rank(&p->rrank[i], &p->relays[i], true);
    for (size_t i = 0; i < p->cache_n; ++i) init_rank(&p->crank[i], &p->caches[i], false);
    if (!p->relay_n && !p->cache_n) {
        finish_probe(d);
        return;
    }
    p->active = true;
    p->next_try_ms = now_ms;
    gd_dir_probe_tick(d, now_ms);
}

static void maybe_finish(gd_dir_t *d, int64_t now_ms) {
    gd_dir_probe_t *p = &d->probe;
    if (p->tries_sent == LO_RANK_TRIES && lo_rank_over(p->rrank, p->relay_n, now_ms) &&
        lo_rank_over(p->crank, p->cache_n, now_ms)) finish_probe(d);
}

void gd_dir_on_probe_ok(gd_dir_t *d, const tr_jv_t *msg, int64_t now_ms) {
    gd_dir_probe_t *p = &d->probe;
    if (!p->active) return;
    const char *id = tr_jv_str(tr_jv_get(msg, "node_id"), "");
    int64_t n = tr_jv_i64(tr_jv_get(msg, "n"), -1);
    if (!id[0] || n < 0 || n >= LO_RANK_TRIES) return;
    for (size_t i = 0; i < p->cache_n; ++i) {
        if (strcmp(p->crank[i].id, id) == 0) {
            (void)lo_rank_number(&p->crank[i], (int)n, now_ms);
            break;
        }
    }
    maybe_finish(d, now_ms);
}

void gd_dir_udp_read(gd_dir_t *d, int64_t now_ms) {
    uint8_t buf[2048];
    for (int i = 0; i < 64; ++i) {
        struct sockaddr_in from_in;
        socklen_t flen = sizeof(from_in);
        ssize_t n = recvfrom(d->udp, buf, sizeof(buf), MSG_DONTWAIT, (struct sockaddr *)&from_in, &flen);
        if (n <= 0) break;
        if (!d->probe.active) continue;
        lo_addr_t from = {.port = ntohs(from_in.sin_port)};
        memcpy(from.ip, &from_in.sin_addr, 4);
        (void)lo_rank_answer(d->probe.rrank, d->probe.relay_n, buf, (size_t)n, &from, now_ms);
    }
}

void gd_dir_probe_tick(gd_dir_t *d, int64_t now_ms) {
    gd_dir_probe_t *p = &d->probe;
    if (!p->active) return;
    if (p->tries_sent < LO_RANK_TRIES && now_ms >= p->next_try_ms) {
        int k = p->tries_sent++;
        p->next_try_ms = now_ms + PROBE_GAP_MS;
        for (size_t i = 0; i < p->relay_n; ++i) {
            uint8_t rnd[12], pkt[20];
            if (RAND_bytes(rnd, sizeof(rnd)) != 1) memset(rnd, (int)(i + k + 1), sizeof(rnd));
            size_t len = lo_rank_request(&p->rrank[i], k, rnd, now_ms, pkt);
            if (!len || d->udp < 0) continue;
            struct sockaddr_in to = {.sin_family = AF_INET, .sin_port = htons(p->rrank[i].addr.port)};
            memcpy(&to.sin_addr, p->rrank[i].addr.ip, 4);
            (void)sendto(d->udp, pkt, len, MSG_DONTWAIT | MSG_NOSIGNAL, (struct sockaddr *)&to, sizeof(to));
        }
        for (size_t i = 0; i < p->cache_n; ++i) {
            p->crank[i].sent[k] = now_ms;
            p->crank[i].rtt[k] = -1;
            char msg[128];
            int len = snprintf(msg, sizeof(msg), "{\"type\":\"probe\",\"node_id\":\"%s\",\"n\":%d}",
                               p->crank[i].id, k);
            if (len > 0) (void)gd_dir_send_raw(d, msg, (size_t)len);
        }
    }
    maybe_finish(d, now_ms);
}
