/* Master list parsing, ordering and cache persistence (contract R16). */

#define GD_NET_INTERNAL
#include "gd_masters.h"

#include "gd_masters_list.h"
#include "gd_net.h"
#include "gd_servers.h"
#include "tr_json.h"
#include "tr_settings.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bool is_slug(const char *s) {
    if (!s || !s[0]) return false;
    size_t n = 0;
    for (; s[n]; ++n) {
        char c = s[n];
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-')) return false;
    }
    return n <= 32;
}

static bool valid_signal_url(const char *url) {
    /* gd_net_relay_url checks wss://host[:port][/path] and rejects userinfo; forbid query/fragment too. */
    return gd_net_relay_url(url) && !strpbrk(url, "?#");
}

static bool valid_api_url(const char *url) {
    if (!url || strncmp(url, "https://", 8) != 0 || strlen(url) >= 256) return false;
    const char *p = url + 8;
    size_t len = strcspn(p, ":/");
    if (!len || strspn(p, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-") < len) return false;
    p += len;
    if (*p == ':') {
        char *end = NULL;
        long number = strtol(p + 1, &end, 10);
        if (end == p + 1 || number < 1 || number > 65535) return false;
        p = end;
    }
    return *p == '\0';
}

static tr_jv_t *parse_root(const char *json, size_t len) {
    if (!json || !len || len > GD_MASTERS_FILE_MAX) return NULL;
    tr_jv_t *root = tr_json_parse(json, len);
    const tr_jv_t *ver = tr_jv_get(root, "version");
    const tr_jv_t *arr = tr_jv_get(root, "masters");
    if (!tr_jv_is_obj(root) || !tr_jv_is_int(ver) || tr_jv_i64(ver, 0) != 1 || !tr_jv_is_arr(arr)) {
        tr_json_free(root);
        return NULL;
    }
    return root;
}

static bool parse_entry(const tr_jv_t *item, int tier, gd_master_t *e) {
    if (!tr_jv_is_obj(item)) return false;
    const tr_jv_t *id = tr_jv_get(item, "id");
    const tr_jv_t *sig = tr_jv_get(item, "signal_url");
    const tr_jv_t *api = tr_jv_get(item, "api_url");
    const tr_jv_t *reg = tr_jv_get(item, "region");
    if (!tr_jv_is_str(id) || !tr_jv_is_str(sig) || !tr_jv_is_str(api) || !tr_jv_is_str(reg)) return false;
    const char *id_s = tr_jv_str(id, "");
    const char *sig_s = tr_jv_str(sig, "");
    const char *api_s = tr_jv_str(api, "");
    const char *reg_s = tr_jv_str(reg, "");
    if (!is_slug(id_s) || !is_slug(reg_s) || !valid_signal_url(sig_s) || !valid_api_url(api_s)) return false;

    const tr_jv_t *lat_v = tr_jv_get(item, "lat");
    const tr_jv_t *lon_v = tr_jv_get(item, "lon");
    double lat = 0.0, lon = 0.0;
    bool placed = false;
    if (lat_v || lon_v) {
        if (!tr_jv_is_num(lat_v) || !tr_jv_is_num(lon_v)) return false;
        lat = tr_jv_num(lat_v, 0.0);
        lon = tr_jv_num(lon_v, 0.0);
        if (!isfinite(lat) || !isfinite(lon) || lat < -90.0 || lat > 90.0 || lon < -180.0 || lon > 180.0) return false;
        placed = true;
    }

    memset(e, 0, sizeof(*e));
    snprintf(e->id, sizeof(e->id), "%s", id_s);
    snprintf(e->signal_url, sizeof(e->signal_url), "%s", sig_s);
    snprintf(e->api_url, sizeof(e->api_url), "%s", api_s);
    snprintf(e->region, sizeof(e->region), "%s", reg_s);
    e->lat = lat;
    e->lon = lon;
    e->placed = placed;
    e->tier = tier;
    return true;
}

static bool already_present(const gd_masters_t *out, const gd_master_t *e) {
    for (size_t i = 0; i < out->count; ++i) {
        if (strcmp(out->m[i].id, e->id) == 0 || strcmp(out->m[i].signal_url, e->signal_url) == 0) return true;
    }
    return false;
}

size_t gd_masters_parse(const char *json, size_t len, int tier, gd_masters_t *out) {
    if (!out) return 0;
    tr_jv_t *root = parse_root(json, len);
    if (!root) return 0;
    const tr_jv_t *arr = tr_jv_get(root, "masters");
    size_t added = 0, n = tr_jv_len(arr);
    for (size_t i = 0; i < n && out->count < GD_MASTERS_MAX; ++i) {
        gd_master_t e;
        if (!parse_entry(tr_jv_at(arr, i), tier, &e) || already_present(out, &e)) continue;
        out->m[out->count++] = e;
        ++added;
    }
    tr_json_free(root);
    return added;
}

static size_t read_bounded(const char *path, char buf[GD_MASTERS_FILE_MAX + 1]) {
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    size_t n = fread(buf, 1, GD_MASTERS_FILE_MAX + 1, f);
    fclose(f);
    if (n > GD_MASTERS_FILE_MAX) return 0;
    buf[n] = '\0';
    return n;
}

void gd_masters_load(gd_masters_t *out) {
    if (!out) return;
    memset(out, 0, sizeof(*out));
    gd_server_entry_t srv[GD_SERVERS_MAX];
    size_t sc = gd_servers_read_file(srv);
    for (int pass = 0; pass < 2; ++pass) {
        for (size_t i = 0; i < sc && out->count < GD_MASTERS_MAX; ++i) {
            if ((pass == 0) != (srv[i].by[0] == '\0')) continue;
            gd_master_t e = {.tier = 0};
            snprintf(e.id, sizeof(e.id), "%s", srv[i].id);
            snprintf(e.signal_url, sizeof(e.signal_url), "%s", srv[i].signal_url);
            snprintf(e.api_url, sizeof(e.api_url), "%s", srv[i].api_url);
            snprintf(e.region, sizeof(e.region), "%s", srv[i].region);
            if (!already_present(out, &e)) out->m[out->count++] = e;
        }
    }
    char buf[GD_MASTERS_FILE_MAX + 1], path[1024];
#if defined(GHOSTDESK_TEST_HOOKS) || defined(TR_NEARBY_TEST_HOOKS)
    const char *env = getenv("GHOSTDESK_TEST_MASTERS");
    if (env && env[0]) {
        size_t n = read_bounded(env, buf);
        if (n) (void)gd_masters_parse(buf, n, 1, out);
    }
#else
    (void)gd_masters_parse(GD_MASTERS_BUILTIN, strlen(GD_MASTERS_BUILTIN), 1, out);
#endif
    if (gd_net_file("relay-masters.json", path)) {
        size_t n = read_bounded(path, buf);
        if (n) (void)gd_masters_parse(buf, n, 2, out);
    }
}

bool gd_masters_keep(const char *json, size_t len) {
    tr_jv_t *root = parse_root(json, len);
    if (!root) return false;
    tr_json_free(root);
    char path[1024];
    if (!gd_net_file("relay-masters.json", path)) return false;
    return tr_settings_write_atomic_0600(path, json, len);
}
