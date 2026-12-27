#include "gd_mail.h"

#include <openssl/core_names.h>
#include <openssl/crypto.h>
#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/kdf.h>
#include <openssl/rand.h>
#include <openssl/x509.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define JOB_TAG "lightsout-job-v1\n"
#define MAIL_TAG "lightsout-mail-v1\n"
#define MAIL_INFO "lightsout-mail-v1"
#define POINT 65
#define NONCE 12
#define TAG 16
#define HEAD (1 + POINT + NONCE)
#define JSON_MAX 65536u
#define KEYS 5 /* the present one and the earlier ones */

/* SubjectPublicKeyInfo of an uncompressed P-256 point, up to the point. */
static const uint8_t k_spki[] = {0x30, 0x59, 0x30, 0x13, 0x06, 0x07, 0x2A, 0x86, 0x48, 0xCE, 0x3D, 0x02, 0x01, 0x06,
                                 0x08, 0x2A, 0x86, 0x48, 0xCE, 0x3D, 0x03, 0x01, 0x07, 0x03, 0x42, 0x00};

static void to_hex(const uint8_t *in, size_t len, char *out) {
    for (size_t i = 0; i < len; ++i) snprintf(out + 2 * i, 3, "%02x", in[i]);
}

bool gd_mail_job_id(const char *writer, const char *receiver, const char *msg, char out[GD_MAIL_JOB_LEN + 1]) {
    char text[160];
    int n = snprintf(text, sizeof(text), JOB_TAG "%s\n%s\n%s", writer, receiver, msg);
    uint8_t hash[32];
    out[0] = '\0';
    if (n <= 0 || (size_t)n >= sizeof(text) || EVP_Digest(text, (size_t)n, hash, NULL, EVP_sha256(), NULL) != 1) {
        return false;
    }
    to_hex(hash, sizeof(hash), out);
    return true;
}

/* The point of a public key in hex, checked to be on the curve; NULL else. */
static EVP_PKEY *public_key(const uint8_t point[POINT]) {
    uint8_t der[sizeof(k_spki) + POINT];
    memcpy(der, k_spki, sizeof(k_spki));
    memcpy(der + sizeof(k_spki), point, POINT);
    const uint8_t *at = der;
    return point[0] == 0x04 ? d2i_PUBKEY(NULL, &at, (long)sizeof(der)) : NULL;
}

static bool unhex(const char *hex, uint8_t *out, size_t cap, size_t *len) {
    size_t n = strlen(hex);
    if (n % 2 || n / 2 > cap || strspn(hex, "0123456789abcdef") != n) return false;
    for (size_t i = 0; i < n / 2; ++i) {
        unsigned v;
        if (sscanf(hex + 2 * i, "%2x", &v) != 1) return false;
        out[i] = (uint8_t)v;
    }
    *len = n / 2;
    return true;
}

static bool hkdf(const uint8_t secret[32], const uint8_t point[POINT], uint8_t key[32]) {
    EVP_PKEY_CTX *ctx = EVP_PKEY_CTX_new_id(EVP_PKEY_HKDF, NULL);
    size_t n = 32;
    bool ok = ctx && EVP_PKEY_derive_init(ctx) == 1 && EVP_PKEY_CTX_set_hkdf_md(ctx, EVP_sha256()) == 1 &&
              EVP_PKEY_CTX_set1_hkdf_salt(ctx, point, POINT) == 1 &&
              EVP_PKEY_CTX_set1_hkdf_key(ctx, secret, 32) == 1 &&
              EVP_PKEY_CTX_add1_hkdf_info(ctx, (const unsigned char *)MAIL_INFO, (int)strlen(MAIL_INFO)) == 1 &&
              EVP_PKEY_derive(ctx, key, &n) == 1;
    EVP_PKEY_CTX_free(ctx);
    return ok;
}

/* AES-256-GCM with the job's id as additional data; `tag` is written when sealing, checked else. */
static bool gcm(bool seal, const uint8_t key[32], const uint8_t nonce[NONCE], const char *job, const uint8_t *in,
                size_t len, uint8_t *out, uint8_t tag[TAG]) {
    EVP_CIPHER_CTX *ctx = EVP_CIPHER_CTX_new();
    int n = 0, last = 0;
    bool ok = ctx && EVP_CipherInit_ex(ctx, EVP_aes_256_gcm(), NULL, key, nonce, seal) == 1 &&
              EVP_CipherUpdate(ctx, NULL, &n, (const uint8_t *)job, GD_MAIL_JOB_LEN) == 1 &&
              EVP_CipherUpdate(ctx, out, &n, in, (int)len) == 1;
    if (ok && !seal) ok = EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_TAG, TAG, tag) == 1;
    if (ok) ok = EVP_CipherFinal_ex(ctx, out + n, &last) == 1 && (size_t)(n + last) == len;
    if (ok && seal) ok = EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_GET_TAG, TAG, tag) == 1;
    EVP_CIPHER_CTX_free(ctx);
    return ok;
}

/* An ephemeral key: its point and the ECDH secret with `peer`. */
static bool ephemeral(EVP_PKEY *peer, uint8_t point[POINT], uint8_t shared[32]) {
    EVP_PKEY *mine = EVP_EC_gen("P-256");
    EVP_PKEY_CTX *ctx = mine ? EVP_PKEY_CTX_new(mine, NULL) : NULL;
    size_t n = 32, got = 0;
    bool ok = ctx && peer && EVP_PKEY_derive_init(ctx) == 1 && EVP_PKEY_derive_set_peer(ctx, peer) == 1 &&
              EVP_PKEY_derive(ctx, shared, &n) == 1 && n == 32 &&
              EVP_PKEY_get_octet_string_param(mine, OSSL_PKEY_PARAM_PUB_KEY, point, POINT, &got) == 1 && got == POINT;
    EVP_PKEY_CTX_free(ctx);
    EVP_PKEY_free(mine);
    return ok;
}

/* [32-bit length, big-endian][JSON][media] */
static uint8_t *plain_of(tr_person_t *writer, const char *msg, const uint8_t *media, size_t media_len,
                         const char *job, size_t *len) {
    tr_card_t card;
    tr_person_card(writer, &card);
    char text[128], sig[145];
    int n = snprintf(text, sizeof(text), MAIL_TAG "%s", job);
    if (!tr_person_sign(writer, text, (size_t)n, sig)) return NULL;
    tr_jb_t jb;
    tr_jb_init(&jb, 4096);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_int(&jb, "v", 1);
    tr_jb_key(&jb, "person");
    tr_card_json(&jb, &card);
    tr_jb_kv_str(&jb, "sig", sig);
    tr_jb_obj_end(&jb);
    size_t head = 0;
    char *json = tr_jb_take(&jb, &head);
    if (!json) return NULL;
    /* `msg` is JSON already: it goes before the closing brace. */
    size_t msg_len = strlen(msg), total = head - 1 + 7 + msg_len + 1;
    uint8_t *out = total <= JSON_MAX ? malloc(4 + total + media_len + 1) : NULL;
    if (out) {
        out[0] = (uint8_t)(total >> 24), out[1] = (uint8_t)(total >> 16);
        out[2] = (uint8_t)(total >> 8), out[3] = (uint8_t)total;
        memcpy(out + 4, json, head - 1);
        memcpy(out + 4 + head - 1, ",\"msg\":", 7);
        memcpy(out + 4 + head - 1 + 7, msg, msg_len);
        out[4 + total - 1] = '}';
        if (media_len) memcpy(out + 4 + total, media, media_len);
        *len = 4 + total + media_len;
    }
    free(json);
    return out;
}

uint8_t *gd_mail_seal(tr_person_t *writer, const tr_card_t *to, const char *msg_id, const char *msg,
                      const uint8_t *media, size_t media_len, char job[GD_MAIL_JOB_LEN + 1], size_t *len) {
    tr_card_t mine;
    uint8_t point[POINT], peer_point[POINT], shared[32], key[32], nonce[NONCE];
    size_t n = 0, plain_len = 0;
    if (!writer || !to || !msg || media_len > GD_MAIL_MEDIA_MAX) return NULL;
    tr_person_card(writer, &mine);
    if (!gd_mail_job_id(mine.id, to->id, msg_id, job) || !unhex(to->key, peer_point, POINT, &n) || n != POINT) {
        return NULL;
    }
    EVP_PKEY *peer = public_key(peer_point);
    uint8_t *plain = plain_of(writer, msg, media, media_len, job, &plain_len);
    uint8_t *out = plain ? malloc(HEAD + plain_len + TAG) : NULL;
    bool ok = out && ephemeral(peer, point, shared) && hkdf(shared, point, key) && RAND_bytes(nonce, NONCE) == 1;
    if (ok) {
        out[0] = 0x01;
        memcpy(out + 1, point, POINT);
        memcpy(out + 1 + POINT, nonce, NONCE);
        ok = gcm(true, key, nonce, job, plain, plain_len, out + HEAD, out + HEAD + plain_len);
    }
    OPENSSL_cleanse(shared, sizeof(shared));
    OPENSSL_cleanse(key, sizeof(key));
    if (plain) OPENSSL_cleanse(plain, plain_len);
    free(plain);
    EVP_PKEY_free(peer);
    if (!ok) {
        ERR_clear_error();
        free(out);
        return NULL;
    }
    *len = HEAD + plain_len + TAG;
    return out;
}

static bool signed_by(const tr_card_t *card, const char *job, const char *sig_hex) {
    uint8_t point[POINT], sig[80];
    size_t n = 0, sig_len = 0;
    if (!unhex(card->key, point, POINT, &n) || n != POINT || !unhex(sig_hex, sig, sizeof(sig), &sig_len)) return false;
    char text[128];
    int len = snprintf(text, sizeof(text), MAIL_TAG "%s", job);
    EVP_PKEY *key = public_key(point);
    EVP_MD_CTX *md = EVP_MD_CTX_new();
    bool ok = key && md && EVP_DigestVerifyInit(md, NULL, EVP_sha256(), NULL, key) == 1 &&
              EVP_DigestVerify(md, sig, sig_len, (const uint8_t *)text, (size_t)len) == 1;
    EVP_MD_CTX_free(md);
    EVP_PKEY_free(key);
    return ok;
}

/* The bytes that were sealed, and the person id of the key that opened them. */
static uint8_t *decrypt(tr_person_t *receiver, const uint8_t *data, size_t len, const char *job, size_t *plain_len,
                        char to[33]) {
    size_t size = len - HEAD - TAG;
    uint8_t *plain = malloc(size + 1), shared[32], key[32], tag[TAG];
    memcpy(tag, data + len - TAG, TAG);
    bool ok = false;
    for (size_t i = 0; plain && !ok && i < KEYS; ++i) {
        if (!tr_person_open_ecdh(receiver, i, data + 1, shared, to)) continue;
        ok = hkdf(shared, data + 1, key) && gcm(false, key, data + 1 + POINT, job, data + HEAD, size, plain, tag);
    }
    OPENSSL_cleanse(shared, sizeof(shared));
    OPENSSL_cleanse(key, sizeof(key));
    if (ok) {
        *plain_len = size;
        return plain;
    }
    ERR_clear_error();
    if (plain) OPENSSL_cleanse(plain, size);
    free(plain);
    return NULL;
}

bool gd_mail_open(tr_person_t *receiver, const uint8_t *data, size_t len, const char *job, gd_mail_t *out) {
    memset(out, 0, sizeof(*out));
    char to[33], expected[GD_MAIL_JOB_LEN + 1];
    if (!receiver || len < HEAD + TAG + 4 || len > HEAD + TAG + 4 + JSON_MAX + GD_MAIL_MEDIA_MAX || data[0] != 0x01 ||
        strlen(job) != GD_MAIL_JOB_LEN) {
        return false;
    }
    out->plain = decrypt(receiver, data, len, job, &out->plain_len, to);
    if (!out->plain) return false;
    const uint8_t *p = out->plain;
    size_t head = out->plain_len < 4 ? 0 : (size_t)p[0] << 24 | (size_t)p[1] << 16 | (size_t)p[2] << 8 | p[3];
    bool ok = head && head <= JSON_MAX && head <= out->plain_len - 4 &&
              (out->root = tr_json_parse((const char *)p + 4, head)) != NULL;
    if (ok) {
        out->media = p + 4 + head;
        out->media_len = out->plain_len - 4 - head;
        out->msg = tr_jv_get(out->root, "msg");
        ok = tr_jv_i64(tr_jv_get(out->root, "v"), 0) == 1 && tr_jv_is_obj(out->msg) &&
             out->media_len <= GD_MAIL_MEDIA_MAX && tr_card_parse(tr_jv_get(out->root, "person"), &out->card) &&
             signed_by(&out->card, job, tr_jv_str(tr_jv_get(out->root, "sig"), "")) &&
             gd_mail_job_id(out->card.id, to, tr_jv_str(tr_jv_get(out->msg, "id"), ""), expected) &&
             strcmp(expected, job) == 0;
    }
    if (!ok) gd_mail_close(out);
    return ok;
}

void gd_mail_close(gd_mail_t *m) {
    tr_json_free(m->root);
    if (m->plain) OPENSSL_cleanse(m->plain, m->plain_len);
    free(m->plain);
    memset(m, 0, sizeof(*m));
}
