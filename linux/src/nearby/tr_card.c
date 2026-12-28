#include "tr_person.h"

#include <stdio.h>
#include <string.h>

#include <openssl/bn.h>
#include <openssl/core_names.h>
#include <openssl/crypto.h>
#include <openssl/ec.h>
#include <openssl/err.h>
#include <openssl/obj_mac.h>
#include <openssl/param_build.h>

#define KEY_HEX 130
#define SIG_HEX_MIN 16
#define SIG_HEX_MAX 144
#define AT_MAX ((int64_t)1 << 53)
#define SIGNED_CAP 4096 /* more than the longest text that is signed */

bool tr_card_is_hex(const char *s, size_t min, size_t max) {
    size_t len = s ? strnlen(s, max + 1) : 0;
    return len >= min && len <= max && len % 2 == 0 && strspn(s, "0123456789abcdef") == len;
}

void tr_card_to_hex(const uint8_t *in, size_t len, char *out) {
    static const char hex[] = "0123456789abcdef";
    for (size_t i = 0; i < len; ++i) {
        out[i * 2] = hex[in[i] >> 4];
        out[i * 2 + 1] = hex[in[i] & 0x0F];
    }
    out[len * 2] = '\0';
}

static uint8_t nibble(char c) { return (uint8_t)(c <= '9' ? c - '0' : c - 'a' + 10); }

bool tr_card_from_hex(const char *hex, uint8_t *out, size_t len) {
    if (!tr_card_is_hex(hex, len * 2, len * 2)) return false;
    for (size_t i = 0; i < len; ++i) out[i] = (uint8_t)(nibble(hex[i * 2]) << 4 | nibble(hex[i * 2 + 1]));
    return true;
}

bool tr_card_is_id(const char *id) { return tr_card_is_hex(id, TR_NEARBY_ID_LEN, TR_NEARBY_ID_LEN); }

/* A P-256 key from its uncompressed point and, for a pair, its secret. */
static EVP_PKEY *load_key(const uint8_t point[65], const BIGNUM *secret) {
    OSSL_PARAM_BLD *bld = OSSL_PARAM_BLD_new();
    OSSL_PARAM *params = NULL;
    if (bld && OSSL_PARAM_BLD_push_utf8_string(bld, OSSL_PKEY_PARAM_GROUP_NAME, "prime256v1", 0) == 1 &&
        OSSL_PARAM_BLD_push_octet_string(bld, OSSL_PKEY_PARAM_PUB_KEY, point, 65) == 1 &&
        (!secret || OSSL_PARAM_BLD_push_BN(bld, OSSL_PKEY_PARAM_PRIV_KEY, secret) == 1)) {
        params = OSSL_PARAM_BLD_to_param(bld);
    }
    EVP_PKEY_CTX *ctx = params ? EVP_PKEY_CTX_new_from_name(NULL, "EC", NULL) : NULL;
    EVP_PKEY *key = NULL;
    if (ctx && (EVP_PKEY_fromdata_init(ctx) != 1 ||
                EVP_PKEY_fromdata(ctx, &key, secret ? EVP_PKEY_KEYPAIR : EVP_PKEY_PUBLIC_KEY, params) != 1)) {
        key = NULL;
    }
    EVP_PKEY_CTX_free(ctx);
    OSSL_PARAM_free(params);
    OSSL_PARAM_BLD_free(bld);
    return key;
}

static EVP_PKEY *public_key(const char *hex) {
    uint8_t point[65];
    if (!tr_card_from_hex(hex, point, sizeof(point)) || point[0] != 0x04) return NULL;
    EVP_PKEY *key = load_key(point, NULL);
    EVP_PKEY_CTX *ctx = key ? EVP_PKEY_CTX_new_from_pkey(NULL, key, NULL) : NULL;
    if (!ctx || EVP_PKEY_public_check(ctx) != 1) {
        EVP_PKEY_free(key);
        key = NULL;
    }
    EVP_PKEY_CTX_free(ctx);
    return key;
}

EVP_PKEY *tr_card_key(const uint8_t secret[32], char public_hex[131]) {
    EC_GROUP *group = EC_GROUP_new_by_curve_name(NID_X9_62_prime256v1);
    EC_POINT *point = group ? EC_POINT_new(group) : NULL;
    BIGNUM *d = BN_secure_new();
    uint8_t raw[65];
    EVP_PKEY *key = NULL;
    if (point && d && BN_bin2bn(secret, 32, d) && !BN_is_zero(d) && BN_cmp(d, EC_GROUP_get0_order(group)) < 0) {
        BN_set_flags(d, BN_FLG_CONSTTIME);
        if (EC_POINT_mul(group, point, d, NULL, NULL, NULL) == 1 &&
            EC_POINT_point2oct(group, point, POINT_CONVERSION_UNCOMPRESSED, raw, sizeof(raw), NULL) == sizeof(raw)) {
            key = load_key(raw, d);
        }
    }
    if (key) tr_card_to_hex(raw, sizeof(raw), public_hex);
    BN_clear_free(d);
    EC_POINT_free(point);
    EC_GROUP_free(group);
    return key;
}

static bool sign(EVP_PKEY *pair, const char *text, size_t len, char out[145]) {
    uint8_t der[SIG_HEX_MAX / 2];
    size_t der_len = sizeof(der);
    EVP_MD_CTX *md = EVP_MD_CTX_new();
    bool ok = md && EVP_DigestSignInit(md, NULL, EVP_sha256(), NULL, pair) == 1 &&
              EVP_DigestSign(md, der, &der_len, (const uint8_t *)text, len) == 1;
    EVP_MD_CTX_free(md);
    if (ok) tr_card_to_hex(der, der_len, out);
    return ok;
}

static bool verify(const char *public_hex, const char *sig_hex, const char *text, size_t len) {
    uint8_t der[SIG_HEX_MAX / 2];
    if (!tr_card_is_hex(sig_hex, SIG_HEX_MIN, SIG_HEX_MAX)) return false;
    size_t der_len = strlen(sig_hex) / 2;
    EVP_PKEY *key = tr_card_from_hex(sig_hex, der, der_len) ? public_key(public_hex) : NULL;
    EVP_MD_CTX *md = key ? EVP_MD_CTX_new() : NULL;
    bool ok = md && EVP_DigestVerifyInit(md, NULL, EVP_sha256(), NULL, key) == 1 &&
              EVP_DigestVerify(md, der, der_len, (const uint8_t *)text, len) == 1;
    EVP_MD_CTX_free(md);
    EVP_PKEY_free(key);
    if (!ok) ERR_clear_error(); /* stale errors would confuse other TLS users of this thread */
    return ok;
}

bool tr_card_verify(const char *public_hex, const char *sig_hex, const void *data, size_t len) {
    return public_hex && sig_hex && data && verify(public_hex, sig_hex, data, len);
}

/* The bytes the card's signature covers; 0 when they do not fit. */
static size_t card_text(const tr_card_t *c, char out[SIGNED_CAP]) {
    int n = snprintf(out, SIGNED_CAP, "lightsout-card-v1\n%s\n%s\n%lld\n", c->key, c->name, (long long)c->at);
    if (n < 0 || n >= SIGNED_CAP || c->count > TR_PERSON_DEVICES_MAX) return 0;
    size_t len = (size_t)n;
    for (size_t i = 0; i < c->count; ++i) {
        n = snprintf(out + len, SIGNED_CAP - len, "%s%s", i ? "," : "", c->devices[i]);
        if (n < 0 || (size_t)n >= SIGNED_CAP - len) return 0;
        len += (size_t)n;
    }
    return len;
}

static size_t move_text(const char *key, const char *to, char out[SIGNED_CAP]) {
    int n = snprintf(out, SIGNED_CAP, "lightsout-move-v1\n%s\n%s", key, to);
    return n > 0 && n < SIGNED_CAP ? (size_t)n : 0;
}

bool tr_card_id(const char *public_hex, char out[TR_NEARBY_ID_LEN + 1]) {
    uint8_t point[65], md[EVP_MAX_MD_SIZE];
    unsigned int len = 0;
    if (!tr_card_from_hex(public_hex, point, sizeof(point)) ||
        EVP_Digest(point, sizeof(point), md, &len, EVP_sha256(), NULL) != 1 || len != 32) {
        return false;
    }
    tr_card_to_hex(md, TR_NEARBY_ID_LEN / 2, out);
    return true;
}

bool tr_card_sign(EVP_PKEY *pair, tr_card_t *c) {
    char text[SIGNED_CAP];
    size_t len = card_text(c, text);
    memset(c->sig, 0, sizeof(c->sig)); /* cards compare byte for byte */
    return len > 0 && tr_card_id(c->key, c->id) && sign(pair, text, len, c->sig);
}

bool tr_card_sign_move(EVP_PKEY *old, const char *old_hex, const char *to_hex, tr_person_was_t *out) {
    char text[SIGNED_CAP];
    size_t len = move_text(old_hex, to_hex, text);
    memset(out, 0, sizeof(*out));
    snprintf(out->key, sizeof(out->key), "%s", old_hex);
    snprintf(out->to, sizeof(out->to), "%s", to_hex);
    return len > 0 && sign(old, text, len, out->sig);
}

bool tr_card_move_valid(const tr_person_was_t *w) {
    char text[SIGNED_CAP];
    if (!tr_card_is_hex(w->key, KEY_HEX, KEY_HEX) || !tr_card_is_hex(w->to, KEY_HEX, KEY_HEX)) return false;
    size_t len = move_text(w->key, w->to, text);
    return len > 0 && verify(w->key, w->sig, text, len);
}

/* A string of `min` to `max` bytes without a NUL byte, copied; `out` holds max + 1. */
static bool take(const tr_jv_t *v, char *out, size_t min, size_t max) {
    if (!tr_jv_is_str(v) || v->u.str.len < min || v->u.str.len > max || strlen(v->u.str.s) != v->u.str.len) {
        return false;
    }
    memcpy(out, v->u.str.s, v->u.str.len + 1);
    return true;
}

static bool take_hex(const tr_jv_t *v, char *out, size_t min, size_t max) {
    return take(v, out, min, max) && tr_card_is_hex(out, min, max);
}

/* Valid UTF-8 on one line: no control character and no line or paragraph separator. */
static bool name_ok(const char *name) {
    const unsigned char *s = (const unsigned char *)name;
    while (*s) {
        size_t n = *s < 0x80 ? 1 : (*s & 0xE0) == 0xC0 ? 2 : (*s & 0xF0) == 0xE0 ? 3 : (*s & 0xF8) == 0xF0 ? 4 : 0;
        if (n == 0) return false;
        uint32_t cp = n == 1 ? *s : *s & (0x7Fu >> n);
        for (size_t i = 1; i < n; ++i) {
            if ((s[i] & 0xC0) != 0x80) return false;
            cp = cp << 6 | (s[i] & 0x3Fu);
        }
        static const uint32_t least[] = {0, 0, 0x80, 0x800, 0x10000};
        if (cp < least[n] || cp > 0x10FFFF || (cp >= 0xD800 && cp < 0xE000) || cp < 0x20 ||
            (cp >= 0x7F && cp < 0xA0) || cp == 0x2028 || cp == 0x2029) {
            return false;
        }
        s += n;
    }
    return true;
}

static bool only(const tr_jv_t *v, size_t fields) { return tr_jv_is_obj(v) && v->u.obj.count == fields; }

static bool parse_was(const tr_jv_t *list, tr_card_t *c) {
    if (!tr_jv_is_arr(list) || tr_jv_len(list) > TR_PERSON_WAS_MAX) return false;
    c->was_count = tr_jv_len(list);
    for (size_t i = 0; i < c->was_count; ++i) {
        const tr_jv_t *v = tr_jv_at(list, i);
        tr_person_was_t *w = &c->was[i];
        if (!only(v, 3) || !take_hex(tr_jv_get(v, "key"), w->key, KEY_HEX, KEY_HEX) ||
            !take_hex(tr_jv_get(v, "to"), w->to, KEY_HEX, KEY_HEX) ||
            !take_hex(tr_jv_get(v, "sig"), w->sig, SIG_HEX_MIN, SIG_HEX_MAX)) {
            return false;
        }
    }
    /* Each key once, and each `to` is a later key: the chain ends at the card's own. */
    for (size_t i = 0; i < c->was_count; ++i) {
        bool leads = strcmp(c->was[i].to, c->key) == 0;
        if (strcmp(c->was[i].key, c->key) == 0) return false;
        for (size_t j = i + 1; j < c->was_count; ++j) {
            if (strcmp(c->was[i].key, c->was[j].key) == 0) return false;
            leads = leads || strcmp(c->was[i].to, c->was[j].key) == 0;
        }
        if (!leads) return false;
    }
    return true;
}

static bool parse_devices(const tr_jv_t *list, tr_card_t *c) {
    size_t count = tr_jv_is_arr(list) ? tr_jv_len(list) : 0;
    if (count < 1 || count > TR_PERSON_DEVICES_MAX) return false;
    for (size_t i = 0; i < count; ++i) {
        if (!take_hex(tr_jv_at(list, i), c->devices[i], TR_NEARBY_ID_LEN, TR_NEARBY_ID_LEN) ||
            (i && strcmp(c->devices[i - 1], c->devices[i]) >= 0)) {
            return false;
        }
    }
    c->count = count;
    return true;
}

static bool parse(const tr_jv_t *v, tr_card_t *c) {
    const tr_jv_t *at = tr_jv_get(v, "at");
    if (!only(v, 6) || !take_hex(tr_jv_get(v, "key"), c->key, KEY_HEX, KEY_HEX) ||
        !take(tr_jv_get(v, "name"), c->name, 1, sizeof(c->name) - 1) || !name_ok(c->name) || !tr_jv_is_int(at) ||
        !take_hex(tr_jv_get(v, "sig"), c->sig, SIG_HEX_MIN, SIG_HEX_MAX) ||
        !parse_devices(tr_jv_get(v, "devices"), c) || !parse_was(tr_jv_get(v, "was"), c)) {
        return false;
    }
    c->at = tr_jv_i64(at, -1);
    char text[SIGNED_CAP];
    size_t len = c->at >= 0 && c->at <= AT_MAX ? card_text(c, text) : 0;
    if (len == 0 || !verify(c->key, c->sig, text, len)) return false;
    for (size_t i = 0; i < c->was_count; ++i) {
        if (!tr_card_move_valid(&c->was[i])) return false;
    }
    return tr_card_id(c->key, c->id);
}

bool tr_card_parse(const tr_jv_t *v, tr_card_t *out) {
    if (!out) return false;
    memset(out, 0, sizeof(*out));
    if (parse(v, out)) return true;
    memset(out, 0, sizeof(*out));
    return false;
}

bool tr_card_names(const tr_card_t *c, const char *device_id) {
    for (size_t i = 0; c && device_id && i < c->count; ++i) {
        if (strcmp(c->devices[i], device_id) == 0) return true;
    }
    return false;
}

void tr_card_was_json(tr_jb_t *jb, const tr_person_was_t *was, size_t count) {
    tr_jb_kv_arr_begin(jb, "was");
    for (size_t i = 0; i < count; ++i) {
        tr_jb_obj_begin(jb);
        tr_jb_kv_str(jb, "key", was[i].key);
        tr_jb_kv_str(jb, "to", was[i].to);
        tr_jb_kv_str(jb, "sig", was[i].sig);
        tr_jb_obj_end(jb);
    }
    tr_jb_arr_end(jb);
}

void tr_card_json(tr_jb_t *jb, const tr_card_t *c) {
    tr_jb_obj_begin(jb);
    tr_jb_kv_str(jb, "key", c->key);
    tr_jb_kv_str(jb, "name", c->name);
    tr_jb_kv_int(jb, "at", c->at);
    tr_jb_kv_arr_begin(jb, "devices");
    for (size_t i = 0; i < c->count; ++i) tr_jb_str(jb, c->devices[i]);
    tr_jb_arr_end(jb);
    tr_card_was_json(jb, c->was, c->was_count);
    tr_jb_kv_str(jb, "sig", c->sig);
    tr_jb_obj_end(jb);
}

static bool left(const tr_card_t *c, const char *key) {
    for (size_t i = 0; i < c->was_count; ++i) {
        if (strcmp(c->was[i].key, key) == 0) return true;
    }
    return false;
}

bool tr_card_replaces(const tr_card_t *next, const tr_card_t *stored) {
    if (!next || !stored) return false;
    if (strcmp(next->key, stored->key) == 0) return next->at > stored->at;
    /* Forward only: `next` proves the stored key, which never left the key of `next`. */
    return left(next, stored->key) && !left(stored, next->key);
}

void tr_card_clean_name(const char *in, char out[64]) {
    size_t o = 0;
    memset(out, 0, 64);
    for (const unsigned char *s = (const unsigned char *)(in ? in : ""); *s;) {
        size_t n = *s < 0x80 ? 1 : (*s & 0xE0) == 0xC0 ? 2 : (*s & 0xF0) == 0xE0 ? 3 : (*s & 0xF8) == 0xF0 ? 4 : 0;
        size_t have = 1;
        while (have < n && (s[have] & 0xC0) == 0x80) ++have;
        bool keep = n && have == n && !(n == 1 && (*s < 0x20 || *s == 0x7F)) &&
                    !(*s == 0xC2 && s[1] < 0xA0) &&                                    /* C1 controls */
                    !(*s == 0xC0 || *s == 0xC1 || (*s == 0xE0 && s[1] < 0xA0) ||       /* overlong */
                      (*s == 0xED && s[1] >= 0xA0) || (*s == 0xF0 && s[1] < 0x90) ||   /* surrogate, overlong */
                      (*s == 0xF4 && s[1] >= 0x90) || *s > 0xF4) &&                    /* past Unicode */
                    !(*s == 0xE2 && s[1] == 0x80 && (s[2] == 0xA8 || s[2] == 0xA9)) && /* line breaks */
                    !(o == 0 && *s == ' ');
        if (keep) {
            if (o + n > 63) break;
            memcpy(out + o, s, n);
            o += n;
        }
        s += have;
    }
    while (o > 0 && out[o - 1] == ' ') --o;
    out[o] = '\0';
    if (o == 0) memcpy(out, TR_CARD_NO_NAME, sizeof(TR_CARD_NO_NAME));
}

/* The steps from `all[i]` to the key `present`, or 0 when it leads nowhere. */
static size_t steps(const tr_person_was_t *all, size_t count, size_t i, const char *present) {
    for (size_t n = 1; n <= count; ++n) {
        if (strcmp(all[i].to, present) == 0) return n;
        size_t j = 0;
        while (j < count && strcmp(all[j].key, all[i].to) != 0) ++j;
        if (j == count) return 0;
        i = j;
    }
    return 0; /* a circle */
}

void tr_card_unite_was(tr_card_t *c, const tr_person_was_t *was, size_t count) {
    tr_person_was_t all[2 * TR_PERSON_WAS_MAX];
    size_t n = 0;
    for (size_t i = 0; i < c->was_count + count; ++i) {
        const tr_person_was_t *w = i < c->was_count ? &c->was[i] : &was[i - c->was_count];
        size_t j = 0;
        while (j < n && strcmp(all[j].key, w->key) != 0) ++j;
        if (j == n && strcmp(w->key, c->key) != 0) {
            memset(&all[n], 0, sizeof(all[n])); /* cards compare byte for byte */
            snprintf(all[n].key, sizeof(all[n].key), "%s", w->key);
            snprintf(all[n].to, sizeof(all[n].to), "%s", w->to);
            snprintf(all[n].sig, sizeof(all[n].sig), "%s", w->sig);
            ++n;
        }
    }
    size_t far[2 * TR_PERSON_WAS_MAX], total = 0;
    for (size_t i = 0; i < n; ++i) {
        far[i] = steps(all, n, i, c->key);
        if (far[i]) ++total;
    }
    size_t skip = total > TR_PERSON_WAS_MAX ? total - TR_PERSON_WAS_MAX : 0;
    memset(c->was, 0, sizeof(c->was));
    c->was_count = 0;
    for (size_t d = n; d > 0; --d) { /* the farthest from the present key first */
        for (size_t i = 0; i < n; ++i) {
            if (far[i] != d) continue;
            if (skip) --skip;
            else c->was[c->was_count++] = all[i];
        }
    }
}

/* Everything another device sends, but for its secret, before any of it is used. */
bool tr_card_share_sound(const tr_person_share_t *t) {
    if (!t || t->was_count > TR_PERSON_WAS_MAX || t->dropped_count > TR_PERSON_DROPPED_MAX ||
        t->count > TR_PERSON_DEVICES_MAX || t->gen > TR_PERSON_GEN_MAX || t->since < 0 || t->since > TR_PERSON_SINCE_MAX ||
        !memchr(t->id, 0, sizeof(t->id)) || (t->id[0] && !tr_card_is_id(t->id))) {
        return false;
    }
    for (size_t i = 0; i < t->dropped_count; ++i) {
        if (!tr_card_is_id(t->dropped[i].id) || t->dropped[i].n < 1 || t->dropped[i].n > TR_PERSON_GEN_MAX) return false;
    }
    for (size_t i = 0; i < t->count; ++i) {
        if (!tr_card_is_id(t->devices[i])) return false;
    }
    for (size_t i = 0; i < t->was_count; ++i) {
        if (!tr_card_move_valid(&t->was[i])) return false; /* it refuses an unterminated string */
    }
    return true;
}
