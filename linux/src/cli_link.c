#include "cli_link.h"
#include "tr_tailscale.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

static bool is_code_token(const char *tok) {
    if (!tok || !tok[0]) return false;
    size_t len = strlen(tok);
    if (len > 32) return false;
    for (size_t i = 0; i < len; ++i) {
        unsigned char c = (unsigned char)tok[i];
        if (!isupper(c) && !isdigit(c) && c != '-') return false;
    }
    return true;
}

bool gd_cli_resolve_link(const tr_jv_t *status_root,
                         const char *preferred_ip,
                         char *out,
                         size_t cap) {
    if (!status_root || !out || cap == 0) return false;
    out[0] = '\0';
    const tr_jv_t *direct = tr_jv_get(status_root, "direct");
    bool direct_enabled = tr_jv_bool(tr_jv_get(direct, "enabled"), false);
    int64_t dport = tr_jv_i64(tr_jv_get(direct, "port"), 7444);
    if (dport <= 0 || dport > 65535) dport = 7444;
    const char *token = tr_jv_str(tr_jv_get(direct, "token"), "");
    const char *url = tr_jv_str(tr_jv_get(status_root, "url"), "");

    if (direct_enabled && token[0]) {
        char pref_buf[1][64];
        const char *best_ip = "";
        if (preferred_ip != NULL) {
            best_ip = preferred_ip;
        } else if (tr_tailscale_local_ipv4s(pref_buf, 1) > 0 && pref_buf[0][0]) {
            best_ip = pref_buf[0];
        }
        if (!best_ip[0]) {
            const tr_jv_t *lan = tr_jv_get(status_root, "lan");
            if (tr_jv_is_arr(lan) && tr_jv_len(lan) > 0) {
                best_ip = tr_jv_str(tr_jv_get(tr_jv_at(lan, 0), "ip"), "");
            }
        }
        if (best_ip[0]) {
            if (is_code_token(token)) {
                snprintf(out, cap, "http://%s:%lld/T/%s",
                         best_ip, (long long)dport, token);
            } else {
                snprintf(out, cap, "http://%s:%lld/?token=%s",
                         best_ip, (long long)dport, token);
            }
            return true;
        }
    }

    /* Without a direct address the reported URL is the link, loopback included. */
    if (url[0]) {
        snprintf(out, cap, "%s", url);
        return true;
    }

    return false;
}

bool gd_cli_print_link(const tr_jv_t *status_root) {
    char link[256];
    if (!gd_cli_resolve_link(status_root, NULL, link, sizeof(link))) return false;
    const tr_jv_t *direct = tr_jv_get(status_root, "direct");
    const char *code = tr_jv_str(tr_jv_get(direct, "token"), "");
    printf("\n  Open in a browser: %s\n", link);
    if (code[0]) printf("  Code: %s\n", code);
    printf("\n");
    return true;
}
