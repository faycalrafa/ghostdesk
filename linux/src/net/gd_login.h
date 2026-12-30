#pragma once

/* R16/R22 proof handshake and owner/invite `enter` shared by directory and post servers. */

#include "nearby/tr_nearby_identity.h"
#include "tr_json.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    GD_LOGIN_HELLO = 0,
    GD_LOGIN_PROVE,
    GD_LOGIN_ENTER,
    GD_LOGIN_READY,
    GD_LOGIN_DENIED,
    GD_LOGIN_FAILED,
} gd_login_state_t;

typedef enum {
    GD_LOGIN_EV_NONE = 0,
    GD_LOGIN_EV_SEND,
    GD_LOGIN_EV_WELCOME,
    GD_LOGIN_EV_DENIED,
    GD_LOGIN_EV_ERROR,
} gd_login_event_t;

typedef struct {
    gd_login_state_t state;
    char role[16];
    char region[33];
    bool open;
    bool feat_post;
    bool feat_wss;
    bool feat_limits;
    bool sent_enter;
} gd_login_t;

void gd_login_init(gd_login_t *l);
size_t gd_login_hello(char *out, size_t cap);
bool gd_login_build_prove(const tr_nearby_identity_t *ident, const char *list_id, const char *nonce,
                          char *out, size_t cap, size_t *out_len);
bool gd_login_build_enter(const char *code, char *out, size_t cap, size_t *out_len);
bool gd_login_build_listen(const uint8_t key[32], char *out, size_t cap, size_t *out_len);
bool gd_login_build_post(const uint8_t to[32], const uint8_t *data, size_t len, char *out, size_t cap, size_t *out_len);
int gd_login_b64_decode(const char *b64, uint8_t *out, size_t cap);

bool gd_login_health_ok(const char *body, size_t len);
bool gd_login_is_slug(const char *s);
bool gd_login_valid_url(const char *url, const char *scheme, bool allow_path);
bool gd_login_test_build(void);

gd_login_event_t gd_login_step(gd_login_t *l, const tr_nearby_identity_t *ident, const char *list_id,
                               const char *type, const tr_jv_t *msg, char *reply, size_t reply_cap, size_t *reply_len);
