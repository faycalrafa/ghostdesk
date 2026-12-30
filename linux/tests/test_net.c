/* Over the Internet (R6): the switch is on unless stored off or damaged, and off means that no packet and no
 * connection leaves. A UDP socket and a TCP listener on loopback stand for the DHT, the STUN
 * server and a relay. Also the relay addresses and the actions' refusals. */

#include "test_nearby_util.h"

#include "nearby/tr_invite.h"
#include "net/gd_net.h"
#include "tr_settings.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>

static int g_udp, g_tcp, g_master_tcp;
static uint16_t g_udp_port, g_tcp_port, g_master_port;

static int bound(int type, uint16_t *port) {
    int fd = socket(AF_INET, type | SOCK_CLOEXEC, 0);
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
    socklen_t size = sizeof(a);
    assert(fd >= 0 && bind(fd, (struct sockaddr *)&a, size) == 0);
    assert(getsockname(fd, (struct sockaddr *)&a, &size) == 0);
    *port = ntohs(a.sin_port);
    return fd;
}

static bool readable(int fd, int ms) {
    struct pollfd p = {.fd = fd, .events = POLLIN};
    return poll(&p, 1, ms) == 1;
}

/* Datagrams that arrive within `ms`. */
static int packets(int ms) {
    int count = 0;
    char buf[2048];
    for (int64_t end = tr_nearby_now_ms() + ms; tr_nearby_now_ms() < end;) {
        if (readable(g_udp, 50) && recv(g_udp, buf, sizeof(buf), 0) > 0) ++count;
    }
    return count;
}

static int action(gd_net_t *net, const char *name, const char *body, char err[320]) {
    tr_jv_t *v = tr_json_parse(body, strlen(body));
    tr_jb_t out;
    tr_jb_init(&out, 128);
    err[0] = '\0';
    int status = gd_net_action(net, name, v, &out, err, 320);
    tr_jb_free(&out);
    tr_json_free(v);
    return status;
}

static int answer_of(gd_net_t *net, const char *name, const char *text, char err[320], tr_jv_t **answer) {
    tr_jb_t jb, out;
    tr_jb_init(&jb, 512);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_str(&jb, "text", text);
    tr_jb_obj_end(&jb);
    size_t len = 0;
    char *body = tr_jb_take(&jb, &len);
    tr_jv_t *v = tr_json_parse(body, len);
    tr_jb_init(&out, 4096);
    err[0] = '\0';
    const int status = gd_net_action(net, name, v, &out, err, 320);
    char *json = status == 200 ? tr_jb_take(&out, &len) : NULL;
    *answer = json ? tr_json_parse(json, len) : NULL;
    free(json);
    tr_jb_free(&out);
    tr_json_free(v);
    free(body);
    return status;
}

/* The code of R13 with the switch off: ours, and what is refused. Nothing leaves this computer. */
static void codes(gd_net_t *net, tr_nearby_t *n) {
    char err[320], text[TR_INVITE_TEXT_MAX + 1];
    tr_jv_t *a = NULL;
    assert(answer_of(net, "code", "", err, &a) == 200);
    snprintf(text, sizeof(text), "%s", tr_jv_str(tr_jv_get(a, "text"), ""));
    assert(tr_jv_len(tr_jv_get(a, "rows")) > 20);
    tr_json_free(a);
    tr_invite_t v;
    assert(tr_invite_parse(text, &v) && !strcmp(v.id, tr_nearby_id(n)) && !strcmp(v.user, "alice"));
    assert(answer_of(net, "open", text, err, &a) == 409 && !strcmp(err, "This is your own code."));
    assert(answer_of(net, "open", "hello", err, &a) == 400 && !strcmp(err, "This is not a Lightsout code."));
    static const char damaged[] = "This code is not complete. Copy it again.";
    text[strlen(text) - 3] = '\0';
    assert(answer_of(net, "open", text, err, &a) == 400 && !strcmp(err, damaged));
    assert(answer_of(net, "open", "lightsout://add?v=1&k=f&id=12", err, &a) == 400 && !strcmp(err, damaged));
    assert(answer_of(net, "open", "lightsout://add?v=1&k=d&id=12", err, &a) == 409 &&
           !strcmp(err, "This code puts a phone into an account. Scan it with the phone."));
    tr_invite_t other = {.id = "0123456789abcdef0123456789abcdef", .user = "bob"};
    assert(tr_invite_text(&other, text));
    assert(answer_of(net, "open", text, err, &a) == 404 && !strcmp(err, "bob cannot be reached now."));
}

static void state_is(gd_net_t *net, bool on, const char *state) {
    tr_jb_t jb;
    tr_jb_init(&jb, 512);
    tr_jb_obj_begin(&jb);
    gd_net_state(net, &jb);
    tr_jb_obj_end(&jb);
    size_t len = 0;
    char *json = tr_jb_take(&jb, &len);
    tr_jv_t *v = tr_json_parse(json, len);
    assert(tr_jv_bool(tr_jv_get(v, "on"), !on) == on);
    if (state) assert(strcmp(tr_jv_str(tr_jv_get(v, "state"), ""), state) == 0);
    const tr_jv_t *rel = tr_jv_get(v, "relay");
    assert(tr_jv_is_obj(rel) && strcmp(tr_jv_str(tr_jv_get(rel, "state"), ""), "off") == 0);
    assert(tr_jv_is_arr(tr_jv_get(v, "links")));
    tr_json_free(v);
    free(json);
}

static void changed(void *user) { (void)user; }

static void write_switch(const char *text) {
    char path[300];
    snprintf(path, sizeof(path), "%s/ghostdesk/internet.json", g_root);
    if (!text) {
        (void)unlink(path);
        return;
    }
    assert(tr_settings_write_atomic_0600(path, text, strlen(text)));
}

/* What the switch is after a start with this internet.json; NULL: no file. No account: nothing leaves. */
static void starts(const tr_nearby_config_t *cfg, const char *text, bool on) {
    write_switch(text);
    tr_nearby_t *n = tr_nearby_start(cfg);
    assert(n);
    gd_net_t *net = gd_net_new(n, cfg->trust, changed, NULL);
    assert(net);
    state_is(net, on, NULL);
    tr_nearby_stop(n);
    gd_net_free(net);
}

int main(void) {
    snprintf(g_root, sizeof(g_root), "/tmp/tr-net-XXXXXX");
    assert(mkdtemp(g_root));
    assert((g_transfer = tr_transfer_create()));
    assert(setenv("XDG_CONFIG_HOME", g_root, 1) == 0);
    g_udp = bound(SOCK_DGRAM, &g_udp_port);
    g_tcp = bound(SOCK_STREAM, &g_tcp_port);
    g_master_tcp = bound(SOCK_STREAM, &g_master_port);
    assert(listen(g_tcp, 8) == 0 && listen(g_master_tcp, 8) == 0);
    char servers[96], relay[96], err[320], masters_path[300], masters_doc[320];
    snprintf(servers, sizeof(servers), "dht=127.0.0.1:%u;stun=127.0.0.1:%u", g_udp_port, g_udp_port);
    assert(setenv("GHOSTDESK_TEST_NET", servers, 1) == 0);
    snprintf(masters_path, sizeof(masters_path), "%s/masters.json", g_root);
    snprintf(masters_doc, sizeof(masters_doc),
             "{\"version\":1,\"updated_at\":\"2026-12-29\",\"masters\":[{\"id\":\"m1\","
             "\"signal_url\":\"wss://127.0.0.1:%u/ws\",\"api_url\":\"https://127.0.0.1:%u\",\"region\":\"eu\"}]}",
             g_master_port, g_master_port);
    assert(tr_settings_write_atomic_0600(masters_path, masters_doc, strlen(masters_doc)));
    assert(setenv("GHOSTDESK_TEST_MASTERS", masters_path, 1) == 0);

    assert(gd_net_relay_url("wss://relay.example") && gd_net_relay_url("wss://192.0.2.1:4848/path"));
    static const char *const bad[] = {"ws://relay.example", "wss://", "wss://a b", "wss://x:0", "wss://x:70000",
                                      "https://relay.example", "wss://x/a\r\nb"};
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) assert(!gd_net_relay_url(bad[i]));

    tr_nearby_trust_t *trust = tr_nearby_trust_open(g_root);
    assert(trust);
    char key[300];
    snprintf(key, sizeof(key), "%s/key", g_root);
    const tr_nearby_config_t cfg = {.identity_path = key, .display_name = "Test", .transfer = g_transfer,
                                    .trust = trust};
    starts(&cfg, NULL, true);
    starts(&cfg, "{\"relays\":[]}", true);
    starts(&cfg, "{\"on\":false}", false);
    starts(&cfg, "{\"on\":true}", true);
    starts(&cfg, "{\"on\":", false);
    starts(&cfg, "{\"on\":1}", false);
    starts(&cfg, "", false);
    assert(packets(200) == 0);
    write_switch("{\"on\":false}");

    tr_nearby_t *n = tr_nearby_start(&cfg);
    assert(n);
    tr_nearby_account_t account;
    assert(tr_nearby_account_make("alice", "correct horse battery", &account));
    assert(tr_nearby_set_account(n, &account));
    gd_net_t *net = gd_net_new(n, trust, changed, NULL);
    assert(net);

    /* Off: nothing leaves, nothing can be asked (including no connection to the master). */
    state_is(net, false, "off");
    assert(packets(1500) == 0 && !readable(g_tcp, 0) && !readable(g_master_tcp, 0));
    assert(!gd_net_on(net) && !gd_net_want(net, "0123456789abcdef0123456789abcdef"));
    const char to[1][TR_NEARBY_ID_LEN + 1] = {"0123456789abcdef0123456789abcdef"};
    char job[65];
    memset(job, 'a', 64);
    job[64] = '\0';
    assert(!gd_net_mail(net, job, to, 1, (const uint8_t *)"x", 1));
    assert(action(net, "find", "{\"user\":\"bob\",\"code\":\"0123-4567-89ab-cdef\"}", err) == 409);
    assert(strcmp(err, "Turn on \"Reach me over the internet\" first.") == 0);
    assert(action(net, "find", "{\"user\":\"bob\",\"code\":\"0123\"}", err) == 400);
    assert(action(net, "set", "{\"relays\":[\"http://x\"]}", err) == 400);
    assert(strcmp(err, "This is not a relay address.") == 0);
    assert(action(net, "set", "{}", err) == 400 && action(net, "set", "{\"on\":1}", err) == 400);
    assert(action(net, "nothing", "{}", err) == 404);
    assert(packets(200) == 0);

    codes(net, n);
    assert(packets(200) == 0 && !readable(g_tcp, 0));

    /* On: the servers and the relay are spoken to. */
    snprintf(relay, sizeof(relay), "{\"on\":true,\"relays\":[\"wss://127.0.0.1:%u\"]}", g_tcp_port);
    assert(action(net, "set", relay, err) == 200);
    assert(gd_net_on(net));
    assert(readable(g_udp, 3000) && packets(500) > 0);
    assert(readable(g_tcp, 3000));
    int conn = accept(g_tcp, NULL, NULL);
    assert(conn >= 0 && readable(conn, 3000));
    state_is(net, true, NULL);

    /* Off again: the connection ends within a second and no packet follows. */
    assert(action(net, "set", "{\"on\":false}", err) == 200);
    char buf[4096];
    int64_t end = tr_nearby_now_ms() + 1000;
    ssize_t got = 1;
    while (got > 0 && tr_nearby_now_ms() < end) {
        if (readable(conn, 50)) got = recv(conn, buf, sizeof(buf), 0);
    }
    assert(got <= 0);
    close(conn);
    (void)packets(200);
    while (readable(g_master_tcp, 0)) {
        int mc = accept(g_master_tcp, NULL, NULL);
        if (mc >= 0) close(mc);
        else break;
    }
    assert(packets(3000) == 0 && !readable(g_tcp, 0));
    state_is(net, false, "off");

    /* On without an account: nothing either (nor to the master). The switch is kept in internet.json. */
    assert(tr_nearby_set_account(n, NULL));
    assert(action(net, "set", "{\"on\":true}", err) == 200);
    assert(packets(2500) == 0 && !readable(g_tcp, 0) && !readable(g_master_tcp, 0) && !gd_net_on(net));
    assert(action(net, "find", "{\"user\":\"bob\",\"code\":\"0123456789abcdef\"}", err) == 409);
    assert(strcmp(err, "Set a username and passkey first.") == 0);
    char path[300];
    snprintf(path, sizeof(path), "%s/ghostdesk/internet.json", g_root);
    FILE *f = fopen(path, "r");
    assert(f);
    size_t len = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    buf[len] = '\0';
    assert(strstr(buf, "\"on\":true") && strstr(buf, "wss://127.0.0.1:"));

    tr_nearby_stop(n);
    gd_net_free(net);
    tr_nearby_trust_close(trust);
    tr_transfer_destroy(g_transfer);
    close(g_udp);
    close(g_tcp);
    close(g_master_tcp);
    char cmd[128];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", g_root);
    assert(system(cmd) == 0);
    puts("test_net: ok");
    return 0;
}
