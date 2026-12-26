#include "mdns/tr_mdns.h"
#include "mdns/tr_mdns_browse.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define CHECK(cond)                                                               \
    do {                                                                          \
        if (!(cond)) {                                                            \
            fprintf(stderr, "FAIL: %s (%s:%d)\n", #cond, __FILE__, __LINE__);     \
            exit(1);                                                              \
        }                                                                         \
    } while (0)

#define SERVICE "_ghostdesk-share._tcp.local"
#define ID "0123456789abcdef0123456789abcdef"
#define INSTANCE "GhostDesk " ID
#define SRC "192.168.1.9"

/* Builds packets no well-behaved responder would send. */
typedef struct {
    uint8_t buf[9000];
    size_t len;
} packet_t;

static void put(packet_t *p, const void *data, size_t len) {
    CHECK(p->len + len <= sizeof(p->buf));
    memcpy(p->buf + p->len, data, len);
    p->len += len;
}

static void put_u16(packet_t *p, unsigned v) {
    uint8_t b[2] = {(uint8_t)(v >> 8), (uint8_t)v};
    put(p, b, 2);
}

/* `path` is a list of labels separated by '/', so that a label may hold dots. */
static void put_name(packet_t *p, const char *path) {
    while (*path) {
        uint8_t n = (uint8_t)strcspn(path, "/");
        put(p, &n, 1);
        put(p, path, n);
        path += n;
        if (*path) ++path;
    }
    put(p, "", 1);
}

#define SVC_PATH "_ghostdesk-share/_tcp/local"
#define INST_PATH INSTANCE "/" SVC_PATH

static void begin(packet_t *p) {
    memset(p, 0, sizeof(*p));
    p->len = 12;
    p->buf[2] = 0x84;
}

/* Record header in the section whose count sits at byte `section`; returns where
 * the data length goes. */
static size_t rr(packet_t *p, int section, const char *owner, unsigned type, unsigned ttl) {
    p->buf[section + 1]++;
    put_name(p, owner);
    put_u16(p, type);
    put_u16(p, 1);
    put_u16(p, 0);
    put_u16(p, ttl);
    put_u16(p, 0);
    return p->len - 2;
}

static void end_rr(packet_t *p, size_t at) {
    size_t n = p->len - at - 2;
    p->buf[at] = (uint8_t)(n >> 8);
    p->buf[at + 1] = (uint8_t)n;
}

static void add_ptr(packet_t *p, int section, unsigned ttl, const char *target) {
    size_t at = rr(p, section, SVC_PATH, 12, ttl);
    put_name(p, target);
    end_rr(p, at);
}

static void add_srv(packet_t *p, int section, unsigned ttl, unsigned port, const char *host) {
    size_t at = rr(p, section, INST_PATH, 33, ttl);
    put_u16(p, 0);
    put_u16(p, 0);
    put_u16(p, port);
    put_name(p, host);
    end_rr(p, at);
}

/* `entries` ends with NULL. */
static void add_txt(packet_t *p, int section, const char *const *entries) {
    size_t at = rr(p, section, INST_PATH, 16, 120);
    for (; *entries; ++entries) {
        uint8_t n = (uint8_t)strlen(*entries);
        put(p, &n, 1);
        put(p, *entries, n);
    }
    end_rr(p, at);
}

static void add_a(packet_t *p, int section, const char *host, const uint8_t ip[4]) {
    size_t at = rr(p, section, host, 1, 120);
    put(p, ip, 4);
    end_rr(p, at);
}

enum { AN = 6, NS = 8, AR = 10 };

static size_t parse(const packet_t *p, tr_mdns_found_t *f) {
    return tr_mdns_parse_response(p->buf, p->len, SERVICE, SRC, f, 1);
}

static tr_mdns_config_t share_config(void) {
    tr_mdns_config_t cfg;
    memset(&cfg, 0, sizeof(cfg));
    snprintf(cfg.display_name, sizeof(cfg.display_name), "Brother PC");
    snprintf(cfg.host_ip, sizeof(cfg.host_ip), "127.0.0.1");
    snprintf(cfg.service, sizeof(cfg.service), SERVICE);
    snprintf(cfg.instance, sizeof(cfg.instance), INSTANCE);
    snprintf(cfg.txt[0], sizeof(cfg.txt[0]), "v=1");
    snprintf(cfg.txt[1], sizeof(cfg.txt[1]), "id=" ID);
    snprintf(cfg.txt[2], sizeof(cfg.txt[2]), "name=Téléphone d'Amélie");
    snprintf(cfg.txt[3], sizeof(cfg.txt[3]), "type=phone");
    cfg.txt_count = 4;
    cfg.port = 7445;
    return cfg;
}

static void check_share(const tr_mdns_found_t *f, bool gone) {
    CHECK(strcmp(f->id, ID) == 0);
    CHECK(strcmp(f->name, "Téléphone d'Amélie") == 0);
    CHECK(strcmp(f->type, "phone") == 0);
    CHECK(strcmp(f->ip, SRC) == 0); /* not the announced one */
    CHECK(f->port == 7445);
    CHECK(f->gone == gone);
}

static void test_round_trip(void) {
    tr_mdns_config_t cfg = share_config();
    uint8_t pkt[1500];
    tr_mdns_found_t f[2];
    size_t len = tr_mdns_build_announce(&cfg, 120, pkt, sizeof(pkt));
    CHECK(len > 0);
    CHECK(tr_mdns_parse_response(pkt, len, SERVICE, SRC, f, 2) == 1);
    check_share(&f[0], false);
    CHECK(tr_mdns_parse_response(pkt, len, SERVICE, SRC, f, 0) == 0);
    CHECK(tr_mdns_parse_response(pkt, len, "_ghostdesk._tcp.local", SRC, f, 2) == 0);

    pkt[2] = 0;
    CHECK(tr_mdns_parse_response(pkt, len, SERVICE, SRC, f, 2) == 0);

    len = tr_mdns_build_announce(&cfg, 0, pkt, sizeof(pkt));
    CHECK(tr_mdns_parse_response(pkt, len, SERVICE, SRC, f, 2) == 1);
    check_share(&f[0], true);

    len = tr_mdns_build_announce(&cfg, 120, pkt, sizeof(pkt));
    CHECK(tr_mdns_parse_response(pkt, len, SERVICE, NULL, f, 2) == 0); /* nowhere to connect to */
}

static void test_joins(void) {
    static const char *const good[] = {"v=1", "ID=0123456789ABCDEF0123456789ABCDEF", "name=PC", "type=toaster",
                                       "name=later", NULL};
    static const uint8_t ip1[4] = {10, 0, 0, 1}, ip2[4] = {192, 168, 1, 10};
    packet_t p;
    tr_mdns_found_t f;

    /* Any order, across all three sections. The announced addresses, which could be
     * anybody's, are not used: only where the packet came from. */
    begin(&p);
    add_a(&p, AN, "other/local", ip2);
    add_a(&p, AN, "pc/local", ip1);
    add_txt(&p, AN, good);
    add_ptr(&p, NS, 120, INST_PATH);
    add_srv(&p, AR, 120, 7445, "PC/local");
    CHECK(parse(&p, &f) == 1);
    CHECK(strcmp(f.id, ID) == 0 && strcmp(f.name, "PC") == 0);
    CHECK(strcmp(f.type, "desktop") == 0 && strcmp(f.ip, SRC) == 0 && !f.gone);

    /* A text record of another instance is not joined. */
    begin(&p);
    add_srv(&p, AN, 120, 7445, "pc/local");
    CHECK(parse(&p, &f) == 0);
    size_t at = rr(&p, AN, "Other/" SVC_PATH, 16, 120);
    put(&p, "\3v=1\43id=" ID, 40);
    end_rr(&p, at);
    CHECK(parse(&p, &f) == 0);

    /* Goodbyes: the PTR record alone, and a renamed instance. */
    begin(&p);
    add_ptr(&p, AN, 0, INST_PATH);
    CHECK(parse(&p, &f) == 1 && f.gone && strcmp(f.id, ID) == 0);
    begin(&p);
    add_ptr(&p, AN, 0, INSTANCE " (2)/" SVC_PATH);
    CHECK(parse(&p, &f) == 1 && f.gone && strcmp(f.id, ID) == 0);
    begin(&p);
    add_ptr(&p, AN, 0, INSTANCE "0/" SVC_PATH);
    CHECK(parse(&p, &f) == 0);
    begin(&p);
    add_ptr(&p, AN, 120, INST_PATH);
    CHECK(parse(&p, &f) == 0);
}

static size_t parse_txt(const char *const *entries, unsigned port, tr_mdns_found_t *f) {
    packet_t p;
    begin(&p);
    add_srv(&p, AN, 120, port, "pc/local");
    add_txt(&p, AN, entries);
    return parse(&p, f);
}

static void test_fields(void) {
#define TXT(...) (const char *const[]){__VA_ARGS__, NULL}
    tr_mdns_found_t f;
    CHECK(parse_txt(TXT("v=1", "id=" ID), 7445, &f) == 1);
    CHECK(strcmp(f.name, ID) == 0);
    CHECK(parse_txt(TXT("v=1", "id=" ID), 0, &f) == 0);
    CHECK(parse_txt(TXT("id=" ID), 7445, &f) == 0);
    CHECK(parse_txt(TXT("v=2", "id=" ID), 7445, &f) == 0);
    CHECK(parse_txt(TXT("v=11", "id=" ID), 7445, &f) == 0);
    CHECK(parse_txt(TXT("v=1", "name=x"), 7445, &f) == 0);
    CHECK(parse_txt(TXT("v=1", "id=0123456789abcdef"), 7445, &f) == 0);
    CHECK(parse_txt(TXT("v=1", "id=" ID "0"), 7445, &f) == 0);
    CHECK(parse_txt(TXT("v=1", "id=0123456789abcdef0123456789abcdeg"), 7445, &f) == 0);

    CHECK(parse_txt(TXT("v=1", "id=" ID, "name=a\nb\x7f\xc2\x85""c"), 7445, &f) == 1);
    CHECK(strcmp(f.name, "a_b__c") == 0);
    static const char *const bad[] = {
        "name=", "name=\xff", "name=\xc3", "name=\xc0\xaf", "name=\xed\xa0\x80", "name=\xf4\x90\x80\x80",
        "name=1234567890123456789012345678901234567890123456789012345678901234",
    };
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) {
        CHECK(parse_txt(TXT("v=1", "id=" ID, bad[i]), 7445, &f) == 1);
        CHECK(strcmp(f.name, ID) == 0);
    }
    CHECK(parse_txt(TXT("v=1", "id=" ID,
                        "name=123456789012345678901234567890123456789012345678901234567890123"),
                    7445, &f) == 1);
    CHECK(strlen(f.name) == 63);
    CHECK(parse_txt(TXT("v=1", "id=" ID, "type=phone", "form=tv"), 7445, &f) == 1);
    CHECK(strcmp(f.form, "tv") == 0);
    CHECK(parse_txt(TXT("v=1", "id=" ID, "form=x"), 7445, &f) == 1);
    CHECK(f.form[0] == '\0');
#undef TXT
}

static void test_malformed(void) {
    static const char *const good[] = {"v=1", "id=" ID, NULL};
    packet_t p;
    tr_mdns_found_t f;

    /* A name that points at itself, and two that point at each other. */
    begin(&p);
    p.buf[AN + 1] = 1;
    put(&p, "\xc0\x0c\0\x0c\0\1\0\0\0\0\0\0", 12);
    CHECK(parse(&p, &f) == 0);
    begin(&p);
    p.buf[AN + 1] = 1;
    put(&p, "\xc0\x0e\xc0\x0c\0\x0c\0\1\0\0\0\0\0\0", 14);
    CHECK(parse(&p, &f) == 0);

    /* A record name that runs past its own data into the next record. */
    begin(&p);
    add_srv(&p, AN, 120, 7445, "pc/local");
    add_txt(&p, AN, good);
    CHECK(parse(&p, &f) == 1);
    begin(&p);
    size_t at = rr(&p, AN, INST_PATH, 33, 120);
    put(&p, "\0\0\0\0\x1d\x15\2pc", 9);
    end_rr(&p, at);
    add_txt(&p, AN, good);
    CHECK(parse(&p, &f) == 0);

    /* A text entry longer than its record. */
    begin(&p);
    add_srv(&p, AN, 120, 7445, "pc/local");
    at = rr(&p, AN, INST_PATH, 16, 120);
    put(&p, "\3v=1\x30id=" ID, 40);
    end_rr(&p, at);
    CHECK(parse(&p, &f) == 0);

    /* More instances than the parser keeps, and a caller with little room. */
    begin(&p);
    for (int i = 0; i < 60; ++i) {
        char target[96];
        snprintf(target, sizeof(target), "GhostDesk 000000000000000000000000000000%02x/" SVC_PATH, i);
        add_ptr(&p, AN, 0, target);
    }
    tr_mdns_found_t many[60];
    CHECK(tr_mdns_parse_response(p.buf, p.len, SERVICE, SRC, many, 60) == 32);
    CHECK(tr_mdns_parse_response(p.buf, p.len, SERVICE, SRC, many, 3) == 3);
}

/* Each packet gets its own exact-size allocation, so that a memory checker sees
 * any read past its end. */
static size_t parse_exact(const uint8_t *data, size_t len) {
    uint8_t *copy = malloc(len ? len : 1);
    CHECK(copy != NULL);
    memcpy(copy, data, len);
    tr_mdns_found_t f[4];
    size_t n = tr_mdns_parse_response(copy, len, SERVICE, SRC, f, 4);
    CHECK(n <= 4);
    for (size_t i = 0; i < n; ++i) CHECK(strlen(f[i].id) == 32 && f[i].name[0]);
    free(copy);
    return n;
}

static void test_random(void) {
    tr_mdns_config_t cfg = share_config();
    uint8_t good[1500], pkt[1500];
    size_t len = tr_mdns_build_announce(&cfg, 120, good, sizeof(good));
    for (size_t i = 0; i < len; ++i) CHECK(parse_exact(good, i) == 0);
    CHECK(parse_exact(good, len) == 1);

    srand(1);
    for (int i = 0; i < 10000; ++i) {
        size_t n = (size_t)rand() % 600;
        for (size_t k = 0; k < n; ++k) pkt[k] = (uint8_t)rand();
        if (n > 12) {
            pkt[2] = 0x84;
            memset(pkt + 4, 0, 8);
            pkt[7] = (uint8_t)(rand() % 6);
        }
        (void)parse_exact(pkt, n);

        /* Damage to a valid packet reaches deeper than noise does. */
        memcpy(pkt, good, len);
        for (int k = rand() % 4; k >= 0; --k) pkt[(size_t)rand() % len] = (uint8_t)rand();
        (void)parse_exact(pkt, len);
    }
}

typedef struct {
    pthread_mutex_t mu;
    int found, gone, wrong;
} seen_t;

static void on_found(void *user, const tr_mdns_found_t *f) {
    seen_t *s = user;
    pthread_mutex_lock(&s->mu);
    if (strcmp(f->id, ID) != 0 || f->port != 7445) s->wrong++;
    else if (f->gone) s->gone++;
    else s->found++;
    pthread_mutex_unlock(&s->mu);
}

static bool wait_for(seen_t *s, const int *counter) {
    for (int i = 0; i < 100; ++i) {
        pthread_mutex_lock(&s->mu);
        int n = *counter;
        pthread_mutex_unlock(&s->mu);
        if (n > 0) return true;
        usleep(50 * 1000);
    }
    return false;
}

static void test_network(void) {
    tr_mdns_config_t cfg = share_config();
    seen_t first = {.mu = PTHREAD_MUTEX_INITIALIZER}, second = {.mu = PTHREAD_MUTEX_INITIALIZER};

    tr_mdns_browse_t *a = tr_mdns_browse_start(SERVICE, "127.0.0.1", on_found, &first);
    CHECK(a != NULL);
    tr_mdns_t *mdns = tr_mdns_start(&cfg);
    CHECK(mdns != NULL);
    CHECK(wait_for(&first, &first.found));

    /* The two announcements are over: only an answer to its query can be heard. */
    usleep(1200 * 1000);
    tr_mdns_browse_t *b = tr_mdns_browse_start(SERVICE, "127.0.0.1", on_found, &second);
    CHECK(b != NULL);
    CHECK(wait_for(&second, &second.found));

    tr_mdns_stop(mdns);
    CHECK(wait_for(&first, &first.gone));
    CHECK(wait_for(&second, &second.gone));
    tr_mdns_browse_stop(a);
    tr_mdns_browse_stop(b);
    CHECK(first.wrong == 0 && second.wrong == 0);
}

static void test_start_arguments(void) {
    seen_t s = {.mu = PTHREAD_MUTEX_INITIALIZER};
    CHECK(tr_mdns_browse_start(NULL, NULL, on_found, &s) == NULL);
    CHECK(tr_mdns_browse_start(SERVICE, NULL, NULL, &s) == NULL);
    CHECK(tr_mdns_browse_start("", NULL, on_found, &s) == NULL);
    CHECK(tr_mdns_browse_start("a..b", NULL, on_found, &s) == NULL);
    CHECK(tr_mdns_browse_start("_a_service_name_that_is_far_too_long._to_fit_in_the_buffer._tcp.local",
                               NULL, on_found, &s) == NULL);
    tr_mdns_browse_stop(NULL);
}

int main(void) {
    test_round_trip();
    test_joins();
    test_fields();
    test_malformed();
    test_random();
    test_start_arguments();
    if (getenv("GD_MDNS_NET")) test_network();
    else printf("test_mdns_browse: network part skipped (GD_MDNS_NET is unset)\n");
    printf("test_mdns_browse: ALL PASSED\n");
    return 0;
}
