/* Tests for service "can" (R26): own/friend/stranger, 60s cache, unavailable -> old. */
#include "services/gd_can.h"
#include "services/gd_services.h"
#include "nearby/tr_nearby.h"
#include "transfer/tr_transfer.h"

#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

typedef struct {
    const char *name;
    char config[256];
    tr_transfer_t *transfer;
    tr_nearby_t *n;
    tr_nearby_trust_t *trust;
    gd_services_t *services;
    gd_can_t *can;
} side_t;

static void start_side(side_t *s, const char *root, const char *name, bool with_can) {
    memset(s, 0, sizeof(*s));
    s->name = name;
    snprintf(s->config, sizeof(s->config), "%s/%s", root, name);
    (void)mkdir(s->config, 0700);
    s->transfer = tr_transfer_create();
    assert(s->transfer);
    s->trust = tr_nearby_trust_open(s->config);
    assert(s->trust);
    char key[300];
    snprintf(key, sizeof(key), "%s/key", s->config);
    tr_nearby_config_t cfg = {.identity_path = key, .display_name = name, .transfer = s->transfer, .trust = s->trust};
    s->n = tr_nearby_start(&cfg);
    assert(s->n);
    if (with_can) {
        s->services = gd_services_new(s->n, s->trust);
        assert(s->services);
        s->can = gd_services_can(s->services);
        assert(s->can);
    }
}

static void stop_side(side_t *s) {
    tr_nearby_stop(s->n);
    if (s->services) gd_services_free(s->services);
    tr_nearby_trust_close(s->trust);
    tr_transfer_destroy(s->transfer);
}

static void pair_one(const side_t *s, const side_t *other) {
    tr_nearby_paired_t d = {.user = "Owner", .type = "desktop"};
    snprintf(d.name, sizeof(d.name), "%s", other->name);
    snprintf(d.id, sizeof(d.id), "%s", tr_nearby_id(other->n));
    assert(tr_nearby_trust_add(s->trust, &d));
}

static void intro(const side_t *a, const side_t *b) {
    tr_nearby_test_add_device(a->n, tr_nearby_id(b->n), b->name, "127.0.0.1", tr_nearby_port(b->n));
}

static bool wait_ans(gd_can_t *c, const char *id, gd_can_answer_t *out) {
    for (int i = 0; i < 150; ++i) {
        if (gd_can_of(c, id, out)) return true;
        usleep(20000);
    }
    return false;
}

int main(void) {
    char root[] = "/tmp/gd_can_XXXXXX";
    assert(mkdtemp(root));
    assert(setenv("XDG_CONFIG_HOME", root, 1) == 0);

    side_t a, b, old_peer;
    start_side(&a, root, "can-a", true);
    start_side(&b, root, "can-b", true);
    start_side(&old_peer, root, "can-old", false);

    intro(&a, &b);
    intro(&b, &a);
    intro(&a, &old_peer);
    intro(&old_peer, &a);

    /* A stranger is not asked. One that does not know us refuses: no answer is kept. */
    assert(!gd_can_ask(a.can, tr_nearby_id(b.n)));
    pair_one(&a, &b);
    assert(gd_can_ask(a.can, tr_nearby_id(b.n)));
    usleep(200000);
    gd_can_answer_t ans;
    assert(!gd_can_of(a.can, tr_nearby_id(b.n), &ans));

    /* Own device gets an answer; second look within 60s reuses it. */
    pair_one(&b, &a);
    assert(gd_can_ask(a.can, tr_nearby_id(b.n)));
    assert(wait_ans(a.can, tr_nearby_id(b.n), &ans));
    assert(!ans.old);
    assert(strcmp(ans.app, GHOSTDESK_VERSION) == 0);
    int64_t first_at = ans.at_ms;
    assert(gd_can_ask(a.can, tr_nearby_id(b.n)));
    assert(gd_can_of(a.can, tr_nearby_id(b.n), &ans));
    assert(ans.at_ms == first_at);

    /* Host without can returns unavailable -> old = true. */
    pair_one(&a, &old_peer);
    pair_one(&old_peer, &a);
    assert(gd_can_ask(a.can, tr_nearby_id(old_peer.n)));
    assert(wait_ans(a.can, tr_nearby_id(old_peer.n), &ans));
    assert(ans.old && ans.control && ans.picture && ans.live);

    stop_side(&old_peer);
    stop_side(&b);
    stop_side(&a);
    printf("test_can: ok\n");
    return 0;
}
