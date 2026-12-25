#define TR_NEARBY_WIRE_INTERNAL
#include "tr_nearby_wire.h"

#include <stdio.h>
#include <string.h>

/* The messages of pairing. */

/* Exactly `len` bytes, in lowercase, so that every value has one spelling. */
static bool hex_jv(const tr_jv_t *v, uint8_t *out, size_t len) {
    static const char digits[] = "0123456789abcdef";
    if (!tr_jv_is_str(v) || v->u.str.len != len * 2) return false;
    for (size_t i = 0; i < len * 2; ++i) {
        const char *p = v->u.str.s[i] ? strchr(digits, v->u.str.s[i]) : NULL;
        if (!p) return false;
        out[i / 2] = (uint8_t)(out[i / 2] << 4 | (p - digits));
    }
    return true;
}

static void kv_hex(tr_jb_t *jb, const char *key, const uint8_t *bytes, size_t len) {
    char hex[TR_NEARBY_SRP_LEN * 2 + 1];
    for (size_t i = 0; i < len; ++i) snprintf(hex + i * 2, 3, "%02x", bytes[i]);
    tr_jb_kv_str(jb, key, hex);
}

bool tr_nearby_pair_parse(const char *json, size_t len, tr_nearby_pair_ask_t *out) {
    memset(out, 0, sizeof(*out));
    tr_jv_t *root = tr_nearby_wire_parse(json, len);
    if (!root) return false;
    const tr_jv_t *v = tr_jv_get(root, "v"), *device = tr_jv_get(root, "device"),
                  *name = tr_jv_get(root, "name"), *method = tr_jv_get(root, "method");
    out->passkey = tr_nearby_wire_is(method, "passkey");
    bool ok = tr_jv_is_int(v) && v->u.num.i == 1 && tr_nearby_wire_is(tr_jv_get(root, "type"), "pair") &&
              tr_jv_is_str(name) &&
              tr_nearby_wire_text(name->u.str.s, name->u.str.len, out->name, sizeof(out->name)) &&
              tr_jv_is_str(device) &&
              (out->passkey ? hex_jv(tr_jv_get(root, "a"), out->a, sizeof(out->a))
                            : tr_nearby_wire_is(method, "compare") &&
                                  hex_jv(tr_jv_get(root, "commit"), out->commit, sizeof(out->commit)));
    if (ok) {
        snprintf(out->device, sizeof(out->device), "%s",
                 tr_nearby_wire_is(device, "phone") ? "phone" : "desktop");
    } else {
        memset(out, 0, sizeof(*out));
    }
    tr_json_free(root);
    return ok;
}

char *tr_nearby_pair_build(const tr_nearby_pair_ask_t *ask) {
    char name[sizeof(ask->name)];
    if (!tr_nearby_wire_text(ask->name, strnlen(ask->name, sizeof(ask->name)), name, sizeof(name))) {
        return NULL;
    }
    tr_jb_t jb;
    tr_jb_init(&jb, 1024);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_int(&jb, "v", 1);
    tr_jb_kv_str(&jb, "type", "pair");
    tr_jb_kv_str(&jb, "name", name);
    tr_jb_kv_str(&jb, "device", strcmp(ask->device, "phone") == 0 ? "phone" : "desktop");
    tr_jb_kv_str(&jb, "method", ask->passkey ? "passkey" : "compare");
    if (ask->passkey) kv_hex(&jb, "a", ask->a, sizeof(ask->a));
    else kv_hex(&jb, "commit", ask->commit, sizeof(ask->commit));
    tr_jb_obj_end(&jb);
    return tr_jb_take(&jb, NULL);
}

/* What each step carries, in the order of tr_nearby_step_kind_t. */
static const struct {
    const char *type;
    const char *hash; /* name of the field that `hash` holds; NULL: none */
    bool challenge;
} k_steps[] = {
    {"nonce", "nonce", false}, {"reveal", "nonce", false}, {"confirm", NULL, false},
    {"challenge", NULL, true}, {"proof", "proof", false},  {"paired", "proof", false},
};

#define STEPS (sizeof(k_steps) / sizeof(k_steps[0]))

bool tr_nearby_step_parse(const char *json, size_t len, tr_nearby_step_t *out) {
    memset(out, 0, sizeof(*out));
    tr_jv_t *root = tr_nearby_wire_parse(json, len);
    size_t i = 0;
    while (root && i < STEPS && !tr_nearby_wire_is(tr_jv_get(root, "type"), k_steps[i].type)) ++i;
    bool ok = root && i < STEPS &&
              (!k_steps[i].hash || hex_jv(tr_jv_get(root, k_steps[i].hash), out->hash, sizeof(out->hash))) &&
              (!k_steps[i].challenge || (hex_jv(tr_jv_get(root, "salt"), out->salt, sizeof(out->salt)) &&
                                         hex_jv(tr_jv_get(root, "b"), out->b, sizeof(out->b))));
    if (ok) out->kind = (tr_nearby_step_kind_t)i;
    else memset(out, 0, sizeof(*out));
    tr_json_free(root);
    return ok;
}

char *tr_nearby_step_build(const tr_nearby_step_t *step) {
    size_t i = (size_t)step->kind;
    if (i >= STEPS) return NULL;
    tr_jb_t jb;
    tr_jb_init(&jb, 1024);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_str(&jb, "type", k_steps[i].type);
    if (k_steps[i].hash) kv_hex(&jb, k_steps[i].hash, step->hash, sizeof(step->hash));
    if (k_steps[i].challenge) {
        kv_hex(&jb, "salt", step->salt, sizeof(step->salt));
        kv_hex(&jb, "b", step->b, sizeof(step->b));
    }
    tr_jb_obj_end(&jb);
    return tr_jb_take(&jb, NULL);
}
