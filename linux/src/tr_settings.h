#pragma once

#include "tr_json.h"

#include <arpa/inet.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define TR_DIRECT_DEFAULT_PORT 7444
#define TR_LOCAL_KEY_HEADER "X-GhostDesk-Local"
#define TR_LOCAL_KEY_BYTES 32
#define TR_LOCAL_KEY_HEX_LEN (TR_LOCAL_KEY_BYTES * 2)

typedef struct {
    bool enabled;
    bool has_enabled;
    bool anywhere; /* the owner chose the link: it is not held to private and Tailscale addresses */
    uint16_t port;
    char token[65];
} tr_direct_settings_t;

/* Loopback, private, link-local or Tailscale. */
static inline bool tr_settings_is_private_address(const char *ip) {
    uint8_t b[16];
    if (!ip) return false;
    if (inet_pton(AF_INET, ip, b) == 1) {
        return b[0] == 127 || b[0] == 10 || (b[0] == 172 && (b[1] & 0xF0) == 16) || (b[0] == 192 && b[1] == 168) ||
               (b[0] == 169 && b[1] == 254) || (b[0] == 100 && (b[1] & 0xC0) == 64);
    }
    if (inet_pton(AF_INET6, ip, b) != 1) return false;
    bool loopback = b[15] == 1;
    for (int i = 0; i < 15; ++i) loopback = loopback && b[i] == 0;
    return loopback || (b[0] == 0xFE && (b[1] & 0xC0) == 0x80) || (b[0] & 0xFE) == 0xFC;
}

bool tr_settings_config_dir(char *out, size_t cap);
bool tr_settings_path(char *out, size_t cap);
bool tr_settings_local_key_path(char *out, size_t cap);
bool tr_settings_is_valid_local_key(const char *key);
bool tr_settings_write_local_key(const char *key);
bool tr_settings_read_local_key(char *out, size_t cap);
void tr_settings_remove_local_key(const char *expected_key);
int tr_settings_lock_acquire(const char *path);
void tr_settings_lock_release(int lock_fd);
bool tr_settings_write_atomic_0600(const char *path, const char *data, size_t len);

bool tr_settings_is_valid_direct_port(int port, uint16_t host_port);
bool tr_settings_parse_direct_port_jv(const tr_jv_t *v, uint16_t host_port, uint16_t *port_out);

void tr_settings_load_direct(tr_direct_settings_t *out);
bool tr_settings_resolve_direct_enabled(const tr_direct_settings_t *cfg);
bool tr_settings_save_direct(const tr_direct_settings_t *cfg);

bool tr_settings_load_share_tab_is_direct(void);
bool tr_settings_save_share_tab_is_direct(bool is_direct);
bool tr_settings_load_auto_update(void);
/* "nearbyOuter": look behind the router (contract R2). True unless the file says false. */
bool tr_settings_load_look_behind(void);
bool tr_settings_save_auto_update(bool enabled);

#ifdef __cplusplus
}
#endif
