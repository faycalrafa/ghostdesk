#include "cli_qr.h"
#include "MiniQr.h"
#include "tr_tailscale.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static bool is_qr_alnum_token(const char *tok) {
    if (!tok || !tok[0]) return false;
    size_t len = strlen(tok);
    if (len > 32) return false;
    for (size_t i = 0; i < len; ++i) {
        unsigned char c = (unsigned char)tok[i];
        if (!isupper(c) && !isdigit(c) && c != '-') return false;
    }
    return true;
}

static bool is_loopback_url(const char *url) {
    if (!url || !url[0]) return false;
    return strncmp(url, "http://127.", 11) == 0 ||
           strncmp(url, "https://127.", 12) == 0 ||
           strncmp(url, "http://localhost", 16) == 0 ||
           strncmp(url, "https://localhost", 17) == 0;
}

static void copy_str(char *dst, size_t cap, const char *src) {
    if (!dst || cap == 0) return;
    snprintf(dst, cap, "%s", src ? src : "");
}

bool gd_cli_resolve_qr_url(const tr_jv_t *status_root,
                           const char *preferred_ip,
                           char *qr_out,
                           size_t qr_cap,
                           char *display_out,
                           size_t disp_cap) {
    if (!status_root || !qr_out || qr_cap == 0 || !display_out || disp_cap == 0) {
        return false;
    }
    qr_out[0] = '\0';
    display_out[0] = '\0';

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
            if (is_qr_alnum_token(token)) {
                snprintf(display_out, disp_cap, "http://%s:%lld/T/%s",
                         best_ip, (long long)dport, token);
                snprintf(qr_out, qr_cap, "HTTP://%s:%lld/T/%s",
                         best_ip, (long long)dport, token);
            } else {
                snprintf(display_out, disp_cap, "http://%s:%lld/?token=%s",
                         best_ip, (long long)dport, token);
                copy_str(qr_out, qr_cap, display_out);
            }
            return true;
        }
    }

    if (url[0] && !is_loopback_url(url)) {
        copy_str(qr_out, qr_cap, url);
        copy_str(display_out, disp_cap, url);
        return true;
    }

    if (url[0]) {
        copy_str(qr_out, qr_cap, url);
        copy_str(display_out, disp_cap, url);
        return true;
    }

    return false;
}

void gd_cli_print_terminal_qr(const char *qr_payload,
                              const char *display_url,
                              const char *code) {
    if (!qr_payload || !qr_payload[0]) return;
    const char *shown = (display_url && display_url[0]) ? display_url : qr_payload;

    uint8_t qr[MINIQR_BUF_LEN];
    if (!miniqr_encode((const uint8_t *)qr_payload, strlen(qr_payload), qr)) {
        printf("\n  URL (too long for terminal QR): %s\n", shown);
        if (code && code[0]) printf("  Session Code: %s\n", code);
        printf("\n");
        return;
    }

    bool use_ansi = (isatty(STDOUT_FILENO) != 0);
    int n = miniqr_getSize(qr);
    printf("\n");
    for (int y = -2; y < n + 2; y += 2) {
        printf("  ");
        if (use_ansi) fputs("\033[30;47m", stdout);
        for (int x = -2; x < n + 2; ++x) {
            bool top = (x >= 0 && y >= 0 && x < n && y < n) && miniqr_getModule(qr, x, y);
            bool bot = (x >= 0 && y + 1 >= 0 && x < n && y + 1 < n) && miniqr_getModule(qr, x, y + 1);
            if (top && bot) fputs("█", stdout);
            else if (top) fputs("▀", stdout);
            else if (bot) fputs("▄", stdout);
            else fputs(" ", stdout);
        }
        if (use_ansi) fputs("\033[0m", stdout);
        printf("\n");
    }
    printf("\n  Scan QR to connect: %s\n", shown);
    if (code && code[0]) {
        printf("  Session Code: %s\n", code);
    }
    printf("\n");
}

bool gd_cli_print_qr_from_status(const tr_jv_t *status_root) {
    if (!status_root) return false;
    char qr_buf[256];
    char disp_buf[256];
    if (!gd_cli_resolve_qr_url(status_root, NULL, qr_buf, sizeof(qr_buf),
                               disp_buf, sizeof(disp_buf))) {
        return false;
    }
    const tr_jv_t *direct = tr_jv_get(status_root, "direct");
    const char *code = tr_jv_str(tr_jv_get(direct, "token"), "");
    gd_cli_print_terminal_qr(qr_buf, disp_buf, code);
    return true;
}
