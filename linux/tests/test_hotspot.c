#include "util/gd_hotspot.h"

#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* The direct network against a script in place of nmcli: no real Wi-Fi is touched. */

#define PASS "Secret0Secret0ab"
static char g_root[96], g_log[160], g_restore[192];

/* Writes what it is asked, and the mode of the password file; FAIL names a word that makes it fail. */
static const char SCRIPT[] =
    "#!/bin/sh\n"
    "echo \"$*\" >> \"$LOG\"\n"
    "case \"$*\" in\n"
    "*passwd-file*) for a in \"$@\"; do f=$a; done; stat -c 'mode %a' \"$f\" >> \"$LOG\"; "
    "grep -q '^802-11-wireless-security.psk:" PASS "$' \"$f\" && echo secret-read >> \"$LOG\";;\n"
    "esac\n"
    "[ -n \"$FAIL\" ] && case \"$*\" in *\"$FAIL\"*) exit 4;; esac\n"
    "case \"$*\" in\n"
    "*'device status'*) printf 'wlan0:wifi:uuid-before\\neth0:ethernet:\\n';;\n"
    "*WIFI-PROPERTIES.AP*) echo yes;;\n"
    "*IP4.ADDRESS*) echo 10.42.0.1/24;;\n"
    "*IP4.GATEWAY*) echo 10.42.0.1;;\n"
    "esac\n";

static char *slurp(const char *path) {
    static char text[16384];
    FILE *f = fopen(path, "rb");
    size_t n = f ? fread(text, 1, sizeof(text) - 1, f) : 0;
    if (f) fclose(f);
    text[n] = '\0';
    return text;
}

static size_t count(const char *text, const char *word) {
    size_t n = 0;
    for (const char *at = strstr(text, word); at; at = strstr(at + 1, word)) ++n;
    return n;
}

static void reset(const char *fail) {
    (void)unlink(g_log);
    if (fail) setenv("FAIL", fail, 1);
    else unsetenv("FAIL");
}

int main(void) {
    snprintf(g_root, sizeof(g_root), "/tmp/gd-hotspot-XXXXXX");
    assert(mkdtemp(g_root));
    char script[160];
    snprintf(script, sizeof(script), "%s/nmcli", g_root);
    FILE *f = fopen(script, "wb");
    assert(f && fputs(SCRIPT, f) >= 0 && fclose(f) == 0 && chmod(script, 0700) == 0);
    snprintf(g_log, sizeof(g_log), "%s/log", g_root);
    snprintf(g_restore, sizeof(g_restore), "%s/ghostdesk/link-restore.json", g_root);
    setenv("XDG_CONFIG_HOME", g_root, 1);
    setenv("GHOSTDESK_NMCLI", script, 1);
    setenv("LOG", g_log, 1);

    gd_wifi_t wifi;
    reset(NULL);
    assert(gd_hotspot_probe(&wifi) && wifi.can_host && !wifi.wired);
    assert(strcmp(wifi.device, "wlan0") == 0 && strcmp(wifi.prior, "uuid-before") == 0);

    /* Nothing to undo: nothing is run. */
    reset(NULL);
    gd_hotspot_close();
    assert(!slurp(g_log)[0]);

    char ip[46];
    reset(NULL);
    assert(gd_hotspot_open("GhostDesk-ab12", PASS, NULL, ip) && strcmp(ip, "10.42.0.1") == 0);
    const char *log = slurp(g_log);
    assert(strstr(log, "wifi.band a ") && strstr(log, "wifi.mode ap") && strstr(log, "ipv4.method shared"));
    assert(strstr(log, "mode 600") && strstr(log, "secret-read") && !strstr(log, PASS " "));
    assert(strstr(log, "connection add") < strstr(log, "connection up id GhostDesk-Direct"));
    assert(access(g_restore, F_OK) == 0 && !strstr(slurp(g_restore), PASS));

    /* What a crash leaves is undone by the next call. */
    reset(NULL);
    gd_hotspot_close();
    log = slurp(g_log);
    assert(strstr(log, "connection delete id GhostDesk-Direct"));
    assert(strstr(log, "connection up uuid uuid-before"));
    assert(access(g_restore, F_OK) != 0);

    /* 2.4 GHz once when 5 GHz fails. */
    reset("wifi.band a ");
    assert(gd_hotspot_open("GhostDesk-ab12", PASS, NULL, ip));
    assert(strstr(slurp(g_log), "wifi.band bg"));
    gd_hotspot_close();

    reset(NULL);
    assert(gd_hotspot_join("GhostDesk-ab12", PASS, NULL, ip) && strcmp(ip, "10.42.0.1") == 0);
    assert(strstr(slurp(g_log), "wifi.hidden yes"));
    gd_hotspot_close();

    /* Two tries. */
    reset("connection up id GhostDesk-Join");
    assert(!gd_hotspot_join("GhostDesk-ab12", PASS, NULL, ip));
    assert(count(slurp(g_log), "connection up id GhostDesk-Join") == 2);
    reset(NULL);
    gd_hotspot_close();

    assert(!gd_hotspot_valid("", PASS) && !gd_hotspot_valid("a", "short") && !gd_hotspot_valid("a\n", PASS));

    char cmd[128];
    snprintf(cmd, sizeof(cmd), "rm -rf %s", g_root);
    assert(system(cmd) == 0);
    puts("test_hotspot: ok");
    return 0;
}
