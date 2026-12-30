/* What goes out and comes in under the keys of R6: the device's signature, the addresses, the endpoint
 * record, the events of the relays, and mail. */
#define TR_NEARBY_INTERNAL
#define GD_NET_INTERNAL
#include "gd_dir.h"
#include "gd_net.h"
#include "gd_servers.h"

#include "nearby/tr_reach.h"

#include <openssl/rand.h>
#include <openssl/x509.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define OUTBOX_MS 60000

/* ---- keys and records ---- */

bool gd_net_keys(const char *user, const char *code, lo_find_t *out) {
    char folded[TR_NEARBY_USER_CAP], code16[17];
    size_t i = 0;
    for (; user[i] && i + 1 < sizeof(folded); ++i) {
        folded[i] = user[i] >= 'A' && user[i] <= 'Z' ? (char)(user[i] - 'A' + 'a') : user[i];
    }
    folded[i] = '\0';
    snprintf(code16, sizeof(code16), "%.16s", code);
    return lo_find_keys(folded, code16, out);
}

/* SubjectPublicKeyInfo of an uncompressed P-256 point, up to the point's 04. */
static const uint8_t k_spki[] = {0x30, 0x59, 0x30, 0x13, 0x06, 0x07, 0x2A, 0x86, 0x48, 0xCE, 0x3D, 0x02, 0x01, 0x06,
                                 0x08, 0x2A, 0x86, 0x48, 0xCE, 0x3D, 0x03, 0x01, 0x07, 0x03, 0x42, 0x00};

static bool sign_record(void *user, const uint8_t *msg, size_t len, uint8_t sig[LO_SIG_MAX], size_t *sig_len) {
    struct gd_net *net = user;
    EVP_MD_CTX *md = EVP_MD_CTX_new();
    size_t n = LO_SIG_MAX;
    bool ok = md && EVP_DigestSignInit(md, NULL, EVP_sha256(), NULL, net->n->identity.key) == 1 &&
              EVP_DigestSign(md, sig, &n, msg, len) == 1;
    EVP_MD_CTX_free(md);
    *sig_len = n;
    return ok;
}

static bool check_record(void *user, const char *id, const uint8_t key[65], const uint8_t *msg, size_t len,
                         const uint8_t *sig, size_t sig_len) {
    (void)user;
    uint8_t der[sizeof(k_spki) + 65], hash[32];
    char own[TR_NEARBY_ID_LEN + 1];
    memcpy(der, k_spki, sizeof(k_spki));
    memcpy(der + sizeof(k_spki), key, 65);
    if (EVP_Digest(der, sizeof(der), hash, NULL, EVP_sha256(), NULL) != 1) return false;
    for (size_t i = 0; i < TR_NEARBY_ID_LEN / 2; ++i) snprintf(own + 2 * i, 3, "%02x", hash[i]);
    if (strcmp(own, id) != 0) return false;
    const uint8_t *p = der;
    EVP_PKEY *pair = d2i_PUBKEY(NULL, &p, (long)sizeof(der));
    EVP_MD_CTX *md = EVP_MD_CTX_new();
    bool ok = pair && md && EVP_DigestVerifyInit(md, NULL, EVP_sha256(), NULL, pair) == 1 &&
              EVP_DigestVerify(md, sig, sig_len, msg, len) == 1;
    EVP_MD_CTX_free(md);
    EVP_PKEY_free(pair);
    return ok;
}

lo_signer_t gd_net_signer(struct gd_net *net) {
    return (lo_signer_t){.sign = sign_record, .check = check_record, .user = net};
}

int gd_net_endpoints(struct gd_net *net, lo_addr_t out[LO_EP_MAX]) {
    int count = 0;
    if (net->lo && lo_net_outside(net->lo, &out[0])) count = 1;
    for (size_t i = 0; i < net->local_count && count < LO_EP_MAX; ++i) {
        lo_addr_t a = {.port = net->port};
        memcpy(a.ip, &net->local[i], 4);
        if (!count || memcmp(out[0].ip, a.ip, 4) != 0) out[count++] = a;
    }
    lo_addr_t rel;
    if (gd_net_relay_addr(net, &rel)) {
        if (count == LO_EP_MAX) count = LO_EP_MAX - 1;
        out[count++] = rel;
    }
    return count;
}

void gd_net_post(struct gd_net *net, int kind, const uint8_t to[32], const uint8_t *data, size_t len) {
    if (kind == LO_NOSTR_KNOCK && net->dir) (void)gd_dir_post(net->dir, to, data, len);
    for (size_t i = 0; i < NET_QUEUE; ++i) {
        net_item_t *it = &net->outbox[i];
        if (it->kind) continue;
        if (!(it->data = malloc(len))) return;
        memcpy(it->data, data, len);
        memcpy(it->to, to, 32);
        it->len = len;
        it->made_ms = tr_nearby_now_ms();
        it->kind = kind;
        return;
    }
}

bool gd_net_own_key(struct gd_net *net, uint8_t out[32]) {
    if (!net || !out) return false;
    pthread_mutex_lock(&net->mu);
    bool ok = net->own_user[0] != '\0';
    if (ok) memcpy(out, net->own.nostr_public, 32);
    pthread_mutex_unlock(&net->mu);
    return ok;
}

void gd_net_heard_posted(struct gd_net *net, const uint8_t *data, size_t len) {
    if (!net || !data || !len) return;
    pthread_mutex_lock(&net->mu);
    if (net->active && net->lo) gd_net_people_heard(net, data, len);
    pthread_mutex_unlock(&net->mu);
    gd_net_wake(net);
}

/* ---- relays ---- */

void gd_net_relay_message(void *user, gd_net_ws_t *w, const char *text, size_t len) {
    struct gd_net *net = user;
    if (!text) { /* open: ask for what is for us */
        char req[400];
        int64_t now = (int64_t)time(NULL);
        int64_t since = net->mail_seen ? net->mail_seen - 2 * 24 * 3600 : now - 7 * 24 * 3600;
        size_t n = lo_nostr_req("lo", net->own.nostr_public, now, since, req, sizeof(req));
        if (n) (void)gd_net_ws_send(w, req, n);
        net->news = true;
        return;
    }
    uint8_t *content = malloc(LO_NOSTR_MAIL_MAX);
    lo_nostr_msg_t m;
    if (content && lo_nostr_read(text, len, &m, content, LO_NOSTR_MAIL_MAX) == LO_NOSTR_EVENT &&
        memcmp(m.to, net->own.nostr_public, 32) == 0) {
        if (m.kind == LO_NOSTR_KNOCK) {
            gd_net_people_heard(net, content, m.content_len);
        } else if (m.kind == LO_NOSTR_MAIL) {
            size_t i = 0;
            while (i < 64 && strcmp(net->seen[i], m.id) != 0) ++i;
            if (i == 64) {
                memcpy(net->seen[net->seen_next++ % 64], m.id, sizeof(m.id));
                gd_net_people_mail(net, content, m.content_len);
                int64_t now = (int64_t)time(NULL);
                if (m.created <= now + 600 && m.created > net->mail_seen) {
                    net->mail_seen = m.created;
                    gd_net_save(net);
                }
            }
        }
    }
    free(content);
}

/* Each queued item as one event to every open relay. */
void gd_net_send_outbox(struct gd_net *net, int64_t now) {
    size_t open = 0;
    for (size_t i = 0; i < net->ws_count; ++i) open += gd_net_ws_open(net->ws[i]);
    for (size_t i = 0; i < NET_QUEUE; ++i) {
        net_item_t *it = &net->outbox[i];
        if (!it->kind) continue;
        int64_t limit = it->kind == LO_NOSTR_MAIL ? OUTBOX_MS : OUTBOX_MS / 4; /* a knock ages */
        if (!open && now - it->made_ms < limit) continue;
        size_t cap = it->len * 2 + 1024;
        char *event = open ? malloc(cap) : NULL;
        uint8_t rnd[64];
        gd_net_random(net, rnd, sizeof(rnd));
        int64_t at = (int64_t)time(NULL);
        size_t n = event ? lo_nostr_event(rnd, it->kind, at, it->to,
                                          it->kind == LO_NOSTR_MAIL ? at + 7 * 24 * 3600 : 0, it->data, it->len,
                                          event, cap)
                         : 0;
        for (size_t k = 0; n && k < net->ws_count; ++k) (void)gd_net_ws_send(net->ws[k], event, n);
        lo_wipe(rnd, sizeof(rnd));
        free(event);
        free(it->data);
        *it = (net_item_t){0};
    }
}

static void put_done(void *user, const lo_dht_result_t *result) { (void)user, (void)result; }

void gd_net_knock_item(void *user, const lo_dht_result_t *result) {
    if (result->value) gd_net_people_heard(user, result->value, result->len);
}

/* The endpoint record (R6): our addresses and up to two nodes that we have a channel to. */
void gd_net_publish(struct gd_net *net) {
    if (tr_nearby_trust_who(net->trust) == TR_NEARBY_WHO_NOBODY) return;
    lo_record_t r = {.at = (int64_t)time(NULL)};
    snprintf(r.id, sizeof(r.id), "%s", net->n->identity.id);
    uint8_t *der = NULL;
    int len = i2d_PUBKEY(net->n->identity.key, &der);
    if (len == (int)sizeof(k_spki) + 65) memcpy(r.key, der + sizeof(k_spki), 65);
    OPENSSL_free(der);
    r.ep_count = gd_net_endpoints(net, r.ep);
    if (tr_reach_is_node(net->n)) { /* a node names itself */
        snprintf(r.node[r.node_count].id, sizeof(r.node[0].id), "%s", r.id);
        r.node_count = 1;
    }
    tr_reach_peer_t peers[16];
    size_t count = tr_reach_peers(net->n, peers, 16);
    for (size_t i = 0; i < count && r.node_count < 2; ++i) {
        if (peers[i].node) snprintf(r.node[r.node_count++].id, sizeof(r.node[0].id), "%s", peers[i].id);
    }
    uint8_t nonce[24], sealed[LO_DHT_VALUE_MAX];
    gd_net_random(net, nonce, sizeof(nonce));
    lo_signer_t signer = gd_net_signer(net);
    size_t n = lo_record_seal(&r, NULL, &signer, net->own.seal, nonce, sealed, sizeof(sealed));
    if (n) (void)lo_net_dht_put(net->lo, net->own.sign_seed, "ep", sealed, n, r.at, put_done, net);
}

/* ---- mail ---- */

static bool relays_open(const struct gd_net *net) {
    for (size_t i = 0; i < net->ws_count; ++i) {
        if (gd_net_ws_open(net->ws[i])) return true;
    }
    return false;
}

bool gd_net_post_devices(struct gd_net *net, const char (*devices)[TR_NEARBY_ID_LEN + 1], size_t count,
                         const uint8_t *plain, size_t len) {
    bool any = false;
    uint8_t *sealed = malloc(len + LO_SEAL_EXTRA);
    pthread_mutex_lock(&net->mu);
    for (size_t i = 0; sealed && relays_open(net) && i < count; ++i) {
        const net_target_t *t = gd_net_target_by_id(net, devices[i]);
        uint8_t nonce[24];
        if (!t || RAND_bytes(nonce, sizeof(nonce)) != 1) continue;
        size_t n = lo_seal(t->keys.seal, nonce, plain, len, sealed, len + LO_SEAL_EXTRA);
        if (!n) continue;
        gd_net_post(net, LO_NOSTR_MAIL, t->keys.nostr_public, sealed, n);
        any = true;
    }
    pthread_mutex_unlock(&net->mu);
    free(sealed);
    if (any) gd_net_wake(net);
    return any;
}

bool gd_net_mail(gd_net_t *net, const char *job, const char (*devices)[TR_NEARBY_ID_LEN + 1], size_t count,
                 const uint8_t *data, size_t len) {
    if (!net || !job || strlen(job) != 64 || !len || len > GD_NET_MAIL_MAX) return false;
    uint8_t *plain = malloc(len + 65);
    if (!plain) return false;
    plain[0] = 'J';
    memcpy(plain + 1, job, 64);
    memcpy(plain + 65, data, len);
    bool ok = gd_net_post_devices(net, devices, count, plain, len + 65);
    free(plain);
    return ok;
}

void gd_net_people_mail(struct gd_net *net, const uint8_t *sealed, size_t len) {
    uint8_t *plain = malloc(len + 1);
    size_t n = plain ? lo_open(net->own.seal, sealed, len, plain, len) : 0;
    net_item_t *it = NULL;
    for (size_t i = 0; i < NET_QUEUE && !it; ++i) {
        if (!net->inbox[i].kind) it = &net->inbox[i];
    }
    size_t head = n && plain[0] == 'J' ? 65 : 1;
    if (it && n > head && (plain[0] == 'J' || plain[0] == 'D') && (it->data = malloc(n - head))) {
        memcpy(it->data, plain + head, n - head);
        it->len = n - head;
        it->job[0] = '\0';
        if (plain[0] == 'J') {
            memcpy(it->job, plain + 1, 64);
            it->job[64] = '\0';
        }
        it->kind = plain[0];
    }
    free(plain);
}
