#include "net/gd_masters.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#define CHECK(expr)                                                                 \
    do {                                                                            \
        if (!(expr)) {                                                              \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #expr);         \
            exit(1);                                                                \
        }                                                                           \
    } while (0)

static void write_all(const char *path, const char *text) {
    FILE *f = fopen(path, "w");
    CHECK(f != NULL);
    CHECK(fwrite(text, 1, strlen(text), f) == strlen(text));
    CHECK(fclose(f) == 0);
}

static size_t read_all(const char *path, char *buf, size_t cap) {
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    size_t n = fread(buf, 1, cap - 1, f);
    fclose(f);
    buf[n] = '\0';
    return n;
}

static void test_parse_valid_and_invalid(void) {
    const char *good =
        "{\"version\":1,\"updated_at\":\"2026-12-29\",\"masters\":["
        "{\"id\":\"master-eu-1\",\"signal_url\":\"wss://eu1.lightsout.app/ws\","
        "\"api_url\":\"https://eu1.lightsout.app:8443\",\"region\":\"eu-west\",\"lat\":48.85,\"lon\":2.35},"
        "{\"id\":\"m-us\",\"signal_url\":\"wss://us.lightsout.app\",\"api_url\":\"https://us.lightsout.app\","
        "\"region\":\"us-east\"}"
        "]}";
    gd_masters_t list = {0};
    CHECK(gd_masters_parse(good, strlen(good), 1, &list) == 2);
    CHECK(list.count == 2);
    CHECK(strcmp(list.m[0].id, "master-eu-1") == 0);
    CHECK(strcmp(list.m[0].signal_url, "wss://eu1.lightsout.app/ws") == 0);
    CHECK(strcmp(list.m[0].api_url, "https://eu1.lightsout.app:8443") == 0);
    CHECK(strcmp(list.m[0].region, "eu-west") == 0);
    CHECK(list.m[0].placed && list.m[0].lat > 48.0 && list.m[0].lon > 2.0);
    CHECK(list.m[0].tier == 1);
    CHECK(!list.m[1].placed);

    const char *bad_entries =
        "{\"version\":1,\"updated_at\":\"2026-12-29\",\"masters\":["
        "{\"id\":\"a1\",\"signal_url\":\"wss://a.net\",\"api_url\":\"http://a.net\",\"region\":\"eu\"},"
        "{\"id\":\"a2\",\"signal_url\":\"ws://a.net\",\"api_url\":\"https://a.net\",\"region\":\"eu\"},"
        "{\"id\":\"a3\",\"signal_url\":\"wss://u@a.net/ws\",\"api_url\":\"https://a.net\",\"region\":\"eu\"},"
        "{\"id\":\"a4\",\"signal_url\":\"wss://a.net/ws?k=1\",\"api_url\":\"https://a.net\",\"region\":\"eu\"},"
        "{\"id\":\"a5\",\"signal_url\":\"wss://a.net/ws\",\"api_url\":\"https://a.net/api\",\"region\":\"eu\"},"
        "{\"id\":\"a6\",\"signal_url\":\"wss://a.net/ws\",\"api_url\":\"https://a.net\",\"region\":\"EU_WEST\"},"
        "{\"id\":\"a7\",\"signal_url\":\"wss://a.net/ws\",\"api_url\":\"https://a.net\",\"region\":\"eu\",\"lat\":91,\"lon\":0},"
        "{\"id\":\"a8\",\"signal_url\":\"wss://a.net/ws\",\"api_url\":\"https://a.net\",\"region\":\"eu\",\"lat\":0,\"lon\":-181},"
        "{\"id\":\"a9\",\"signal_url\":\"wss://a.net/ws\",\"api_url\":\"https://a.net\",\"region\":\"eu\",\"lat\":10},"
        "{\"id\":\"a10\",\"signal_url\":\"wss://a.net/ws#f\",\"api_url\":\"https://a.net\",\"region\":\"eu\"}"
        "]}";
    memset(&list, 0, sizeof(list));
    CHECK(gd_masters_parse(bad_entries, strlen(bad_entries), 1, &list) == 0);
    CHECK(list.count == 0);

    const char *v2 = "{\"version\":2,\"masters\":[{\"id\":\"m1\",\"signal_url\":\"wss://a.net\",\"api_url\":\"https://a.net\",\"region\":\"eu\"}]}";
    CHECK(gd_masters_parse(v2, strlen(v2), 1, &list) == 0);
    CHECK(gd_masters_parse("{broken", 7, 1, &list) == 0);
}

static void test_caps_and_dedup(void) {
    char many[GD_MASTERS_FILE_MAX + 1];
    size_t pos = (size_t)snprintf(many, sizeof(many), "{\"version\":1,\"masters\":[");
    for (int i = 0; i < 40; ++i) {
        pos += (size_t)snprintf(many + pos, sizeof(many) - pos,
                                "%s{\"id\":\"m-%d\",\"signal_url\":\"wss://m%d.net\",\"api_url\":\"https://m%d.net\",\"region\":\"r\"}",
                                i ? "," : "", i, i, i);
    }
    pos += (size_t)snprintf(many + pos, sizeof(many) - pos, "]}");
    CHECK(pos <= GD_MASTERS_FILE_MAX);

    gd_masters_t list = {0};
    CHECK(gd_masters_parse(many, pos, 1, &list) == 32);
    CHECK(list.count == 32);

    char too_big[GD_MASTERS_FILE_MAX + 2];
    memset(too_big, ' ', GD_MASTERS_FILE_MAX + 1);
    memcpy(too_big, "{\"version\":1,\"masters\":[]}", 26);
    too_big[GD_MASTERS_FILE_MAX + 1] = '\0';
    memset(&list, 0, sizeof(list));
    CHECK(gd_masters_parse(too_big, GD_MASTERS_FILE_MAX + 1, 1, &list) == 0);

    const char *tier1 = "{\"version\":1,\"masters\":[{\"id\":\"m1\",\"signal_url\":\"wss://m1.net\",\"api_url\":\"https://m1.net\",\"region\":\"eu\"}]}";
    const char *tier2 =
        "{\"version\":1,\"masters\":["
        "{\"id\":\"m1\",\"signal_url\":\"wss://other.net\",\"api_url\":\"https://other.net\",\"region\":\"eu\"},"
        "{\"id\":\"m2\",\"signal_url\":\"wss://m1.net\",\"api_url\":\"https://m2.net\",\"region\":\"eu\"},"
        "{\"id\":\"m3\",\"signal_url\":\"wss://m3.net\",\"api_url\":\"https://m3.net\",\"region\":\"us\"}"
        "]}";
    memset(&list, 0, sizeof(list));
    CHECK(gd_masters_parse(tier1, strlen(tier1), 1, &list) == 1);
    CHECK(gd_masters_parse(tier2, strlen(tier2), 2, &list) == 1);
    CHECK(list.count == 2);
    CHECK(strcmp(list.m[0].id, "m1") == 0 && list.m[0].tier == 1);
    CHECK(strcmp(list.m[1].id, "m3") == 0 && list.m[1].tier == 2);
}

static void test_load_and_keep(void) {
    char tmp[] = "/tmp/gd-masters-test-XXXXXX";
    CHECK(mkdtemp(tmp) != NULL);
    char cfg_dir[512], cache_path[512], t1_path[512];
    snprintf(cfg_dir, sizeof(cfg_dir), "%s/ghostdesk", tmp);
    snprintf(cache_path, sizeof(cache_path), "%s/relay-masters.json", cfg_dir);
    snprintf(t1_path, sizeof(t1_path), "%s/tier1.json", tmp);
    CHECK(mkdir(cfg_dir, 0700) == 0);
    CHECK(setenv("XDG_CONFIG_HOME", tmp, 1) == 0);
    CHECK(unsetenv("GHOSTDESK_TEST_MASTERS") == 0);

    gd_masters_t list;
    gd_masters_load(&list);
    CHECK(list.count == 0);

    const char *t1 = "{\"version\":1,\"masters\":[{\"id\":\"first\",\"signal_url\":\"wss://f.net\",\"api_url\":\"https://f.net\",\"region\":\"eu\"}]}";
    write_all(t1_path, t1);
    CHECK(setenv("GHOSTDESK_TEST_MASTERS", t1_path, 1) == 0);

    const char *t2 =
        "{\"version\":1,\"masters\":["
        "{\"id\":\"first\",\"signal_url\":\"wss://dup-id.net\",\"api_url\":\"https://dup-id.net\",\"region\":\"eu\"},"
        "{\"id\":\"dup-url\",\"signal_url\":\"wss://f.net\",\"api_url\":\"https://dup-url.net\",\"region\":\"eu\"},"
        "{\"id\":\"second\",\"signal_url\":\"wss://s.net\",\"api_url\":\"https://s.net\",\"region\":\"us\"}"
        "]}";
    CHECK(gd_masters_keep(t2, strlen(t2)));
    CHECK(!gd_masters_keep("{broken", 7));
    CHECK(!gd_masters_keep("{\"version\":2,\"masters\":[]}", 26));

    char saved[GD_MASTERS_FILE_MAX + 1];
    CHECK(read_all(cache_path, saved, sizeof(saved)) == strlen(t2));
    CHECK(strcmp(saved, t2) == 0);

    gd_masters_load(&list);
    CHECK(list.count == 2);
    CHECK(strcmp(list.m[0].id, "first") == 0 && list.m[0].tier == 1);
    CHECK(strcmp(list.m[1].id, "second") == 0 && list.m[1].tier == 2);

    unlink(cache_path);
    unlink(t1_path);
    rmdir(cfg_dir);
    rmdir(tmp);
}

static void test_server_order(void) {
    char tmp[] = "/tmp/gd-masters-ord-XXXXXX";
    CHECK(mkdtemp(tmp) != NULL);
    char cfg_dir[512], srv_path[512], t1_path[512];
    snprintf(cfg_dir, sizeof(cfg_dir), "%s/ghostdesk", tmp);
    snprintf(srv_path, sizeof(srv_path), "%s/servers.json", cfg_dir);
    snprintf(t1_path, sizeof(t1_path), "%s/tier1.json", tmp);
    CHECK(mkdir(cfg_dir, 0700) == 0);
    CHECK(setenv("XDG_CONFIG_HOME", tmp, 1) == 0);
    write_all(t1_path, "{\"version\":1,\"masters\":[{\"id\":\"list-1\",\"signal_url\":\"wss://l1.net\",\"api_url\":\"https://l1.net\",\"region\":\"eu\"}]}");
    CHECK(setenv("GHOSTDESK_TEST_MASTERS", t1_path, 1) == 0);
    write_all(srv_path,
              "{\"v\":1,\"servers\":["
              "{\"id\":\"fr-srv\",\"signal_url\":\"wss://fr.net\",\"api_url\":\"https://fr.net\",\"region\":\"eu\",\"by\":\"aaaa\",\"friends\":false},"
              "{\"id\":\"own-srv\",\"signal_url\":\"wss://own.net\",\"api_url\":\"https://own.net\",\"region\":\"own\",\"by\":\"\",\"friends\":true}"
              "]}");
    gd_masters_t list;
    gd_masters_load(&list);
    CHECK(list.count == 3);
    CHECK(strcmp(list.m[0].id, "own-net-57f28ec760070f17") == 0 && list.m[0].tier == 0);
    CHECK(strcmp(list.m[1].id, "fr-net-b2980487712b5356") == 0 && list.m[1].tier == 0);
    CHECK(strcmp(list.m[2].id, "list-1") == 0 && list.m[2].tier == 1);
    unlink(srv_path); unlink(t1_path); rmdir(cfg_dir); rmdir(tmp);
}

static void test_get_refuses_http(void) {
    int srv = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0);
    CHECK(srv >= 0);
    struct sockaddr_in addr = {.sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
    CHECK(bind(srv, (struct sockaddr *)&addr, sizeof(addr)) == 0);
    CHECK(listen(srv, 4) == 0);
    socklen_t alen = sizeof(addr);
    CHECK(getsockname(srv, (struct sockaddr *)&addr, &alen) == 0);

    char url[64];
    snprintf(url, sizeof(url), "http://127.0.0.1:%u/", (unsigned)ntohs(addr.sin_port));

    char body[GD_MASTERS_FILE_MAX + 1];
    size_t len = 0;
    gd_get_t *g = gd_get_start(url);
    CHECK(g != NULL);
    CHECK(gd_get_done(g, body, &len) == -1);
    gd_get_drop(g);

    g = gd_get_start("http://127.0.0.1/");
    CHECK(g != NULL);
    CHECK(gd_get_done(g, body, &len) == -1);
    gd_get_drop(g);

    struct pollfd p = {.fd = srv, .events = POLLIN};
    CHECK(poll(&p, 1, 50) == 0);
    close(srv);
}

int main(void) {
    test_parse_valid_and_invalid();
    test_caps_and_dedup();
    test_load_and_keep();
    test_server_order();
    test_get_refuses_http();
    return 0;
}
