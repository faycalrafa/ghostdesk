/* `Send files` that pauses and goes on (R27), between two whole engines on loopback. */
#include "test_nearby_util.h"

#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#define BIG (48u << 20)

typedef struct {
    const char *name;
    char dir[128];
    tr_nearby_t *n;
    tr_nearby_trust_t *trust;
} side_t;

static side_t g_a = {.name = "ra"}, g_b = {.name = "rb"};
static bool g_new = true; /* the other device can go on */

static bool can(void *user, const char *id) { return (void)user, (void)id, g_new; }

static void up(side_t *s) {
    char key[200];
    snprintf(s->dir, sizeof(s->dir), "%s", in_root(s->name));
    (void)mkdir(s->dir, 0700);
    snprintf(key, sizeof(key), "%s/key", s->dir);
    assert((s->trust = tr_nearby_trust_open(s->dir)));
    tr_nearby_config_t cfg = {.identity_path = key, .display_name = s->name, .transfer = g_transfer, .trust = s->trust};
    assert((s->n = tr_nearby_start(&cfg)));
    tr_nearby_set_resume_hook(s->n, can, NULL);
}

static void down(side_t *s) { tr_nearby_stop(s->n), tr_nearby_trust_close(s->trust); }

static void pair(side_t *s, const side_t *o) {
    tr_nearby_paired_t d = {.user = "Lea", .type = "desktop"};
    snprintf(d.name, sizeof(d.name), "%s", o->name);
    snprintf(d.id, sizeof(d.id), "%s", tr_nearby_id(o->n));
    assert(tr_nearby_trust_add(s->trust, &d));
}

static tr_nearby_transfer_t newest(const side_t *s) {
    tr_nearby_transfer_t t = {0};
    (void)tr_nearby_transfers(s->n, &t, 1);
    return t;
}

/* Sends three files and waits until the second one is under way at `g_b`. */
static void half(const char *const paths[3], char id[17]) {
    char err[320];
    assert(tr_nearby_send(g_a.n, tr_nearby_id(g_b.n), paths, 3, id, err, sizeof(err)));
    WAIT(newest(&g_b).state == TR_NEARBY_ACTIVE && newest(&g_b).done > BIG + (1u << 20));
}

static void whole(const char *const paths[3]) {
    WAIT(newest(&g_a).state == TR_NEARBY_DONE && newest(&g_b).state == TR_NEARBY_DONE);
    static const char *const names[] = {"one.bin", "two.bin", "three.bin"};
    for (int i = 0; i < 3; ++i) {
        char cmd[600];
        snprintf(cmd, sizeof(cmd), "cmp -s '%s' '%s/%s'", paths[i], g_down, names[i]);
        assert(system(cmd) == 0);
    }
    assert(clean_downloads() == 3); /* and no part is left */
}

int main(void) {
    own_network();
    signal(SIGPIPE, SIG_IGN);
    snprintf(g_root, sizeof(g_root), "/tmp/tr-resume-XXXXXX");
    assert(mkdtemp(g_root) && snprintf(g_down, sizeof(g_down), "%s/down", g_root) > 0);
    assert(mkdir(g_down, 0700) == 0 && setenv("XDG_DOWNLOAD_DIR", g_down, 1) == 0);
    assert((g_transfer = tr_transfer_create()));
    char one[200], two[200], three[200], id[17], in[17], err[320];
    snprintf(one, sizeof(one), "%s", make_file("one.bin", BIG));
    snprintf(two, sizeof(two), "%s", make_file("two.bin", BIG));
    snprintf(three, sizeof(three), "%s", make_file("three.bin", 1000));
    const char *paths[3] = {one, two, three};
    up(&g_a), up(&g_b);
    pair(&g_a, &g_b), pair(&g_b, &g_a);
    introduce(g_a.n, g_b.n);

    /* The connection is lost in the second file: it goes on there, as the same transfer. */
    half(paths, id);
    snprintf(in, sizeof(in), "%s", newest(&g_b).id);
    assert(tr_nearby_transfer_stop(g_b.n, in, true));
    WAIT(newest(&g_b).state == TR_NEARBY_PAUSED && newest(&g_a).state == TR_NEARBY_PAUSED);
    uint64_t kept = newest(&g_b).done;
    assert(kept > BIG && !newest(&g_a).by[0]);
    WAIT(newest(&g_b).state == TR_NEARBY_ACTIVE || newest(&g_b).state == TR_NEARBY_DONE);
    assert(newest(&g_b).done >= kept && !strcmp(newest(&g_b).id, in) && !strcmp(newest(&g_a).id, id));
    whole(paths);

    /* The receiver is stopped and started; then the sender is. */
    half(paths, id);
    kept = newest(&g_b).done;
    down(&g_b);
    WAIT(newest(&g_a).state == TR_NEARBY_PAUSED);
    up(&g_b);
    assert(newest(&g_b).state == TR_NEARBY_PAUSED && newest(&g_b).done >= kept); /* it is in the list again */
    introduce(g_a.n, g_b.n);
    WAIT(newest(&g_b).state == TR_NEARBY_ACTIVE);
    down(&g_a);
    WAIT(newest(&g_b).state == TR_NEARBY_PAUSED);
    up(&g_a);
    introduce(g_a.n, g_b.n);
    whole(paths);

    /* Paused by the sender, then by the receiver: nothing moves until the same side goes on. */
    half(paths, id);
    assert(tr_nearby_pause(g_a.n, id));
    WAIT(newest(&g_a).state == TR_NEARBY_PAUSED && newest(&g_b).state == TR_NEARBY_PAUSED);
    kept = newest(&g_b).done;
    usleep(2500 * 1000);
    assert(newest(&g_b).done == kept && !strcmp(newest(&g_a).by, "me") && !newest(&g_b).by[0]);
    assert(tr_nearby_resume(g_a.n, id));
    WAIT(newest(&g_b).done > kept);
    snprintf(in, sizeof(in), "%s", newest(&g_b).id);
    if (tr_nearby_pause(g_b.n, in)) { /* it may be over already on a fast computer */
        WAIT(newest(&g_a).state == TR_NEARBY_PAUSED && newest(&g_b).state == TR_NEARBY_PAUSED);
        assert(!strcmp(newest(&g_a).by, "them") && !strcmp(newest(&g_b).by, "me"));
        assert(tr_nearby_resume(g_a.n, id)); /* asks at once, and hears that it is still paused */
        WAIT(newest(&g_a).state == TR_NEARBY_PAUSED && !strcmp(newest(&g_a).by, "them"));
        assert(tr_nearby_resume(g_b.n, in) && tr_nearby_resume(g_a.n, id));
    }
    whole(paths);

    /* A file that changed ends it, and its part goes with a cancel. */
    half(paths, id);
    assert(tr_nearby_pause(g_a.n, id));
    WAIT(newest(&g_b).state == TR_NEARBY_PAUSED);
    (void)make_file("two.bin", BIG); /* the same bytes at another time */
    assert(tr_nearby_resume(g_a.n, id));
    WAIT(newest(&g_a).state == TR_NEARBY_FAILED && !strcmp(newest(&g_a).reason, "changed"));
    snprintf(in, sizeof(in), "%s", newest(&g_b).id);
    WAIT(newest(&g_b).state == TR_NEARBY_PAUSED);
    assert(tr_nearby_cancel(g_b.n, in) && newest(&g_b).state == TR_NEARBY_CANCELLED && clean_downloads() == 1);
    /* Again: a new transfer of the same files. */
    assert(tr_nearby_send_again(g_a.n, id, in, err, sizeof(err)) && strcmp(in, id) != 0);
    whole(paths);

    /* The receiver cancels: the sender does not come again. */
    half(paths, id);
    assert(tr_nearby_cancel(g_b.n, newest(&g_b).id));
    /* It asks once more, and hears that. */
    WAIT(newest(&g_a).state == TR_NEARBY_REFUSED && !strcmp(newest(&g_a).reason, "declined"));
    assert(newest(&g_b).state == TR_NEARBY_CANCELLED);
    assert(clean_downloads() == 1 && !tr_nearby_resume(g_a.n, id));

    /* An older device: no `tid`, no part, and a cut is the end. */
    g_new = false;
    half(paths, id);
    assert(!newest(&g_b).tid[0] && !tr_nearby_pause(g_b.n, newest(&g_b).id));
    assert(tr_nearby_transfer_stop(g_b.n, newest(&g_b).id, true));
    WAIT(newest(&g_a).state == TR_NEARBY_CANCELLED && newest(&g_b).state == TR_NEARBY_CANCELLED);
    assert(clean_downloads() == 1);

    down(&g_a), down(&g_b);
    tr_transfer_destroy(g_transfer);
    char cmd[128];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", g_root);
    assert(system(cmd) == 0);
    puts("test_nearby_resume: ok");
    return 0;
}
