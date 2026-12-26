#define TR_NEARBY_INTERNAL
#include "nearby/tr_nearby.h"
#include "services/gd_link.h"

#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

/* The service "link" as another device sees it over Bluetooth, with a script in place of nmcli. */

static char g_root[96];
static tr_transfer_t *g_transfer;
static tr_nearby_trust_t *g_trust;
static tr_nearby_t *g_host;
static gd_services_t *g_services;

/* AP: "yes" or "no"; BUSY: the uuid of a running connection; FAIL: a word that makes it fail. */
static const char SCRIPT[] =
    "#!/bin/sh\n"
    "[ -n \"$FAIL\" ] && case \"$*\" in *\"$FAIL\"*) exit 4;; esac\n"
    "case \"$*\" in\n"
    "*'device status'*) printf 'wlan0:wifi:%s\\n' \"$BUSY\";;\n"
    "*WIFI-PROPERTIES.AP*) echo \"${AP:-yes}\";;\n"
    "*IP4.ADDRESS*) echo 10.42.0.1/24;;\n"
    "*IP4.GATEWAY*) echo 10.42.0.1;;\n"
    "esac\n";

typedef struct {
    tr_nearby_identity_t id;
    SSL_CTX *ctx;
    tr_nearby_tls_t t;
} peer_t;

static void peer_init(peer_t *p, const char *name, bool trusted) {
    char dir[192];
    snprintf(dir, sizeof(dir), "%s/%s", g_root, name);
    mkdir(dir, 0700);
    char path[200];
    snprintf(path, sizeof(path), "%s/key", dir);
    assert(tr_nearby_identity_load(path, &p->id));
    assert((p->ctx = tr_nearby_tls_context(&p->id)));
    if (!trusted) return;
    tr_nearby_paired_t d = {.type = "phone"};
    snprintf(d.id, sizeof(d.id), "%s", p->id.id);
    snprintf(d.name, sizeof(d.name), "%s", name);
    assert(tr_nearby_trust_add(g_trust, &d));
}

/* Connects over a socket pair tagged as Bluetooth and asks for the service. */
static void ask(peer_t *p, uint8_t last, const char *args) {
    int sp[2];
    assert(socketpair(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0, sp) == 0);
    const uint8_t bd[6] = {1, 2, 3, 4, 5, last};
    assert(tr_nearby_accept_conn(g_host, sp[1], tr_nearby_bt_key(bd)));
    p->t = (tr_nearby_tls_t){.fd = sp[0], .stop_fd = {-1, -1}};
    assert(tr_nearby_tls_handshake(&p->t, p->ctx, false, tr_nearby_now_ms() + 5000) == TR_NEARBY_IO_OK);
    char msg[512];
    snprintf(msg, sizeof(msg), "{\"v\":1,\"type\":\"service\",\"service\":\"link\",\"name\":\"Peer\","
                               "\"device\":\"phone\",\"args\":%s}", args);
    assert(tr_nearby_frame_write(&p->t, strdup(msg), 5000) == TR_NEARBY_IO_OK);
}

/* The answer to the request: the reason of a refusal, or else the role. */
static void answer(peer_t *p, const char *type, const char *key, const char *value) {
    char *json = NULL;
    size_t len = 0;
    assert(tr_nearby_frame_read(&p->t, &json, &len, tr_nearby_now_ms() + 5000) == TR_NEARBY_IO_OK);
    assert(strstr(json, type) && strstr(json, key) && strstr(json, value));
    free(json);
}

static bool read_all(peer_t *p, uint8_t *out, size_t n) {
    size_t at = 0, got = 0;
    while (at < n && tr_nearby_tls_read(&p->t, out + at, n - at, &got, tr_nearby_now_ms() + 5000) == TR_NEARBY_IO_OK) {
        at += got;
    }
    return at == n;
}

static void write_packet(peer_t *p, const char *json) {
    uint8_t buf[256];
    const size_t n = strlen(json);
    assert(n + 5 <= sizeof(buf));
    buf[0] = buf[1] = 0;
    buf[2] = (uint8_t)((n + 1) >> 8);
    buf[3] = (uint8_t)(n + 1);
    buf[4] = TR_NEARBY_PACKET_JSON;
    memcpy(buf + 5, json, n);
    assert(tr_nearby_tls_write(&p->t, buf, n + 5, 5000) == TR_NEARBY_IO_OK);
}

/* The next JSON packet, which must hold every word. */
static void expect_packet(peer_t *p, const char *a, const char *b) {
    for (;;) {
        uint8_t head[4], body[1024];
        assert(read_all(p, head, 4));
        const size_t n = (size_t)head[2] << 8 | head[3];
        assert(n > 0 && n < sizeof(body) && read_all(p, body, n));
        if (body[0] != TR_NEARBY_PACKET_JSON) continue;
        body[n] = '\0';
        assert(strstr((char *)body + 1, a) && strstr((char *)body + 1, b));
        return;
    }
}

static void hang_up(peer_t *p) {
    tr_nearby_tls_close(&p->t, false);
    usleep(500000); /* the network is undone and the place free again */
}

#define BOTH "{\"op\":\"wifi\",\"can\":[\"host\",\"join\"]}"
#define JOIN "{\"op\":\"wifi\",\"can\":[\"join\"]}"
#define HOST "{\"op\":\"wifi\",\"can\":[\"host\"]}"

int main(void) {
    snprintf(g_root, sizeof(g_root), "/tmp/gd-link-XXXXXX");
    assert(mkdtemp(g_root));
    char script[160], key[128], cmd[128];
    snprintf(script, sizeof(script), "%s/nmcli", g_root);
    FILE *f = fopen(script, "wb");
    assert(f && fputs(SCRIPT, f) >= 0 && fclose(f) == 0 && chmod(script, 0700) == 0);
    setenv("XDG_CONFIG_HOME", g_root, 1);
    setenv("HOME", g_root, 1);
    setenv("GHOSTDESK_NMCLI", script, 1);
    gd_link_test_times(1500, 1000);

    g_transfer = tr_transfer_create();
    assert((g_trust = tr_nearby_trust_open(g_root)));
    snprintf(key, sizeof(key), "%s/key", g_root);
    const tr_nearby_config_t cfg = {.identity_path = key, .display_name = "Host", .transfer = g_transfer,
                                    .trust = g_trust, .answer_timeout_ms = 3000};
    assert((g_host = tr_nearby_start(&cfg)));
    assert(tr_nearby_set_who(g_host, TR_NEARBY_WHO_EVERYONE));
    assert((g_services = gd_services_new(g_host, g_trust)));

    peer_t own, other, stranger, friend_;
    peer_init(&own, "own", true);
    peer_init(&other, "other", true);
    peer_init(&stranger, "stranger", false);
    peer_init(&friend_, "friend", false);
    tr_nearby_friend_t f_ = {.type = "desktop", .name = "Friend"};
    snprintf(f_.id, sizeof(f_.id), "%s", friend_.id.id);
    assert(tr_nearby_friends_add(tr_nearby_friends_of(g_host), &f_));

    ask(&stranger, 1, BOTH);
    answer(&stranger, "refuse", "reason", "unpaired");
    hang_up(&stranger);

    /* radio: this computer cannot open a network and the other cannot either. */
    setenv("AP", "no", 1);
    ask(&own, 2, JOIN);
    answer(&own, "refuse", "reason", "radio");
    hang_up(&own);
    unsetenv("AP");

    /* We host: the network's name and password follow once it is up. A second device is busy. */
    ask(&own, 2, BOTH);
    answer(&own, "accept", "role", "host");
    expect_packet(&own, "\"net\"", "GhostDesk-");
    ask(&other, 3, BOTH);
    answer(&other, "refuse", "reason", "busy");
    tr_nearby_tls_close(&other.t, false);
    /* timeout: the other side never says that it is there. */
    expect_packet(&own, "\"fail\"", "timeout");
    hang_up(&own);

    /* radio: we join and it does not work. */
    setenv("FAIL", "connection up id GhostDesk-Join", 1);
    ask(&own, 2, HOST);
    answer(&own, "accept", "role", "join");
    write_packet(&own, "{\"t\":\"net\",\"ssid\":\"AndroidShare_1\",\"pass\":\"password123\",\"port\":7445}");
    expect_packet(&own, "\"fail\"", "radio");
    hang_up(&own);
    unsetenv("FAIL");

    /* denied: our Wi-Fi is in use, so the owner is asked, and says no. */
    setenv("BUSY", "uuid-before", 1);
    ask(&own, 2, BOTH);
    tr_nearby_prompt_t prompt = {0};
    for (int i = 0; i < 3000 && !tr_nearby_prompts(g_host, &prompt, 1); ++i) usleep(1000);
    assert(strcmp(prompt.service, "link") == 0 && tr_nearby_prompt_answer(g_host, prompt.id, false));
    answer(&own, "refuse", "reason", "declined");
    hang_up(&own);

    /* A friend who would host: joining drops our Wi-Fi too, so the owner is asked. */
    ask(&friend_, 4, HOST);
    tr_nearby_prompt_t joining = {0};
    for (int i = 0; i < 3000 && !tr_nearby_prompts(g_host, &joining, 1); ++i) usleep(1000);
    assert(strcmp(joining.service, "link") == 0 && tr_nearby_prompt_answer(g_host, joining.id, false));
    answer(&friend_, "refuse", "reason", "declined");
    hang_up(&friend_);

    tr_nearby_stop(g_host);
    gd_services_free(g_services);
    tr_nearby_trust_close(g_trust);
    tr_transfer_destroy(g_transfer);
    SSL_CTX_free(own.ctx), SSL_CTX_free(other.ctx), SSL_CTX_free(stranger.ctx), SSL_CTX_free(friend_.ctx);
    EVP_PKEY_free(own.id.key), EVP_PKEY_free(other.id.key), EVP_PKEY_free(stranger.id.key), EVP_PKEY_free(friend_.id.key);
    snprintf(cmd, sizeof(cmd), "rm -rf %s", g_root);
    assert(system(cmd) == 0);
    puts("test_link: ok");
    return 0;
}
