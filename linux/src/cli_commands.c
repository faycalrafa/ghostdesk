#include "cli_commands.h"
#include "MiniQr.h"
#include "session/tr_isolated_session.h"
#include "session/tr_kde_power.h"
#include "session/tr_session_lock.h"
#include "tr_json.h"
#include "tr_proc.h"
#include "tr_settings.h"

#include <arpa/inet.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

static char *local_http_req(uint16_t port, const char *method, const char *path, const char *json_body) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return NULL;
    struct timeval tv = { .tv_sec = 2, .tv_usec = 0 };
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        close(fd);
        return NULL;
    }

    char local_key[TR_LOCAL_KEY_HEX_LEN + 1] = {0};
    bool has_key = tr_settings_read_local_key(local_key, sizeof(local_key));
    size_t blen = json_body ? strlen(json_body) : 0;

    char hdr[512];
    int hlen = snprintf(
        hdr, sizeof(hdr),
        "%s %s HTTP/1.0\r\n"
        "Host: 127.0.0.1:%u\r\n"
        "Origin: http://127.0.0.1:%u\r\n"
        "%s%s%s"
        "%s"
        "Content-Length: %zu\r\n"
        "Connection: close\r\n\r\n",
        method, path, (unsigned)port, (unsigned)port,
        has_key ? TR_LOCAL_KEY_HEADER ": " : "",
        has_key ? local_key : "",
        has_key ? "\r\n" : "",
        blen > 0 ? "Content-Type: application/json\r\n" : "",
        blen);
    if (hlen <= 0 || send(fd, hdr, (size_t)hlen, 0) != hlen) {
        close(fd);
        return NULL;
    }
    if (blen > 0 && send(fd, json_body, blen, 0) != (ssize_t)blen) {
        close(fd);
        return NULL;
    }

    size_t cap = 8192, len = 0;
    char *buf = (char *)malloc(cap);
    if (!buf) {
        close(fd);
        return NULL;
    }
    for (;;) {
        if (len + 1024 >= cap) {
            cap *= 2;
            char *nb = (char *)realloc(buf, cap);
            if (!nb) {
                free(buf);
                close(fd);
                return NULL;
            }
            buf = nb;
        }
        ssize_t n = recv(fd, buf + len, cap - len - 1, 0);
        if (n <= 0) break;
        len += (size_t)n;
    }
    close(fd);
    buf[len] = '\0';
    char *sep = strstr(buf, "\r\n\r\n");
    if (!sep) {
        free(buf);
        return NULL;
    }
    memmove(buf, sep + 4, strlen(sep + 4) + 1);
    return buf;
}

static uint16_t parse_port_opt(int argc, char **argv, uint16_t def) {
    for (int i = 0; i < argc; ++i) {
        if (strcmp(argv[i], "--port") == 0 && i + 1 < argc) {
            int p = atoi(argv[i + 1]);
            if (p > 0 && p <= 65535) return (uint16_t)p;
        }
    }
    return def;
}

static void print_terminal_qr(const char *url) {
    uint8_t qr[MINIQR_BUF_LEN];
    if (!miniqr_encode((const uint8_t *)url, strlen(url), qr)) {
        printf("URL (too long for terminal QR): %s\n", url);
        return;
    }
    int n = miniqr_getSize(qr);
    printf("\n");
    for (int y = -2; y < n + 2; y += 2) {
        printf("  ");
        for (int x = -2; x < n + 2; ++x) {
            bool top = (x >= 0 && y >= 0 && x < n && y < n) && miniqr_getModule(qr, x, y);
            bool bot = (x >= 0 && y + 1 >= 0 && x < n && y + 1 < n) && miniqr_getModule(qr, x, y + 1);
            if (top && bot) fputs("█", stdout);
            else if (top) fputs("▀", stdout);
            else if (bot) fputs("▄", stdout);
            else fputs(" ", stdout);
        }
        printf("\n");
    }
    printf("\n  %s\n\n", url);
}

int gd_cmd_qr(int argc, char **argv) {
    uint16_t port = parse_port_opt(argc, argv, 7442);
    char *body = local_http_req(port, "GET", "/api/status", NULL);
    if (!body) {
        fprintf(stderr, "GhostDesk is not running on port %u. Start it with: ghostdesk up\n", (unsigned)port);
        return 1;
    }
    tr_jv_t *root = tr_json_parse(body, strlen(body));
    free(body);
    const char *url = tr_jv_str(tr_jv_get(root, "url"), "");
    const tr_jv_t *direct = tr_jv_get(root, "direct");
    const char *code = tr_jv_str(tr_jv_get(direct, "token"), "");
    if (!url[0]) {
        tr_json_free(root);
        fprintf(stderr, "No viewer URL reported by GhostDesk.\n");
        return 1;
    }
    printf("GhostDesk Viewer QR\n");
    print_terminal_qr(url);
    if (code[0]) {
        printf("  Session Code: %s\n\n", code);
    }
    tr_json_free(root);
    return 0;
}

int gd_cmd_code(int argc, char **argv) {
    uint16_t port = parse_port_opt(argc, argv, 7442);
    bool raw = false;
    for (int i = 0; i < argc; ++i) {
        if (strcmp(argv[i], "--raw") == 0) raw = true;
    }
    char *body = local_http_req(port, "GET", "/api/status", NULL);
    if (!body) {
        fprintf(stderr, "GhostDesk is not running on port %u. Start it with: ghostdesk up\n", (unsigned)port);
        return 1;
    }
    tr_jv_t *root = tr_json_parse(body, strlen(body));
    free(body);
    const tr_jv_t *direct = tr_jv_get(root, "direct");
    const char *code = tr_jv_str(tr_jv_get(direct, "token"), "");
    bool enabled = tr_jv_bool(tr_jv_get(direct, "enabled"), false);
    int64_t dport = tr_jv_i64(tr_jv_get(direct, "port"), 7444);
    const char *url = tr_jv_str(tr_jv_get(root, "url"), "");

    if (!code[0]) {
        tr_json_free(root);
        fprintf(stderr, "No session code available.\n");
        return 1;
    }
    if (raw) {
        printf("%s\n", code);
        tr_json_free(root);
        return 0;
    }
    printf("Session Code:  %s\n", code);
    printf("Direct Mode:   %s (port %lld)\n", enabled ? "enabled" : "disabled", (long long)dport);
    if (url[0]) {
        printf("Tailscale URL: %s\n", url);
    }
    const tr_jv_t *lan = tr_jv_get(root, "lan");
    if (tr_jv_is_arr(lan) && tr_jv_len(lan) > 0) {
        const char *ip = tr_jv_str(tr_jv_get(tr_jv_at(lan, 0), "ip"), "");
        if (ip[0]) {
            printf("Direct URL:    http://%s:%lld/T/%s\n", ip, (long long)dport, code);
        }
    }
    tr_json_free(root);
    return 0;
}

int gd_cmd_stop(int argc, char **argv) {
    (void)argc;
    (void)argv;
    int stopped = 0;
    if (tr_proc_find_in_path("systemctl")) {
        const char *u1[] = {"systemctl", "--user", "stop", "ghostdesk-host.service", NULL};
        const char *u2[] = {"systemctl", "--user", "stop", "ghostdesk-headless.service", NULL};
        char *out = NULL; size_t len = 0; int ec = -1;
        if (tr_proc_capture(u1, 4000, 1024, true, &out, &len, &ec) == 0 && ec == 0) stopped++;
        free(out); out = NULL; len = 0; ec = -1;
        if (tr_proc_capture(u2, 4000, 1024, true, &out, &len, &ec) == 0 && ec == 0) stopped++;
        free(out);
    }
    if (stopped > 0) {
        printf("GhostDesk service stopped.\n");
        return 0;
    }
    printf("No active GhostDesk systemd user service found (if running in foreground, press Ctrl+C).\n");
    return 0;
}

int gd_cmd_screen(int argc, char **argv) {
    const char *action = (argc > 0) ? argv[0] : "status";
    if (strcmp(action, "status") == 0) {
        printf("ScreenPower: %s\nScreenLocked: %s\n",
               gd_power_state_str(gd_power_get_screen_state()),
               gd_session_is_locked() ? "yes" : "no");
        return 0;
    }
    if (strcmp(action, "on") == 0 || strcmp(action, "wake") == 0) {
        int rc = gd_power_set_screen_dpms(true);
        if (rc == 0) printf("Physical screen woken.\n");
        else fprintf(stderr, "Failed to wake physical screen.\n");
        return rc == 0 ? 0 : 1;
    }
    if (strcmp(action, "off") == 0 || strcmp(action, "blank") == 0) {
        int rc = gd_power_set_screen_dpms(false);
        if (rc == 0) printf("Physical screen turned off.\n");
        else fprintf(stderr, "Failed to turn off physical screen.\n");
        return rc == 0 ? 0 : 1;
    }
    fprintf(stderr, "Usage: ghostdesk screen <on|off|status>\n");
    return 1;
}

int gd_cmd_session(int argc, char **argv) {
    const char *action = (argc > 0) ? argv[0] : "status";
    uint16_t port = parse_port_opt(argc, argv, 7442);

    if (strcmp(action, "status") == 0) {
        char *body = local_http_req(port, "GET", "/api/session/mode", NULL);
        if (body) {
            printf("%s\n", body);
            free(body);
            return 0;
        }
        gd_session_state_t st;
        gd_session_get_state(&st);
        printf("Mode: %s\nIsolatedRunning: %s\nScreenLocked: %s\n",
               gd_session_mode_str(st.mode),
               st.isolated_running ? "yes" : "no",
               gd_session_is_locked() ? "yes" : "no");
        return 0;
    }
    if (strcmp(action, "stop-isolated") == 0) {
        char *body = local_http_req(port, "POST", "/api/session/mode", "{\"mode\":\"open_physical\"}");
        if (body) {
            printf("%s\n", body);
            free(body);
            return 0;
        }
        gd_session_stop_isolated();
        printf("Stopped isolated session.\n");
        return 0;
    }

    gd_session_mode_t mode = GD_SESSION_OPEN_PHYSICAL;
    if (!gd_session_mode_parse(action, &mode)) {
        fprintf(stderr, "Usage: ghostdesk session <open|virtual|new|stop-isolated|status> [--port N]\n");
        return 1;
    }
    char req_json[128];
    snprintf(req_json, sizeof(req_json), "{\"mode\":\"%s\"}", gd_session_mode_str(mode));
    char *body = local_http_req(port, "POST", "/api/session/mode", req_json);
    if (body) {
        printf("%s\n", body);
        free(body);
        return 0;
    }
    char err[160] = {0};
    if (gd_session_set_mode(mode, 1280, 720, err, sizeof(err)) != 0) {
        fprintf(stderr, "Failed: %s\n", err[0] ? err : "unknown error");
        return 1;
    }
    printf("Session mode switched to %s.\n", gd_session_mode_str(mode));
    return 0;
}
