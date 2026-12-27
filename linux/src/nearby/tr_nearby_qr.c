#define TR_NEARBY_INTERNAL
#include "tr_nearby.h"

#include <arpa/inet.h>
#include <openssl/crypto.h>
#include <openssl/rand.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER; /* guards every tr_nearby_qr_t */

/* ---- the shown codes ---- */

static void forget(tr_nearby_qr_t *q, size_t kind) {
    OPENSSL_cleanse(q->token[kind], sizeof(q->token[kind]));
    q->until_ms[kind] = 0;
}

bool tr_nearby_qr_show(tr_nearby_qr_t *q, tr_nearby_qr_kind_t kind, int64_t now_ms,
                       char token[TR_NEARBY_QR_TOKEN_LEN + 1]) {
    uint8_t bytes[TR_NEARBY_QR_TOKEN_LEN / 2];
    if (RAND_bytes(bytes, sizeof(bytes)) != 1) return false;
    for (size_t i = 0; i < sizeof(bytes); ++i) snprintf(token + 2 * i, 3, "%02x", bytes[i]);
    OPENSSL_cleanse(bytes, sizeof(bytes));
    pthread_mutex_lock(&g_mu);
    memcpy(q->token[kind], token, TR_NEARBY_QR_TOKEN_LEN + 1);
    q->until_ms[kind] = now_ms + TR_NEARBY_QR_LIFE_MS;
    pthread_mutex_unlock(&g_mu);
    return true;
}

void tr_nearby_qr_hide(tr_nearby_qr_t *q, tr_nearby_qr_kind_t kind) {
    pthread_mutex_lock(&g_mu);
    forget(q, kind);
    pthread_mutex_unlock(&g_mu);
}

static void wrong_token(tr_nearby_qr_t *q, int64_t now_ms) {
    q->wrong_ms[q->wrong++ % TR_NEARBY_QR_WRONG_MAX] = now_ms;
    if (q->wrong < TR_NEARBY_QR_WRONG_MAX) return;
    /* The next place of the ring holds the oldest of the latest five. */
    if (now_ms - q->wrong_ms[q->wrong % TR_NEARBY_QR_WRONG_MAX] >= TR_NEARBY_QR_WRONG_MS) return;
    for (size_t i = 0; i < TR_NEARBY_QR_KINDS; ++i) forget(q, i);
    q->wrong = 0;
}

bool tr_nearby_qr_take(tr_nearby_qr_t *q, tr_nearby_qr_kind_t kind, const char *token, int64_t now_ms) {
    pthread_mutex_lock(&g_mu);
    if (q->until_ms[kind] != 0 && now_ms >= q->until_ms[kind]) forget(q, kind);
    bool right = q->until_ms[kind] != 0 && token && strlen(token) == TR_NEARBY_QR_TOKEN_LEN &&
                 CRYPTO_memcmp(token, q->token[kind], TR_NEARBY_QR_TOKEN_LEN) == 0;
    if (right) forget(q, kind);
    else wrong_token(q, now_ms);
    pthread_mutex_unlock(&g_mu);
    return right;
}

/* ---- the text ---- */

static void percent(const char *in, size_t len, char *out, size_t cap) {
    size_t o = 0;
    for (size_t i = 0; i < len && o + 4 <= cap; ++i) {
        const unsigned char c = (unsigned char)in[i];
        const bool plain = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                           c == '-' || c == '.' || c == '_' || c == '~';
        o += (size_t)snprintf(out + o, cap - o, plain ? "%c" : "%%%02X", c);
    }
    out[o] = '\0';
}

/* False when it does not fit into a picture. */
static bool write_text(char text[TR_NEARBY_QR_TEXT_MAX + 1], char kind, const char *id, const char *user,
                       size_t user_len, const char *token, const tr_nearby_hello_t *own, size_t addresses,
                       uint16_t port) {
    char name[TR_NEARBY_USER_CAP * 3 + 1];
    percent(user, user_len, name, sizeof(name));
    size_t o = (size_t)snprintf(text, TR_NEARBY_QR_TEXT_MAX + 1, "lightsout://add?v=1&k=%c&id=%s&u=%s&t=%s&a=",
                                kind, id, name, token);
    for (size_t i = 0; i < addresses && o <= TR_NEARBY_QR_TEXT_MAX; ++i) {
        o += (size_t)snprintf(text + o, TR_NEARBY_QR_TEXT_MAX + 1 - o, "%s%s:%u", i ? "," : "", own->ips[i],
                              (unsigned)port);
    }
    return o <= TR_NEARBY_QR_TEXT_MAX;
}

const char *tr_nearby_qr_new(tr_nearby_t *n, tr_nearby_qr_kind_t kind, char text[TR_NEARBY_QR_TEXT_MAX + 1]) {
    char user[TR_NEARBY_USER_CAP] = "", token[TR_NEARBY_QR_TOKEN_LEN + 1];
    tr_nearby_own_user(n, user);
    if (kind == TR_NEARBY_QR_DEVICE && !user[0]) return "Set a username and passkey first.";
    if (!user[0]) snprintf(user, sizeof(user), "%s", tr_nearby_name(n));
    const uint16_t port = tr_nearby_open_port(n);
    if (!port) return "This computer is hidden, so a code cannot reach it.";
    if (!tr_nearby_qr_show(&n->qr, kind, tr_nearby_now_ms(), token)) return "No code could be made.";
    tr_nearby_hello_t own = {0}; /* our own network first, then Tailscale */
    tr_nearby_mesh_fill_hello(n, "", &own);
    size_t addresses = own.ip_count < TR_NEARBY_PEER_IPS_MAX ? own.ip_count : TR_NEARBY_PEER_IPS_MAX;
    size_t len = strlen(user);
    /* A long name gives up addresses first, the id still finds the device, and then its end. */
    while (!write_text(text, kind == TR_NEARBY_QR_DEVICE ? 'd' : 'f', tr_nearby_id(n), user, len, token, &own,
                       addresses, port)) {
        if (addresses > 1) {
            addresses--;
        } else if (len > 0) {
            do len--;
            while (len > 0 && ((unsigned char)user[len] & 0xC0) == 0x80);
        } else {
            return "No code could be made.";
        }
    }
    OPENSSL_cleanse(token, sizeof(token));
    return NULL;
}

void tr_nearby_qr_end(tr_nearby_t *n, tr_nearby_qr_kind_t kind) { tr_nearby_qr_hide(&n->qr, kind); }

/* ---- joining the account ---- */

/* {"type":"account","user","secret"}, framed by hand so that every copy is wiped. */
static void send_account(tr_nearby_tls_t *t, const tr_nearby_account_t *account) {
    tr_jb_t jb;
    tr_jb_init(&jb, 1024); /* enough: growing would leave a copy behind */
    tr_jb_obj_begin(&jb);
    tr_jb_kv_str(&jb, "type", "account");
    tr_jb_kv_str(&jb, "user", account->user);
    tr_jb_kv_str(&jb, "secret", account->secret);
    tr_jb_obj_end(&jb);
    size_t len = 0;
    char *json = tr_jb_take(&jb, &len);
    char frame[1024];
    if (json && len <= sizeof(frame) - 4) {
        const uint32_t be = htonl((uint32_t)len);
        memcpy(frame, &be, 4);
        memcpy(frame + 4, json, len);
        (void)tr_nearby_tls_write(t, frame, len + 4, TR_NEARBY_HANDSHAKE_MS);
        OPENSSL_cleanse(frame, sizeof(frame));
    }
    if (json) OPENSSL_cleanse(json, len);
    free(json);
}

void tr_nearby_qr_join(tr_nearby_t *n, tr_nearby_tls_t *t, const char *peer_id, uint32_t addr, const char *json,
                       size_t len, const char *refusal) {
    char token[TR_NEARBY_QR_TOKEN_LEN + 1] = "";
    tr_nearby_account_t account = {0};
    /* Never over Bluetooth, and without an account there is nothing to give. */
    if (!refusal && (tr_nearby_key_is_bluetooth(addr) || !tr_nearby_join_parse(json, len, token) || !n->trust ||
                     !tr_nearby_trust_account(n->trust, &account) ||
                     !tr_nearby_qr_take(&n->qr, TR_NEARBY_QR_DEVICE, token, tr_nearby_now_ms()))) {
        refusal = "invalid";
    }
    if (refusal) {
        (void)tr_nearby_frame_write(t, tr_nearby_reply_build("refuse", refusal, 0), TR_NEARBY_HANDSHAKE_MS);
    } else {
        /* One that the owner removed before could not pair with the account it gets. */
        if (tr_nearby_trust_removed(n->trust, peer_id)) (void)tr_nearby_trust_allow(n->trust, peer_id);
        send_account(t, &account);
    }
    OPENSSL_cleanse(&account, sizeof(account));
    OPENSSL_cleanse(token, sizeof(token));
    tr_nearby_tls_close(t, true);
}
