#include "gd_hotspot.h"

#include "tr_json.h"
#include "tr_proc.h"
#include "tr_settings.h"

#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define CALL_MS 30000
#define OUT_MAX (64 * 1024)
#define ARGS_MAX 40

/* Runs nmcli with `args`, NULL ended. Its output is returned in `out` (caller frees) or dropped,
 * and never logged. */
static bool nmcli(const char *const *args, const atomic_bool *cancel, char **out) {
    const char *program = getenv("GHOSTDESK_NMCLI");
    const char *argv[ARGS_MAX] = {"env", "LC_ALL=C", program && program[0] ? program : "nmcli"};
    size_t n = 3;
    for (size_t i = 0; args[i] && n + 1 < ARGS_MAX; ++i) argv[n++] = args[i];
    argv[n] = NULL;
    char *text = NULL;
    size_t len = 0;
    int code = -1;
    bool ok = tr_proc_capture_cancellable(argv, CALL_MS, OUT_MAX, false, cancel, &text, &len, &code) == 0 &&
              code == 0;
    if (ok && out) *out = text;
    else free(text);
    return ok;
}

/* The first line of `-g <field> device show <device>`, or empty. */
static void field(const char *device, const char *name, const atomic_bool *cancel, char *out, size_t cap) {
    const char *args[] = {"-g", name, "device", "show", device, NULL};
    char *text = NULL;
    out[0] = '\0';
    if (!nmcli(args, cancel, &text) || !text) return;
    text[strcspn(text, "\r\n|")] = '\0';
    snprintf(out, cap, "%s", text);
    free(text);
}

bool gd_hotspot_probe(gd_wifi_t *out) {
    *out = (gd_wifi_t){0};
    const char *args[] = {"-t", "-f", "DEVICE,TYPE,CON-UUID", "device", "status", NULL};
    char *text = NULL;
    if (!nmcli(args, NULL, &text) || !text) return false;
    char *save = NULL;
    for (char *line = strtok_r(text, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        char *type = strchr(line, ':');
        if (!type) continue;
        *type++ = '\0';
        char *uuid = strchr(type, ':');
        if (!uuid) continue;
        *uuid++ = '\0';
        bool connected = uuid[0] && strcmp(uuid, "--") != 0;
        if (strcmp(type, "ethernet") == 0) {
            out->wired = out->wired || connected;
        } else if (strcmp(type, "wifi") == 0 && !out->device[0] && line[0] != '-') {
            snprintf(out->device, sizeof(out->device), "%s", line);
            if (connected) snprintf(out->prior, sizeof(out->prior), "%s", uuid);
        }
    }
    free(text);
    if (!out->device[0]) return false;
    char ap[16];
    field(out->device, "WIFI-PROPERTIES.AP", NULL, ap, sizeof(ap));
    out->can_host = strcmp(ap, "yes") == 0;
    return true;
}

bool gd_hotspot_valid(const char *ssid, const char *pass) {
    size_t a = ssid ? strlen(ssid) : 0, b = pass ? strlen(pass) : 0;
    if (a < 1 || a >= GD_HOTSPOT_SSID_CAP || b < 8 || b >= GD_HOTSPOT_PASS_CAP) return false;
    for (size_t i = 0; i < a; ++i) {
        if (ssid[i] < 0x20 || ssid[i] > 0x7e) return false;
    }
    for (size_t i = 0; i < b; ++i) {
        if (pass[i] < 0x20 || pass[i] > 0x7e) return false;
    }
    return true;
}

static bool config_path(const char *name, char *out, size_t cap) {
    char dir[PATH_MAX - 32];
    if (!tr_settings_config_dir(dir, sizeof(dir))) return false;
    (void)mkdir(dir, 0700);
    int n = snprintf(out, cap, "%s/%s", dir, name);
    return n > 0 && (size_t)n < cap;
}

/* A new file only this user can read. */
static bool write_private(const char *path, const char *text) {
    (void)unlink(path);
    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0) return false;
    size_t len = strlen(text);
    bool ok = write(fd, text, len) == (ssize_t)len && fsync(fd) == 0;
    ok = close(fd) == 0 && ok;
    if (!ok) (void)unlink(path);
    return ok;
}

static bool remember(const gd_wifi_t *wifi, const char *profile) {
    char path[PATH_MAX];
    if (!config_path("link-restore.json", path, sizeof(path))) return false;
    tr_jb_t jb;
    tr_jb_init(&jb, 256);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_str(&jb, "profile", profile);
    tr_jb_kv_str(&jb, "prior", wifi->prior);
    tr_jb_obj_end(&jb);
    size_t len = 0;
    char *text = tr_jb_take(&jb, &len);
    bool ok = text && write_private(path, text);
    free(text);
    return ok;
}

static void delete_profile(const char *name) {
    const char *args[] = {"connection", "delete", "id", name, NULL};
    (void)nmcli(args, NULL, NULL);
}

/* Makes the profile without its password, then starts it with the password from a file. */
static bool start(const gd_wifi_t *wifi, const char *name, const char *ssid, const char *pass, const char *band,
                  const atomic_bool *cancel) {
    bool host = band != NULL;
    const char *add[ARGS_MAX] = {"connection", "add", "type", "wifi", "ifname", wifi->device,
                                 "con-name", name, "autoconnect", "no", "ssid", ssid,
                                 "wifi-sec.key-mgmt", "wpa-psk", "wifi-sec.psk-flags", "2"};
    size_t n = 16;
    const char *host_more[] = {"wifi.mode", "ap", "wifi.band", band, "wifi-sec.proto", "rsn",
                               "ipv4.method", "shared", "ipv6.method", "disabled", NULL};
    const char *join_more[] = {"wifi.hidden", "yes", "ipv4.method", "auto", "ipv4.never-default", "yes", NULL};
    for (const char *const *more = host ? host_more : join_more; *more; ++more) add[n++] = *more;
    add[n] = NULL;
    delete_profile(name);
    if (!nmcli(add, cancel, NULL)) return false;
    char path[PATH_MAX], secret[GD_HOTSPOT_PASS_CAP + 48];
    if (!config_path("link-passwd", path, sizeof(path))) return false;
    snprintf(secret, sizeof(secret), "802-11-wireless-security.psk:%s\n", pass);
    bool ok = write_private(path, secret);
    memset(secret, 0, sizeof(secret));
    if (ok) {
        const char *up[] = {"-w", "20", "connection", "up", "id", name, "passwd-file", path, NULL};
        ok = nmcli(up, cancel, NULL);
    }
    (void)unlink(path);
    return ok;
}

/* "10.42.0.1/24" without the prefix length. */
static bool address(const char *device, const char *name, const atomic_bool *cancel, char ip[46]) {
    char text[64];
    field(device, name, cancel, text, sizeof(text));
    text[strcspn(text, "/ ")] = '\0';
    int n = snprintf(ip, 46, "%s", text);
    return n > 0 && n < 46;
}

bool gd_hotspot_open(const char *ssid, const char *pass, const atomic_bool *cancel, char ip[46]) {
    gd_wifi_t wifi;
    ip[0] = '\0';
    if (!gd_hotspot_valid(ssid, pass) || !gd_hotspot_probe(&wifi) || !wifi.can_host ||
        !remember(&wifi, GD_HOTSPOT_HOST)) {
        return false;
    }
    bool up = start(&wifi, GD_HOTSPOT_HOST, ssid, pass, "a", cancel);
    if (!up && !(cancel && atomic_load(cancel))) up = start(&wifi, GD_HOTSPOT_HOST, ssid, pass, "bg", cancel);
    return up && address(wifi.device, "IP4.ADDRESS", cancel, ip);
}

bool gd_hotspot_join(const char *ssid, const char *pass, const atomic_bool *cancel, char ip[46]) {
    gd_wifi_t wifi;
    ip[0] = '\0';
    if (!gd_hotspot_valid(ssid, pass) || !gd_hotspot_probe(&wifi) || !remember(&wifi, GD_HOTSPOT_JOIN)) {
        return false;
    }
    bool up = false;
    for (int i = 0; i < 2 && !up && !(cancel && atomic_load(cancel)); ++i) {
        up = start(&wifi, GD_HOTSPOT_JOIN, ssid, pass, NULL, cancel);
    }
    return up && address(wifi.device, "IP4.GATEWAY", cancel, ip);
}

void gd_hotspot_close(void) {
    char path[PATH_MAX], passwd[PATH_MAX];
    if (config_path("link-passwd", passwd, sizeof(passwd))) (void)unlink(passwd);
    if (!config_path("link-restore.json", path, sizeof(path))) return;
    int fd = open(path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) return;
    char text[512];
    ssize_t len = read(fd, text, sizeof(text) - 1);
    close(fd);
    tr_jv_t *root = len > 0 ? tr_json_parse(text, (size_t)len) : NULL;
    const char *profile = tr_jv_str(tr_jv_get(root, "profile"), "");
    const char *prior = tr_jv_str(tr_jv_get(root, "prior"), "");
    /* Only our own profiles are ever removed, whatever the file says. */
    if (strcmp(profile, GD_HOTSPOT_HOST) == 0 || strcmp(profile, GD_HOTSPOT_JOIN) == 0) delete_profile(profile);
    if (prior[0] && prior[0] != '-') {
        const char *up[] = {"-w", "20", "connection", "up", "uuid", prior, NULL};
        (void)nmcli(up, NULL, NULL);
    }
    tr_json_free(root);
    (void)unlink(path);
}
