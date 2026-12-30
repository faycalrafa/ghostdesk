#include "cli_commands.h"
#include "cli_link.h"
#include "host/tr_ota.h"
#include "session/tr_isolated_session.h"
#include "session/tr_kde_power.h"
#include "session/tr_session_lock.h"
#include "tr_json.h"
#include "tr_proc.h"
#include "tr_settings.h"
#include "tr_tailscale.h"
#include "util/gd_service.h"

#include <arpa/inet.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

#ifndef GHOSTDESK_VERSION
#define GHOSTDESK_VERSION "1.1.0"
#endif

bool gd_pid_file_path(char *out, size_t cap) {
    char dir[PATH_MAX];
    if (!tr_settings_config_dir(dir, sizeof(dir))) return false;
    int n = snprintf(out, cap, "%s/host.pid", dir);
    return n > 0 && (size_t)n < cap;
}

bool gd_log_file_path(char *out, size_t cap) {
    char dir[PATH_MAX];
    if (!tr_settings_config_dir(dir, sizeof(dir))) return false;
    int n = snprintf(out, cap, "%s/host.log", dir);
    return n > 0 && (size_t)n < cap;
}

char *gd_local_http_req_wait(uint16_t port, const char *method, const char *path,
                             const char *json_body, int seconds) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return NULL;
    struct timeval tv = { .tv_sec = seconds, .tv_usec = 0 };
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

char *gd_local_http_req(uint16_t port, const char *method, const char *path, const char *json_body) {
    return gd_local_http_req_wait(port, method, path, json_body, 2);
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

int gd_cmd_link(int argc, char **argv) {
    uint16_t port = parse_port_opt(argc, argv, 7442);
    char *body = gd_local_http_req(port, "GET", "/api/status", NULL);
    if (!body) {
        fprintf(stderr, "Lightsout is not running on port %u. Start it with: ghostdesk up\n", (unsigned)port);
        return 1;
    }
    tr_jv_t *root = tr_json_parse(body, strlen(body));
    free(body);
    if (!root || !tr_jv_is_obj(root)) {
        tr_json_free(root);
        fprintf(stderr, "No viewer URL reported by Lightsout.\n");
        return 1;
    }
    bool ok = gd_cli_print_link(root);
    tr_json_free(root);
    if (!ok) {
        fprintf(stderr, "No viewer URL reported by Lightsout.\n");
        return 1;
    }
    return 0;
}

int gd_cmd_code(int argc, char **argv) {
    uint16_t port = parse_port_opt(argc, argv, 7442);
    bool raw = false;
    for (int i = 0; i < argc; ++i) {
        if (strcmp(argv[i], "--raw") == 0) raw = true;
    }
    char *body = gd_local_http_req(port, "GET", "/api/status", NULL);
    if (!body) {
        fprintf(stderr, "Lightsout is not running on port %u. Start it with: ghostdesk up\n", (unsigned)port);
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
    char pref_ips[1][64];
    const char *best_ip = "";
    if (tr_tailscale_local_ipv4s(pref_ips, 1) > 0 && pref_ips[0][0]) {
        best_ip = pref_ips[0];
    } else {
        const tr_jv_t *lan = tr_jv_get(root, "lan");
        if (tr_jv_is_arr(lan) && tr_jv_len(lan) > 0) {
            best_ip = tr_jv_str(tr_jv_get(tr_jv_at(lan, 0), "ip"), "");
        }
    }
    if (best_ip[0]) {
        printf("Direct URL:    http://%s:%lld/T/%s\n", best_ip, (long long)dport, code);
    }
    tr_json_free(root);
    (void)gd_cmd_person_code(port);
    return 0;
}

static bool is_stray_ghostdesk_host(pid_t pid) {
    char pbuf[64], cmd[512];
    snprintf(pbuf, sizeof(pbuf), "/proc/%ld", (long)pid);
    struct stat st;
    if (stat(pbuf, &st) != 0 || st.st_uid != getuid()) return false;
    snprintf(pbuf, sizeof(pbuf), "/proc/%ld/cmdline", (long)pid);
    int fd = open(pbuf, O_RDONLY);
    if (fd < 0) return false;
    ssize_t n = read(fd, cmd, sizeof(cmd) - 1);
    close(fd);
    if (n <= 0) return false;
    cmd[n] = '\0';
    const char *a0 = cmd;
    const char *base = strrchr(a0, '/');
    base = base ? base + 1 : a0;
    if (strcmp(base, "ghostdesk") != 0 && strcmp(base, "ghostdesk-cli") != 0) return false;
    size_t l0 = strlen(a0);
    if ((ssize_t)(l0 + 1) >= n) return false;
    const char *a1 = cmd + l0 + 1;
    return strcmp(a1, "up") == 0 || strcmp(a1, "start") == 0;
}

static int stop_stray_ghostdesk_hosts(void) {
    DIR *d = opendir("/proc");
    if (!d) return 0;
    pid_t self = getpid(), parent = getppid();
    pid_t found[16];
    int nfound = 0;
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL && nfound < 16) {
        if (!isdigit((unsigned char)ent->d_name[0])) continue;
        pid_t pid = (pid_t)strtol(ent->d_name, NULL, 10);
        if (pid <= 1 || pid == self || pid == parent) continue;
        if (is_stray_ghostdesk_host(pid) && kill(pid, SIGTERM) == 0) found[nfound++] = pid;
    }
    closedir(d);
    for (int i = 0; i < nfound; ++i) {
        for (int w = 0; w < 20; ++w) {
            if (kill(found[i], 0) != 0 && errno == ESRCH) break;
            usleep(100000);
        }
    }
    return nfound;
}

int gd_cmd_stop(int argc, char **argv) {
    (void)argc;
    (void)argv;
    int stopped = 0;
    if (tr_proc_find_in_path("systemctl")) {
        if (gd_service_stop()) stopped++;
        const char *u1[] = {"systemctl", "--user", "stop", GD_SERVICE_OLD, NULL};
        const char *u2[] = {"systemctl", "--user", "stop", "ghostdesk-headless.service", NULL};
        char *out = NULL; size_t len = 0; int ec = -1;
        if (tr_proc_capture(u1, 4000, 1024, true, &out, &len, &ec) == 0 && ec == 0) stopped++;
        free(out); out = NULL; len = 0; ec = -1;
        if (tr_proc_capture(u2, 4000, 1024, true, &out, &len, &ec) == 0 && ec == 0) stopped++;
        free(out);
    }
    char pid_path[PATH_MAX];
    if (gd_pid_file_path(pid_path, sizeof(pid_path))) {
        FILE *fp = fopen(pid_path, "r");
        if (fp) {
            long pid = 0;
            if (fscanf(fp, "%ld", &pid) == 1 && pid > 1) {
                if (kill((pid_t)pid, SIGTERM) == 0) {
                    for (int i = 0; i < 30; ++i) {
                        if (kill((pid_t)pid, 0) != 0 && errno == ESRCH) break;
                        usleep(100000);
                    }
                    stopped++;
                }
            }
            fclose(fp);
            (void)unlink(pid_path);
        }
    }
    stopped += stop_stray_ghostdesk_hosts();
    if (stopped > 0) {
        printf("Lightsout stopped.\n");
        return 0;
    }
    printf("No active Lightsout daemon or systemd user service found.\n");
    return 0;
}

int gd_cmd_update(int argc, char **argv) {
    bool check_only = false;
    for (int i = 0; i < argc; ++i) {
        if (strcmp(argv[i], "--check") == 0) check_only = true;
    }
    tr_update_info_t info;
    char err[192] = {0};
    atomic_bool stop_flag = false;
    printf("Checking GitHub Releases for updates (current: v%s, platform: %s)...\n",
           GHOSTDESK_VERSION, gd_ota_platform_key());
    if (!gd_ota_check_remote(GHOSTDESK_VERSION, &stop_flag, &info, err, sizeof(err))) {
        fprintf(stderr, "Update check failed: %s\n", err[0] ? err : "unknown error");
        return 1;
    }
    if (!info.available) {
        printf("Lightsout v%s is up to date (latest: v%s).\n",
               GHOSTDESK_VERSION, info.latest[0] ? info.latest : GHOSTDESK_VERSION);
        return 0;
    }
    printf("Update available: v%s -> v%s\n", GHOSTDESK_VERSION, info.latest);
    if (info.notes[0]) printf("%s\n", info.notes);
    if (check_only) return 0;

    printf("Downloading and verifying SHA-256...\n");
    fflush(stdout);
    if (!gd_ota_download_and_stage(&info, &stop_flag, err, sizeof(err))) {
        fprintf(stderr, "OTA update failed: %s\n", err[0] ? err : "unknown error");
        return 1;
    }
    printf("Lightsout v%s staged and activated! Stopping running instance and restarting...\n", info.latest);
    (void)gd_cmd_stop(0, NULL);
    usleep(300000);
    if (gd_service_usable()) {
        if (gd_service_start(false, err, sizeof(err))) return 0;
        fprintf(stderr, "The Lightsout service did not start: %s\n", err);
    }
    bool sd_enabled = false;
    if (tr_proc_find_in_path("systemctl")) {
        const char *chk[] = {"systemctl", "--user", "is-enabled", "--quiet", GD_SERVICE_UNIT, NULL};
        char *out = NULL; size_t len = 0; int ec = -1;
        if (tr_proc_capture(chk, 2000, 256, true, &out, &len, &ec) == 0 && ec == 0) sd_enabled = true;
        free(out);
    }
    if (sd_enabled) {
        const char *st[] = {"systemctl", "--user", "start", GD_SERVICE_UNIT, NULL};
        char *out = NULL; size_t len = 0; int ec = -1;
        (void)tr_proc_capture(st, 5000, 1024, true, &out, &len, &ec);
        free(out);
    } else {
        char base[PATH_MAX], exe[PATH_MAX];
        if (gd_ota_base_dir(base, sizeof(base)) &&
            snprintf(exe, sizeof(exe), "%s/current/ghostdesk", base) < (int)sizeof(exe) &&
            access(exe, X_OK) == 0) {
            const char *up[] = {exe, "up", NULL};
            (void)tr_proc_spawn_detached_check(up, NULL, 200);
        } else {
            const char *up[] = {"ghostdesk", "up", NULL};
            (void)tr_proc_spawn_detached_check(up, NULL, 200);
        }
    }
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
        char *body = gd_local_http_req(port, "GET", "/api/session/mode", NULL);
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
        char *body = gd_local_http_req(port, "POST", "/api/session/mode", "{\"mode\":\"open_physical\"}");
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
    char *body = gd_local_http_req(port, "POST", "/api/session/mode", req_json);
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

int gd_cmd_server(int argc, char **argv) {
    uint16_t port = parse_port_opt(argc, argv, 7442);
    const char *verb = argc > 0 ? argv[0] : "list";
    if (strcmp(verb, "list") == 0) {
        char *body = gd_local_http_req(port, "GET", "/api/hub/state", NULL);
        if (!body) { fprintf(stderr, "Lightsout is not running on port %u.\n", (unsigned)port); return 1; }
        tr_jv_t *root = tr_json_parse(body, strlen(body)); free(body);
        const tr_jv_t *arr = tr_jv_get(tr_jv_get(tr_jv_get(root, "services"), "net"), "servers");
        if (!tr_jv_len(arr)) puts("No servers added.");
        for (size_t i = 0; i < tr_jv_len(arr); ++i) {
            const tr_jv_t *s = tr_jv_at(arr, i);
            printf("%s  %s  %s  %s%s\n", tr_jv_str(tr_jv_get(s, "id"), ""), tr_jv_str(tr_jv_get(s, "region"), ""),
                   tr_jv_str(tr_jv_get(s, "state"), ""), tr_jv_str(tr_jv_get(s, "role"), ""),
                   tr_jv_str(tr_jv_get(s, "by"), "")[0] ? " (friend)" : "");
        }
        tr_json_free(root); return 0;
    }
    tr_jb_t jb; tr_jb_init(&jb, 256); tr_jb_obj_begin(&jb);
    const char *path = NULL;
    if (strcmp(verb, "add") == 0 && argc >= 2) { path = "/api/hub/net/server-add"; tr_jb_kv_str(&jb, "link", argv[1]); }
    else if (strcmp(verb, "remove") == 0 && argc >= 2) { path = "/api/hub/net/server-remove"; tr_jb_kv_str(&jb, "id", argv[1]); }
    else if (strcmp(verb, "people") == 0 && argc >= 2) { path = "/api/hub/net/server-people"; tr_jb_kv_str(&jb, "id", argv[1]); }
    else if (strcmp(verb, "invite") == 0 && argc >= 2) {
        int uses = 1, days = 7;
        for (int i = 2; i + 1 < argc; ++i) {
            if (strcmp(argv[i], "--uses") == 0) uses = atoi(argv[++i]);
            else if (strcmp(argv[i], "--days") == 0) days = atoi(argv[++i]);
        }
        path = "/api/hub/net/server-invite";
        tr_jb_kv_str(&jb, "id", argv[1]); tr_jb_kv_int(&jb, "uses", uses); tr_jb_kv_int(&jb, "days", days);
    } else {
        tr_jb_free(&jb);
        fprintf(stderr, "Usage: ghostdesk server <add <link>|list|remove <id>|invite <id>|people <id>> [--port N]\n");
        return 1;
    }
    tr_jb_obj_end(&jb);
    char *req = tr_jb_take(&jb, NULL), *res = req ? gd_local_http_req_wait(port, "POST", path, req, 10) : NULL;
    free(req);
    if (!res) { fprintf(stderr, "Lightsout is not running on port %u.\n", (unsigned)port); return 1; }
    tr_jv_t *root = tr_json_parse(res, strlen(res));
    const char *err = tr_jv_str(tr_jv_get(root, "error"), NULL);
    if (err) fprintf(stderr, "%s\n", err); else puts(res);
    tr_json_free(root); free(res); return err ? 1 : 0;
}
