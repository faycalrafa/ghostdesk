/* The service `reach` (R3): three engines on loopback. 127.0.9.0/24 stands for the network behind
 * the router: A lives there, and B and C dial it. */

#define TR_NEARBY_INTERNAL
#define TR_REACH_INTERNAL
#include "nearby/tr_nearby.h"
#include "nearby/tr_reach.h"
#include "transfer/tr_transfer_internal.h"

#undef NDEBUG
#include <arpa/inet.h>
#include <assert.h>
#include <errno.h>
#include <netinet/in.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define WAIT(cond) \
    for (int i_ = 0; !(cond); ++i_, usleep(1000)) assert(i_ < 30000)

static char g_root[64] = "/tmp/gd-reach-XXXXXX";

/* The test service: counts what arrives, and can stop taking it. */
typedef struct {
    atomic_int opened, closed;
    atomic_size_t got;
    atomic_bool stuck;
    tr_nearby_channel_t *_Atomic last;
} seen_t;

static seen_t SA, SB, SC;

/* Nothing here stages a file. */
void tr_transfer_ensure_staging_dir(char *out, size_t cap) { snprintf(out, cap, "%s", g_root); }

void tr_transfer_prune_staging(const char *drops_dir, time_t max_age_sec, const char *skip_name) {
    (void)drops_dir, (void)max_age_sec, (void)skip_name;
}

static tr_nearby_verdict_t judge(void *user, const tr_nearby_service_ask_t *ask, const char **reason, char **answer) {
    (void)user, (void)ask, (void)reason, (void)answer;
    return TR_NEARBY_LET_IN;
}

static void on_open(void *user, tr_nearby_channel_t *c, const tr_nearby_service_ask_t *ask, const tr_jv_t *answer) {
    seen_t *s = user;
    (void)ask, (void)answer;
    atomic_store(&s->last, tr_nearby_channel_ref(c));
    atomic_fetch_add(&s->opened, 1);
}

static void on_packet(void *user, tr_nearby_channel_t *c, uint8_t kind, const uint8_t *data, size_t len) {
    seen_t *s = user;
    (void)c, (void)kind, (void)data;
    while (atomic_load(&s->stuck)) usleep(1000);
    atomic_fetch_add(&s->got, len);
}

static void on_close(void *user, tr_nearby_channel_t *c, const char *reason) {
    (void)c, (void)reason;
    atomic_fetch_add(&((seen_t *)user)->closed, 1);
}

static tr_nearby_t *start(const char *name, seen_t *s, tr_transfer_t *transfer) {
    char key[128];
    snprintf(key, sizeof(key), "%s/%s", g_root, name);
    tr_nearby_config_t cfg = {.identity_path = key, .display_name = name, .transfer = transfer};
    tr_nearby_t *n = tr_nearby_start(&cfg);
    assert(n);
    const tr_nearby_service_t service = {.name = "probe", .judge = judge, .on_open = on_open,
                                         .on_packet = on_packet, .on_close = on_close, .user = s};
    assert(tr_nearby_service_add(n, &service));
    return n;
}

static bool find(tr_nearby_t *n, tr_nearby_t *other, tr_nearby_device_t *out) {
    tr_nearby_device_t list[TR_NEARBY_DEVICES_MAX];
    size_t count = tr_nearby_devices(n, list, TR_NEARBY_DEVICES_MAX);
    for (size_t i = 0; i < count; ++i) {
        if (strcmp(list[i].id, tr_nearby_id(other)) != 0) continue;
        if (out) *out = list[i];
        return true;
    }
    return false;
}

/* The route `reach` of `n` to `other`, and who passes on. */
static bool reaches(tr_nearby_t *n, tr_nearby_t *other, const char *through) {
    bool ok = false;
    pthread_mutex_lock(&n->mu);
    const tr_nearby_seen_t *d = tr_nearby_listed_locked(n, tr_nearby_id(other));
    if (d && d->routes[TR_NEARBY_REACH].seen_ms) ok = strcmp(d->routes[TR_NEARBY_REACH].via, through) == 0;
    pthread_mutex_unlock(&n->mu);
    return ok;
}

static tr_nearby_channel_t *open_probe(tr_nearby_t *from, tr_nearby_t *to, seen_t *here, seen_t *there) {
    int mine = atomic_load(&here->opened), theirs = atomic_load(&there->opened);
    char id[17], err[96];
    assert(tr_nearby_channel_open(from, tr_nearby_id(to), "probe", NULL, NULL, id, err, sizeof(err)));
    WAIT(atomic_load(&here->opened) > mine && atomic_load(&there->opened) > theirs);
    return atomic_load(&here->last);
}

static void close_probe(tr_nearby_channel_t *c, seen_t *here, seen_t *there) {
    int mine = atomic_load(&here->closed), theirs = atomic_load(&there->closed);
    tr_nearby_channel_close(c, "ended");
    WAIT(atomic_load(&here->closed) > mine && atomic_load(&there->closed) > theirs);
    tr_nearby_channel_unref(c);
    tr_nearby_channel_unref(atomic_load(&there->last));
}

/* Sends `total` bytes and waits until they all arrived; returns the milliseconds. */
static int64_t pour(tr_nearby_channel_t *c, seen_t *there, size_t total) {
    static uint8_t block[32 * 1024];
    size_t before = atomic_load(&there->got);
    int64_t start_ms = tr_nearby_now_ms();
    for (size_t sent = 0; sent < total; sent += sizeof(block)) {
        WAIT(tr_nearby_channel_backlog(c) < (1u << 20));
        assert(tr_nearby_channel_send(c, 2, block, sizeof(block), false));
    }
    WAIT(atomic_load(&there->got) >= before + total);
    return tr_nearby_now_ms() - start_ms;
}

static int dial(tr_nearby_t *n, tr_nearby_t *through, const char *to) {
    return tr_reach_dial(n, through ? tr_nearby_id(through) : "", to, tr_nearby_now_ms() + 5000);
}

int main(void) {
    assert(mkdtemp(g_root));
    tr_transfer_t *transfer = tr_transfer_create();
    assert(transfer);
    tr_nearby_test_outer(inet_addr("127.0.9.0"), inet_addr("255.255.255.0"));
    tr_nearby_t *a = start("reach-a", &SA, transfer), *b = start("reach-b", &SB, transfer);
    tr_nearby_t *c = start("reach-c", &SC, transfer);
    assert(tr_nearby_key_is_reach(tr_nearby_reach_key(tr_nearby_id(a))));
    assert(!tr_nearby_ip_allowed(tr_nearby_reach_key(tr_nearby_id(a))));

    /* B dials A behind the router; A lists B by `reach`. */
    tr_nearby_test_add_device(b, tr_nearby_id(a), "A", "127.0.9.1", tr_nearby_port(a));
    WAIT(reaches(a, b, "") && reaches(b, a, ""));
    tr_nearby_device_t d;
    assert(find(a, b, &d) && d.via_reach && !d.through[0] && !d.address[0]);

    /* R10: behind the router, not over the Internet; a link of R6 says so. */
    assert(!tr_reach_is_wan(a, tr_nearby_id(b)) && !tr_reach_is_wan(a, "ffffffffffffffffffffffffffffffff"));
    pthread_mutex_lock(&a->reach->mu);
    reach_link_t *link = tr_reach_link_locked(a->reach, tr_nearby_id(b));
    assert(link);
    link->wan = true;
    pthread_mutex_unlock(&a->reach->mu);
    assert(tr_reach_is_wan(a, tr_nearby_id(b)) && !tr_reach_is_wan(a, tr_nearby_id(c)));
    pthread_mutex_lock(&a->reach->mu);
    link->wan = false;
    pthread_mutex_unlock(&a->reach->mu);

    /* A opens a service channel to B, which dialled: it runs in a stream. */
    tr_nearby_channel_t *ch = open_probe(a, b, &SA, &SB);
    assert(!tr_nearby_channel_via_bluetooth(ch));
    (void)pour(ch, &SB, 3u << 20); /* beyond the window */

    /* A stream that is never read does not block another one. */
    atomic_store(&SB.stuck, true);
    static uint8_t block[32 * 1024];
    for (int i = 0; i < 96; ++i) assert(tr_nearby_channel_send(ch, 2, block, sizeof(block), false));
    size_t got = atomic_load(&SC.got);
    tr_nearby_test_add_device(c, tr_nearby_id(a), "A", "127.0.9.1", tr_nearby_port(a));
    WAIT(reaches(a, c, "") && reaches(c, a, ""));
    int fd = dial(a, NULL, tr_nearby_id(b)); /* a second stream on the same channel */
    assert(fd >= 0);
    tr_nearby_tls_t t = {.fd = fd, .stop_fd = {-1, -1}};
    assert(tr_nearby_tls_handshake(&t, a->ctx, false, tr_nearby_now_ms() + 5000) == TR_NEARBY_IO_OK);
    char peer[33];
    assert(tr_nearby_tls_peer_id(&t, peer) && strcmp(peer, tr_nearby_id(b)) == 0);
    tr_nearby_tls_close(&t, false);
    assert(atomic_load(&SC.got) == got);
    atomic_store(&SB.stuck, false);
    close_probe(ch, &SA, &SB);

    /* A passes nothing on between strangers while it is no node. */
    assert(dial(c, a, tr_nearby_id(b)) < 0 && errno == EDQUOT);
    assert(!find(c, b, NULL) || !reaches(c, b, tr_nearby_id(a)));

    /* A stream to a device that is gone. */
    tr_reach_set_node(a, true);
    assert(dial(c, a, "ffffffffffffffffffffffffffffffff") < 0 && errno == ENOENT);

    /* C reaches B through A as a node. A lists B at once; C proves B's key through A. */
    WAIT(reaches(c, b, tr_nearby_id(a)));
    assert(find(c, b, &d) && d.via_reach && strcmp(d.through, "A") == 0);
    fd = dial(c, a, tr_nearby_id(b));
    assert(fd >= 0);
    t = (tr_nearby_tls_t){.fd = fd, .stop_fd = {-1, -1}};
    assert(tr_nearby_tls_handshake(&t, c->ctx, false, tr_nearby_now_ms() + 5000) == TR_NEARBY_IO_OK);
    /* The far end proves its own key, not the node's. */
    assert(tr_nearby_tls_peer_id(&t, peer) && strcmp(peer, tr_nearby_id(b)) == 0);
    tr_nearby_tls_close(&t, false);

    ch = open_probe(c, b, &SC, &SB);
    int64_t ms = pour(ch, &SB, 1536u * 1024u);
    assert(ms >= 1500); /* strangers: 512 KiB/s */

    /* Two streams for a stranger, the channel being one of them. */
    usleep(200000);
    int one = dial(c, a, tr_nearby_id(b));
    assert(one >= 0);
    assert(dial(c, a, tr_nearby_id(b)) < 0 && errno == EDQUOT);
    close(one);
    close_probe(ch, &SC, &SB);

    /* When A goes, the routes through it go. */
    tr_nearby_stop(a);
    WAIT(!find(b, c, NULL) && !reaches(c, b, tr_nearby_id(a)));

    tr_nearby_stop(b);
    tr_nearby_stop(c);
    tr_transfer_destroy(transfer);
    char cmd[128];
    snprintf(cmd, sizeof(cmd), "rm -rf %s", g_root);
    assert(system(cmd) == 0);
    puts("test_reach: ok");
    return 0;
}
