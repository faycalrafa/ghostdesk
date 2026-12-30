/* R16/R22 proof handshake, `enter`, `listen`, `post` framing and server link parsing. */
#include "gd_login.h"
#include "gd_servers.h"
#include "tr_settings.h"

#include <arpa/inet.h>
#include <ctype.h>
#include <openssl/evp.h>
#include <openssl/x509.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

void gd_login_init(gd_login_t *l) {
    memset(l, 0, sizeof(*l));
    l->state = GD_LOGIN_HELLO;
}

size_t gd_login_hello(char *out, size_t cap) {
    int n = snprintf(out, cap, "{\"type\":\"hello\",\"v\":1}");
    return n > 0 && (size_t)n < cap ? (size_t)n : 0;
}

bool gd_login_build_prove(const tr_nearby_identity_t *ident, const char *list_id, const char *nonce,
                          char *out, size_t cap, size_t *out_len) {
    if (!ident || !list_id || !nonce || strlen(nonce) != 64 || strspn(nonce, "0123456789abcdef") != 64) return false;
    /* Sign the id from our own list so no master can relay a proof to another. */
    char to_sign[160];
    int slen = snprintf(to_sign, sizeof(to_sign), "lightsout-master-v1\n%s\n%s", list_id, nonce);
    unsigned char *der = NULL, sig[128];
    int dlen = i2d_X509_PUBKEY(X509_get_X509_PUBKEY(ident->cert), &der);
    size_t sig_len = sizeof(sig);
    EVP_MD_CTX *md = EVP_MD_CTX_new();
    bool ok = slen > 0 && dlen == 91 && der[26] == 0x04 && md &&
              EVP_DigestSignInit(md, NULL, EVP_sha256(), NULL, ident->key) == 1 &&
              EVP_DigestSign(md, sig, &sig_len, (const unsigned char *)to_sign, (size_t)slen) == 1;
    EVP_MD_CTX_free(md);
    if (!ok) {
        OPENSSL_free(der);
        return false;
    }
    char key_b64[128], sig_b64[200];
    EVP_EncodeBlock((unsigned char *)key_b64, der + 26, 65);
    EVP_EncodeBlock((unsigned char *)sig_b64, sig, (int)sig_len);
    OPENSSL_free(der);
    tr_jb_t jb;
    tr_jb_init(&jb, 512);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_str(&jb, "type", "prove");
    tr_jb_kv_str(&jb, "device", ident->id);
    tr_jb_kv_str(&jb, "key", key_b64);
    tr_jb_kv_str(&jb, "sig", sig_b64);
    tr_jb_obj_end(&jb);
    size_t jlen = 0;
    char *json = tr_jb_take(&jb, &jlen);
    bool fit = json && jlen < cap;
    if (fit) {
        memcpy(out, json, jlen + 1);
        if (out_len) *out_len = jlen;
    }
    free(json);
    return fit;
}

bool gd_login_build_enter(const char *code, char *out, size_t cap, size_t *out_len) {
    if (!code || !code[0] || strlen(code) > 64) return false;
    tr_jb_t jb;
    tr_jb_init(&jb, 160);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_str(&jb, "type", "enter");
    tr_jb_kv_str(&jb, "code", code);
    tr_jb_obj_end(&jb);
    size_t jlen = 0;
    char *json = tr_jb_take(&jb, &jlen);
    bool fit = json && jlen < cap;
    if (fit) {
        memcpy(out, json, jlen + 1);
        if (out_len) *out_len = jlen;
    }
    free(json);
    return fit;
}

static void to_hex32(const uint8_t key[32], char out[65]) {
    static const char h[] = "0123456789abcdef";
    for (size_t i = 0; i < 32; ++i) {
        out[i * 2] = h[key[i] >> 4];
        out[i * 2 + 1] = h[key[i] & 0x0f];
    }
    out[64] = '\0';
}

bool gd_login_build_listen(const uint8_t key[32], char *out, size_t cap, size_t *out_len) {
    char hex[65];
    to_hex32(key, hex);
    int n = snprintf(out, cap, "{\"type\":\"listen\",\"keys\":[\"%s\"]}", hex);
    if (n <= 0 || (size_t)n >= cap) return false;
    if (out_len) *out_len = (size_t)n;
    return true;
}

bool gd_login_build_post(const uint8_t to[32], const uint8_t *data, size_t len, char *out, size_t cap,
                         size_t *out_len) {
    if (!data || !len || len > 4096) return false;
    char hex[65];
    to_hex32(to, hex);
    size_t b64_cap = ((len + 2) / 3) * 4 + 1;
    char *b64 = malloc(b64_cap);
    if (!b64) return false;
    EVP_EncodeBlock((unsigned char *)b64, data, (int)len);
    int n = snprintf(out, cap, "{\"type\":\"post\",\"to\":\"%s\",\"data\":\"%s\"}", hex, b64);
    free(b64);
    if (n <= 0 || (size_t)n >= cap) return false;
    if (out_len) *out_len = (size_t)n;
    return true;
}

int gd_login_b64_decode(const char *b64, uint8_t *out, size_t cap) {
    if (!b64 || !out) return -1;
    size_t slen = strlen(b64);
    if (!slen || (slen % 4) != 0 || slen > 5600) return -1;
    size_t pad = 0;
    if (b64[slen - 1] == '=') ++pad;
    if (slen >= 2 && b64[slen - 2] == '=') ++pad;
    size_t expected = (slen / 4) * 3 - pad;
    if (expected == 0 || expected > cap || expected > 4096) return -1;
    for (size_t i = 0; i < slen; ++i) {
        unsigned char c = (unsigned char)b64[i];
        bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
                  c == '+' || c == '/' || (c == '=' && i >= slen - pad);
        if (!ok) return -1;
    }
    uint8_t tmp[4200];
    int n = EVP_DecodeBlock(tmp, (const unsigned char *)b64, (int)slen);
    if (n < 0 || (size_t)n < pad) return -1;
    size_t decoded = (size_t)n - pad;
    if (decoded != expected) return -1;
    memcpy(out, tmp, decoded);
    return (int)decoded;
}

gd_login_event_t gd_login_step(gd_login_t *l, const tr_nearby_identity_t *ident, const char *list_id,
                               const char *type, const tr_jv_t *msg, char *reply, size_t reply_cap, size_t *reply_len) {
    if (!l || !type) return GD_LOGIN_EV_NONE;
    if (strcmp(type, "nonce") == 0 && l->state == GD_LOGIN_HELLO) {
        if (!gd_login_build_prove(ident, list_id, tr_jv_str(tr_jv_get(msg, "nonce"), ""), reply, reply_cap,
                                  reply_len)) {
            return GD_LOGIN_EV_NONE;
        }
        l->state = GD_LOGIN_PROVE;
        return GD_LOGIN_EV_SEND;
    }
    if (strcmp(type, "welcome") == 0 && (l->state == GD_LOGIN_PROVE || l->state == GD_LOGIN_ENTER)) {
        snprintf(l->role, sizeof(l->role), "%s", tr_jv_str(tr_jv_get(msg, "role"), ""));
        snprintf(l->region, sizeof(l->region), "%s", tr_jv_str(tr_jv_get(msg, "region"), ""));
        l->open = tr_jv_bool(tr_jv_get(msg, "open"), false);
        const tr_jv_t *feats = tr_jv_get(msg, "features");
        for (size_t i = 0; tr_jv_is_arr(feats) && i < tr_jv_len(feats); ++i) {
            const char *f = tr_jv_str(tr_jv_at(feats, i), "");
            if (strcmp(f, "post") == 0) l->feat_post = true;
            else if (strcmp(f, "wss") == 0) l->feat_wss = true;
            else if (strcmp(f, "limits") == 0) l->feat_limits = true;
        }
        l->state = GD_LOGIN_READY;
        return GD_LOGIN_EV_WELCOME;
    }
    if (strcmp(type, "error") == 0 &&
        (l->state == GD_LOGIN_HELLO || l->state == GD_LOGIN_PROVE || l->state == GD_LOGIN_ENTER)) {
        const char *err = tr_jv_str(tr_jv_get(msg, "error"), "");
        if (strcmp(err, "not allowed") == 0) {
            l->state = GD_LOGIN_DENIED;
            return GD_LOGIN_EV_DENIED;
        }
        l->state = GD_LOGIN_FAILED;
        return GD_LOGIN_EV_ERROR;
    }
    return GD_LOGIN_EV_NONE;
}

bool gd_login_test_build(void) {
#if defined(GHOSTDESK_TEST_HOOKS) || defined(TR_NEARBY_TEST_HOOKS)
    return true;
#else
    return false;
#endif
}

bool gd_login_health_ok(const char *body, size_t len) {
    tr_jv_t *v = tr_json_parse(body, len);
    bool ok = tr_jv_is_obj(v) && strcmp(tr_jv_str(tr_jv_get(v, "status"), ""), "ok") == 0;
    tr_json_free(v);
    return ok;
}

bool gd_login_is_slug(const char *s) {
    size_t n = s ? strlen(s) : 0;
    if (!n || n > 32) return false;
    for (size_t i = 0; i < n; ++i)
        if (!((s[i] >= 'a' && s[i] <= 'z') || (s[i] >= '0' && s[i] <= '9') || s[i] == '-')) return false;
    return true;
}

bool gd_login_valid_url(const char *url, const char *scheme, bool allow_path) {
    size_t sl = strlen(scheme);
    if (!url || strncmp(url, scheme, sl) != 0 || strlen(url) >= 256 || strpbrk(url, "?#@")) return false;
    const char *p = url + sl;
    size_t hlen = strcspn(p, ":/");
    if (!hlen || strspn(p, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-") < hlen) return false;
    p += hlen;
    if (*p == ':') {
        char *end = NULL;
        long port = strtol(p + 1, &end, 10);
        if (end == p + 1 || port < 1 || port > 65535) return false;
        p = end;
    }
    if (!allow_path) return *p == '\0';
    if (*p && *p != '/') return false;
    for (; *p; ++p) if ((unsigned char)*p <= 0x20 || (unsigned char)*p >= 0x7f) return false;
    return true;
}

bool gd_servers_host_private(const char *url) {
    const char *p = url ? strstr(url, "://") : NULL;
    p = p ? p + 3 : url;
    if (!p) return true;
    char host[256];
    size_t hlen = strcspn(p, ":/");
    if (!hlen || hlen >= sizeof(host)) return true;
    memcpy(host, p, hlen);
    host[hlen] = '\0';
    size_t sl = strlen(host);
    if (strcasecmp(host, "localhost") == 0 || (sl > 10 && strcasecmp(host + sl - 10, ".localhost") == 0)) return true;
    struct in_addr v4;
    if (inet_pton(AF_INET, host, &v4) == 1) {
        const uint8_t *b = (const uint8_t *)&v4;
        return b[0] == 0 || b[0] == 10 || b[0] == 127 || b[0] >= 224 || (b[0] == 172 && (b[1] & 0xf0) == 16) ||
               (b[0] == 192 && b[1] == 168) || (b[0] == 169 && b[1] == 254) || (b[0] == 100 && (b[1] & 0xc0) == 64);
    }
    return false;
}

static int hex_val(char c) {
    return (c >= '0' && c <= '9') ? c - '0' : (c >= 'a' && c <= 'f') ? c - 'a' + 10
         : (c >= 'A' && c <= 'F') ? c - 'A' + 10 : -1;
}

static bool pct_decode(const char *in, size_t in_len, char *out, size_t cap) {
    size_t o = 0;
    for (size_t i = 0; i < in_len; ++i) {
        char c = in[i];
        if (c == '%') {
            if (i + 2 >= in_len) return false;
            int a = hex_val(in[i + 1]), b = hex_val(in[i + 2]);
            if (a < 0 || b < 0) return false;
            c = (char)((a << 4) | b);
            i += 2;
        }
        if (o + 1 >= cap || (unsigned char)c < 0x20 || c == 0x7f) return false;
        out[o++] = c;
    }
    out[o] = '\0';
    return true;
}

void gd_servers_id(const char *signal_url, char out[33]) {
    char host[256];
    const char *p = strstr(signal_url, "://");
    p = p ? p + 3 : signal_url;
    size_t len = strcspn(p, "/"), n = 0;
    if (len >= sizeof(host)) len = sizeof(host) - 1;
    for (size_t i = 0; i < len; ++i) host[i] = (char)tolower((unsigned char)p[i]);
    if (len > 4 && memcmp(host + len - 4, ":443", 4) == 0) len -= 4;
    host[len] = '\0';
    for (size_t i = 0; host[i] && host[i] != ':' && n < 15; ++i) {
        const char c = host[i];
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) out[n++] = c;
        else if (n && out[n - 1] != '-') out[n++] = '-';
    }
    if (n && out[n - 1] != '-') out[n++] = '-';
    uint8_t sha[32];
    unsigned int got = sizeof(sha);
    EVP_Digest(host, len, sha, &got, EVP_sha256(), NULL);
    for (size_t i = 0; i < 8; ++i) n += (size_t)snprintf(out + n, 33 - n, "%02x", sha[i]);
}

bool gd_servers_parse_link(const char *link, gd_server_entry_t *out) {
    if (!link || strncmp(link, "lightsout://server?", 19) != 0) return false;
    bool ver_ok = false;
    char sig[256] = "", code[GD_SERVER_CODE_MAX + 1] = "";
    for (const char *p = link + 19; *p;) {
        const char *amp = strchr(p, '&');
        size_t len = amp ? (size_t)(amp - p) : strlen(p);
        if (len >= 2 && strncmp(p, "v=", 2) == 0) ver_ok = (len == 3 && p[2] == '1');
        else if (len >= 2 && strncmp(p, "u=", 2) == 0 && !pct_decode(p + 2, len - 2, sig, sizeof(sig))) return false;
        else if (len >= 2 && strncmp(p, "c=", 2) == 0 && !pct_decode(p + 2, len - 2, code, sizeof(code))) return false;
        p = amp ? amp + 1 : p + len;
    }
    if (!ver_ok || !gd_login_valid_url(sig, "wss://", true) || (!gd_login_test_build() && gd_servers_host_private(sig)))
        return false;
    memset(out, 0, sizeof(*out));
    snprintf(out->signal_url, sizeof(out->signal_url), "%s", sig);
    const char *hp = sig + 6;
    size_t hlen = strcspn(hp, "/");
    if (hlen >= sizeof(out->api_url) - 9) return false;
    snprintf(out->api_url, sizeof(out->api_url), "https://%.*s", (int)hlen, hp);
    gd_servers_id(sig, out->id);
    snprintf(out->region, sizeof(out->region), "own");
    snprintf(out->code, sizeof(out->code), "%s", code);
    out->friends = true; /* it counts only where we are the owner */
    return true;
}

static bool parse_srv_entry(const tr_jv_t *v, gd_server_entry_t *out) {
    if (!tr_jv_is_obj(v)) return false;
    const char *sig = tr_jv_str(tr_jv_get(v, "signal_url"), "");
    const char *api = tr_jv_str(tr_jv_get(v, "api_url"), ""), *reg = tr_jv_str(tr_jv_get(v, "region"), "");
    const char *by = tr_jv_str(tr_jv_get(v, "by"), ""), *code = tr_jv_str(tr_jv_get(v, "code"), "");
    if (!gd_login_is_slug(reg) || !gd_login_valid_url(sig, "wss://", true) ||
        !gd_login_valid_url(api, "https://", false) || strlen(by) > 32 || strlen(code) > GD_SERVER_CODE_MAX)
        return false;
    memset(out, 0, sizeof(*out));
    gd_servers_id(sig, out->id);
    snprintf(out->signal_url, sizeof(out->signal_url), "%s", sig);
    snprintf(out->api_url, sizeof(out->api_url), "%s", api);
    snprintf(out->region, sizeof(out->region), "%s", reg);
    snprintf(out->by, sizeof(out->by), "%s", by);
    snprintf(out->code, sizeof(out->code), "%s", code);
    out->friends = tr_jv_bool(tr_jv_get(v, "friends"), false);
    return true;
}

size_t gd_servers_read_file(gd_server_entry_t out[GD_SERVERS_MAX]) {
    char dir[640], path[1024], buf[8193];
    if (!tr_settings_config_dir(dir, sizeof(dir)) || snprintf(path, sizeof(path), "%s/servers.json", dir) <= 0) return 0;
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    size_t n = fread(buf, 1, sizeof(buf), f);
    fclose(f);
    if (!n || n > 8192) return 0;
    tr_jv_t *root = tr_json_parse(buf, n);
    size_t count = 0;
    const tr_jv_t *arr = tr_jv_get(root, "servers");
    if (tr_jv_is_obj(root) && tr_jv_i64(tr_jv_get(root, "v"), 0) == 1 && tr_jv_is_arr(arr)) {
        for (size_t i = 0; i < tr_jv_len(arr) && count < GD_SERVERS_MAX; ++i)
            if (parse_srv_entry(tr_jv_at(arr, i), &out[count])) ++count;
    }
    tr_json_free(root);
    return count;
}
