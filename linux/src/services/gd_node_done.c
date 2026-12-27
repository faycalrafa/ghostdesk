#include "gd_node.h"

#include <openssl/x509.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

/* "done": the receiver's word that it has a job, signed with its device key (R7). */

#define DONE_TAG "lightsout-done-v1\n"

/* SubjectPublicKeyInfo of an uncompressed P-256 point, up to the point's 04. */
static const uint8_t k_spki[] = {0x30, 0x59, 0x30, 0x13, 0x06, 0x07, 0x2A, 0x86, 0x48, 0xCE, 0x3D, 0x02, 0x01, 0x06,
                                 0x08, 0x2A, 0x86, 0x48, 0xCE, 0x3D, 0x03, 0x01, 0x07, 0x03, 0x42, 0x00};

static int text_of(const char *job, int64_t at, char out[128]) {
    return snprintf(out, 128, DONE_TAG "%s\n%lld", job, (long long)at);
}

bool gd_node_done_make(const tr_nearby_identity_t *own, const char *job, int64_t at, gd_node_done_t *out) {
    *out = (gd_node_done_t){.at = at, .seen = (int64_t)time(NULL)};
    snprintf(out->job, sizeof(out->job), "%s", job);
    snprintf(out->by, sizeof(out->by), "%s", own->id);
    uint8_t *der = NULL, sig[80];
    size_t sig_len = sizeof(sig);
    int len = i2d_PUBKEY(own->key, &der);
    char text[128];
    int n = text_of(job, at, text);
    EVP_MD_CTX *md = EVP_MD_CTX_new();
    bool ok = len == (int)sizeof(k_spki) + 65 && md &&
              EVP_DigestSignInit(md, NULL, EVP_sha256(), NULL, own->key) == 1 &&
              EVP_DigestSign(md, sig, &sig_len, (const uint8_t *)text, (size_t)n) == 1;
    if (ok) {
        EVP_EncodeBlock((uint8_t *)out->key, der + sizeof(k_spki), 65);
        EVP_EncodeBlock((uint8_t *)out->sig, sig, (int)sig_len);
    }
    EVP_MD_CTX_free(md);
    OPENSSL_free(der);
    return ok;
}

/* The bytes of one base64 text, or -1. */
static int unbase64(const char *in, uint8_t *out, size_t cap) {
    size_t len = strlen(in);
    if (!len || len % 4 || len / 4 * 3 > cap) return -1;
    int n = EVP_DecodeBlock(out, (const uint8_t *)in, (int)len);
    if (n < 0) return -1;
    return n - (in[len - 1] == '=') - (in[len - 2] == '=');
}

bool gd_node_done_check(const gd_node_done_t *d) {
    uint8_t der[sizeof(k_spki) + 80], sig[96], hash[32];
    memcpy(der, k_spki, sizeof(k_spki));
    if (!gd_node_job_valid(d->job) || strlen(d->key) != 88 || unbase64(d->key, der + sizeof(k_spki), 80) != 65) {
        return false;
    }
    char id[TR_NEARBY_ID_LEN + 1];
    if (EVP_Digest(der, sizeof(k_spki) + 65, hash, NULL, EVP_sha256(), NULL) != 1) return false;
    for (size_t i = 0; i < TR_NEARBY_ID_LEN / 2; ++i) snprintf(id + 2 * i, 3, "%02x", hash[i]);
    if (strcmp(id, d->by) != 0) return false;
    int sig_len = unbase64(d->sig, sig, sizeof(sig));
    const uint8_t *p = der;
    EVP_PKEY *key = sig_len > 0 ? d2i_PUBKEY(NULL, &p, (long)(sizeof(k_spki) + 65)) : NULL;
    char text[128];
    int n = text_of(d->job, d->at, text);
    EVP_MD_CTX *md = EVP_MD_CTX_new();
    bool ok = key && md && EVP_DigestVerifyInit(md, NULL, EVP_sha256(), NULL, key) == 1 &&
              EVP_DigestVerify(md, sig, (size_t)sig_len, (const uint8_t *)text, (size_t)n) == 1;
    EVP_MD_CTX_free(md);
    EVP_PKEY_free(key);
    return ok;
}
