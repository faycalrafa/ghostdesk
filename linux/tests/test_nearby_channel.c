#include "test_nearby_channel.h"

#include <arpa/inet.h>
#include <dirent.h>
#include <poll.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

/* Service channels between two instances, and with a peer that breaks the rules */

side_t SA, SB;
static tr_nearby_trust_t *g_ta, *g_tb;
atomic_int g_verdict;
static atomic_int g_judged;
static const char *g_reason = "off";
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER; /* channels call back side by side */

static tr_nearby_verdict_t judge(void *user, const tr_nearby_service_ask_t *ask, const char **reason, char **answer) {
    side_t *s = user;
    g_judged++;
    pthread_mutex_lock(&g_mu);
    s->ask = *ask;
    snprintf(s->args, sizeof(s->args), "%s", tr_jv_str(tr_jv_get(ask->args, "word"), ""));
    pthread_mutex_unlock(&g_mu);
    if (g_verdict == TR_NEARBY_TURN_AWAY) *reason = g_reason;
    *answer = strdup("{\"word\":\"welcome\"}");
    return (tr_nearby_verdict_t)atomic_load(&g_verdict);
}

static void on_open(void *user, tr_nearby_channel_t *c, const tr_nearby_service_ask_t *ask, const tr_jv_t *answer) {
    side_t *s = user;
    pthread_mutex_lock(&g_mu);
    s->ask = *ask;
    snprintf(s->answer, sizeof(s->answer), "%s", tr_jv_str(tr_jv_get(answer, "word"), ""));
    tr_nearby_channel_unref(atomic_exchange(&s->channel, tr_nearby_channel_ref(c))); /* the newest */
    s->opened++;
    pthread_mutex_unlock(&g_mu);
}

static void on_packet(void *user, tr_nearby_channel_t *c, uint8_t kind, const uint8_t *data, size_t len) {
    side_t *s = user;
    (void)c;
    while (atomic_load(&s->block)) usleep(1000);
    if (kind == TR_NEARBY_PACKET_JSON) {
        s->json++;
        return;
    }
    assert(kind == SEQ && len >= 4);
    uint32_t seq;
    memcpy(&seq, data, 4);
    if ((long)seq <= s->last) s->bad++;
    s->last = seq;
    s->got++;
}

static void on_close(void *user, tr_nearby_channel_t *c, const char *reason) {
    side_t *s = user;
    (void)c;
    pthread_mutex_lock(&g_mu);
    snprintf(s->reason, sizeof(s->reason), "%s", reason);
    s->closed++;
    pthread_mutex_unlock(&g_mu);
}

static void add_service(tr_nearby_t *n, const char *name, side_t *s) {
    tr_nearby_service_t service = {.name = name, .judge = judge, .on_open = on_open, .on_packet = on_packet,
                                   .on_close = on_close, .user = s};
    assert(tr_nearby_service_add(n, &service));
    assert(!tr_nearby_service_add(n, &service)); /* once */
}

static void reset(side_t *s) {
    tr_nearby_channel_unref(atomic_load(&s->channel));
    memset(s, 0, sizeof(*s));
    s->last = -1;
}

static atomic_int g_prompt_changes; /* one when a request starts to wait, one when it stops */
static void on_prompts(void *user) { (void)user, g_prompt_changes++; }

static tr_nearby_t *start_with(const char *key, tr_nearby_trust_t *trust, int answer_ms) {
    tr_nearby_config_t cfg = {.identity_path = in_root(key), .display_name = key, .transfer = g_transfer, .on_prompts = on_prompts,
                              .answer_timeout_ms = answer_ms, .trust = trust};
    tr_nearby_t *n = tr_nearby_start(&cfg);
    assert(n);
    return n;
}

static void pair(tr_nearby_trust_t *trust, tr_nearby_t *other) {
    tr_nearby_paired_t d = {.name = "Mine", .user = "Karim", .type = "desktop"};
    snprintf(d.id, sizeof(d.id), "%s", tr_nearby_id(other));
    assert(tr_nearby_trust_add(trust, &d));
}

void begin_channels(bool paired, int answer_ms) {
    const char *dirs[] = {in_root("ta"), in_root("tb")};
    for (int i = 0; i < 2; ++i) (void)mkdir(dirs[i], 0700);
    g_ta = tr_nearby_trust_open(dirs[0]);
    g_tb = tr_nearby_trust_open(dirs[1]);
    reset(&SA);
    reset(&SB);
    g_verdict = TR_NEARBY_LET_IN;
    A = start_with("ka", g_ta, 0);
    B = start_with("kb", g_tb, answer_ms);
    if (paired) {
        pair(g_ta, B);
        pair(g_tb, A);
    }
    add_service(A, "test", &SA);
    add_service(A, "only", &SA);
    add_service(B, "test", &SB);
    introduce(A, B);
}

void end_channels(void) {
    end(0);
    reset(&SA);
    reset(&SB);
    tr_nearby_trust_close(g_ta);
    tr_nearby_trust_close(g_tb);
    char cmd[256];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s' '%s'", in_root("ta"), in_root("tb"));
    assert(system(cmd) == 0);
}

void forgive(void) {
    pthread_mutex_lock(&B->mu);
    B->guard = (tr_nearby_guard_t){0};
    pthread_mutex_unlock(&B->mu);
}

static void open_to_b(const char *service) {
    char id[17];
    if (!tr_nearby_channel_open(A, tr_nearby_id(B), service, "{\"word\":\"hello\"}", &SA, id, g_err, sizeof(g_err))) {
        fprintf(stderr, "%s\n", g_err);
    }
    assert(id[0] && !g_err[0]);
}

static void opens(void) {
    int a = SA.opened, b = SB.opened;
    open_to_b("test");
    WAIT(SA.opened == a + 1 && SB.opened == b + 1);
}

void closes(side_t *s, int count, const char *reason) {
    WAIT(s->closed >= count);
    assert(s->closed == count);
    if (strcmp(s->reason, reason) != 0) {
        fprintf(stderr, "%s closed with %s, want %s\n", s == &SA ? "A" : "B", s->reason, reason);
        abort();
    }
}

static bool send_seq(side_t *s, uint32_t seq, size_t len, bool droppable) {
    static uint8_t data[TR_NEARBY_PACKET_MAX];
    memcpy(data, &seq, 4);
    return tr_nearby_channel_send(s->channel, SEQ, data, len, droppable);
}

static int threads(void) {
    int count = 0;
    DIR *d = opendir("/proc/self/task");
    struct dirent *e;
    while ((e = readdir(d))) count += e->d_name[0] != '.';
    closedir(d);
    return count;
}

/* ---- two instances ---- */

static void test_let_in(void) {
    begin_channels(false, 0);
    opens();
    assert(SB.ask.relation == TR_NEARBY_STRANGER && SA.ask.relation == TR_NEARBY_STRANGER);
    assert(strcmp(SB.ask.id, tr_nearby_id(A)) == 0 && strcmp(SB.ask.name, "ka") == 0 && strcmp(SB.args, "hello") == 0);
    assert(strcmp(SA.ask.id, tr_nearby_id(B)) == 0 && strcmp(SA.answer, "welcome") == 0 && strcmp(SB.answer, "welcome") == 0);
    assert(tr_nearby_channel_tag(SA.channel) == &SA && !tr_nearby_channel_incoming(SA.channel));
    assert(tr_nearby_channel_incoming(SB.channel) && strcmp(tr_nearby_channel_device(SB.channel), tr_nearby_id(A)) == 0);

    for (uint32_t i = 0; i < 5000; ++i) {
        assert(send_seq(&SA, i, 4 + i % 700, false) && send_seq(&SB, i, 4 + i % 900, false));
        WAIT((int)i - SB.got < 256 && (int)i - SA.got < 256);
    }
    WAIT(SA.got == 5000 && SB.got == 5000);
    assert(!SA.bad && !SB.bad);

    tr_jb_t jb;
    tr_jb_init(&jb, 64);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_str(&jb, "t", "note");
    tr_jb_obj_end(&jb);
    assert(tr_nearby_channel_json(SA.channel, &jb));
    WAIT(SB.json == 1);
    /* the limits of one packet */
    assert(send_seq(&SA, 5000, TR_NEARBY_PACKET_MAX - 1, false));
    assert(!send_seq(&SA, 5001, TR_NEARBY_PACKET_MAX, false));
    static const uint8_t big[TR_NEARBY_JSON_MAX + 1];
    assert(!tr_nearby_channel_send(SA.channel, TR_NEARBY_PACKET_JSON, big, sizeof(big), false));
    assert(!tr_nearby_channel_send(SA.channel, TR_NEARBY_PACKET_PING, NULL, 0, false));
    WAIT(SB.got == 5001);

    tr_nearby_channel_close(SA.channel, "done");
    closes(&SA, 1, "done");
    closes(&SB, 1, "done");
    assert(!send_seq(&SA, 6000, 4, false) && !send_seq(&SB, 6000, 4, false));
    end_channels();
}

static void test_turned_away(void) {
    begin_channels(false, 0);
    g_verdict = TR_NEARBY_TURN_AWAY;
    open_to_b("test");
    closes(&SA, 1, "off");
    assert(!SA.opened && !SB.opened && !SB.closed && g_judged > 0);
    open_to_b("only"); /* B does not have it */
    closes(&SA, 2, "unavailable");
    char id[17];
    assert(!tr_nearby_channel_open(A, tr_nearby_id(B), "none", NULL, NULL, id, g_err, sizeof(g_err)) && g_err[0]);
    assert(!tr_nearby_channel_open(A, tr_nearby_id(B), "test", "[1]", NULL, id, g_err, sizeof(g_err)) && g_err[0]);
    assert(!tr_nearby_channel_open(A, "0123456789abcdef0123456789abcdef", "test", NULL, NULL, id, g_err, sizeof(g_err)));
    tr_nearby_set_visible(B, false);
    WAIT(tr_nearby_port(B) == 0);
    end_channels();
}

tr_nearby_prompt_t prompted(size_t count) {
    tr_nearby_prompt_t p[TR_NEARBY_PROMPTS_MAX + 1] = {0};
    WAIT(tr_nearby_prompts(B, p, TR_NEARBY_PROMPTS_MAX + 1) == count);
    return p[count ? count - 1 : 0];
}

static void test_prompts(void) {
    begin_channels(false, 0);
    g_verdict = TR_NEARBY_ASK_OWNER;
    open_to_b("test");
    tr_nearby_prompt_t p = prompted(1);
    assert(strcmp(p.service, "test") == 0 && strcmp(p.peer_id, tr_nearby_id(A)) == 0 && strcmp(p.name, "ka") == 0);
    assert(strcmp(p.args, "{\"word\":\"hello\"}") == 0 && p.relation == TR_NEARBY_STRANGER && !SB.opened);
    g_verdict = TR_NEARBY_ASK_OWNER;
    assert(tr_nearby_prompt_answer(B, p.id, true) && !tr_nearby_prompt_answer(B, p.id, true));
    WAIT(SA.opened == 1 && SB.opened == 1); /* judged again: asking the owner counts as yes */
    tr_nearby_channel_close(SB.channel, NULL);
    closes(&SA, 1, "ended");
    closes(&SB, 1, "ended");

    open_to_b("test");
    p = prompted(1);
    assert(tr_nearby_prompt_answer(B, p.id, false));
    closes(&SA, 2, "declined");

    forgive(); /* switched off while the owner was asked */
    open_to_b("test");
    p = prompted(1);
    g_verdict = TR_NEARBY_TURN_AWAY;
    assert(tr_nearby_prompt_answer(B, p.id, true));
    closes(&SA, 3, "off");
    g_verdict = TR_NEARBY_ASK_OWNER;

    open_to_b("test"); /* one per stranger */
    (void)prompted(1);
    open_to_b("test");
    closes(&SA, 4, "busy");
    tr_nearby_channel_drop_device(A, tr_nearby_id(B)); /* given up before an answer */
    closes(&SA, 5, "unpaired");
    (void)prompted(0);

    forgive();
    open_to_b("test");
    (void)prompted(1);
    tr_nearby_channel_drop_device(B, tr_nearby_id(A)); /* dropped here while it waits */
    closes(&SA, 6, "unpaired");

    forgive(); /* removed while it waits */
    open_to_b("test");
    p = prompted(1);
    assert(tr_nearby_trust_block(g_tb, tr_nearby_id(A)) && tr_nearby_prompt_answer(B, p.id, true));
    closes(&SA, 7, "hidden");
    assert(tr_nearby_trust_allow(g_tb, tr_nearby_id(A)));
    forgive();

    for (int i = 0; i < 3; ++i) { /* refusals count as strikes */
        open_to_b("test");
        p = prompted(1);
        assert(tr_nearby_prompt_answer(B, p.id, false));
        closes(&SA, 8 + i, "declined");
    }
    open_to_b("test");
    closes(&SA, 11, "limit");
    assert(SB.opened == 1 && SB.closed == 1);
    end_channels();

    begin_channels(false, 200);
    g_verdict = TR_NEARBY_ASK_OWNER;
    open_to_b("test");
    closes(&SA, 1, "timeout");
    (void)prompted(0);
    assert(!SB.opened && !SB.closed);
    end_channels();

    begin_channels(true, 0); /* a paired device may have several waiting */
    g_verdict = TR_NEARBY_ASK_OWNER;
    for (int i = 0; i < 2; ++i) {
        open_to_b("test");
        p = prompted((size_t)i + 1);
    }
    assert(p.relation == TR_NEARBY_OWN && strcmp(p.name, "Mine") == 0 && strcmp(p.user, "Karim") == 0);
    end_channels(); /* stop while requests wait */
}

static void test_overflow(void) {
    begin_channels(false, 0);
    opens();
    SB.block = true;
    for (uint32_t i = 0; i < 2000; ++i) assert(send_seq(&SA, i, 16384, true));
    SB.block = false;
    WAIT(SB.last == 1999);
    assert(SB.got < 2000 && !SB.bad && !SA.closed && !SB.closed);

    SB.block = true;
    uint32_t i = 2000;
    while (send_seq(&SA, i, 16384, false)) assert(++i < 100000);
    closes(&SA, 1, "slow");
    SB.block = false;
    WAIT(SB.closed == 1);
    end_channels();
}

/* Whether the writer takes all that waits, soon. */
static bool drains(tr_nearby_channel_t *c) {
    for (int i = 0; i < 300; ++i) {
        if (!tr_nearby_channel_backlog(c)) return true;
        usleep(1000);
    }
    return false;
}

/* With a peer that does not read, only the newest droppable packets wait. */
static void test_droppable(void) {
    begin_channels(false, 0);
    opens();
    SB.block = true;
    uint32_t seq = 0;
    do assert(seq < 1000 && send_seq(&SA, seq++, 65536, false));
    while (drains(SA.channel));
    const size_t filler = tr_nearby_channel_backlog(SA.channel); /* the last one */
    assert(send_seq(&SA, seq++, 32, false));
    size_t want = 5 + 32;
    for (int i = 0; i < 200; ++i) { /* each of its own length, to tell them apart */
        assert(send_seq(&SA, seq++, 100 + (size_t)i, true));
        if (i >= 200 - TR_NEARBY_QUEUE_DROPPABLE) want += 5 + 100 + (size_t)i;
    }
    const size_t waits = tr_nearby_channel_backlog(SA.channel); /* a slow writer may have begun with the filler by now */
    assert(TR_NEARBY_QUEUE_DROPPABLE == 12 && (waits == want || waits == want + filler));
    SB.block = false;
    WAIT(SB.last == (long)seq - 1);
    assert(SB.got == (int)seq - 200 + TR_NEARBY_QUEUE_DROPPABLE && !SB.bad && !SA.closed);
    end_channels();
}

static void *close_b(void *arg) {
    tr_nearby_channel_close(arg, "theirs");
    return NULL;
}

static void test_close_both(void) {
    begin_channels(false, 0);
    for (int i = 0; i < 20; ++i) {
        opens();
        pthread_t other;
        assert(pthread_create(&other, NULL, close_b, SB.channel) == 0);
        tr_nearby_channel_close(SA.channel, "mine");
        assert(pthread_join(other, NULL) == 0);
        WAIT(SA.closed == i + 1 && SB.closed == i + 1);
        assert(!strcmp(SA.reason, "mine") || !strcmp(SA.reason, "theirs"));
        assert(!strcmp(SB.reason, "mine") || !strcmp(SB.reason, "theirs"));
        tr_nearby_channel_unref(atomic_exchange(&SA.channel, NULL));
        tr_nearby_channel_unref(atomic_exchange(&SB.channel, NULL));
    }
    assert(SA.closed == 20 && SB.closed == 20);
    end_channels();
}

/* Pings do not count against the quiet time of a service; anything else does. */
static void test_quiet(void) {
    begin_channels(false, 0);
    A->idle_ms = B->idle_ms = 450; /* a ping every 150 ms */
    tr_nearby_service_t hush = {.name = "hush", .judge = judge, .on_open = on_open, .on_packet = on_packet,
                                .on_close = on_close, .user = &SA, .quiet_ms = 200};
    assert(tr_nearby_service_add(A, &hush));
    hush.user = &SB;
    assert(tr_nearby_service_add(B, &hush));

    int64_t since = tr_nearby_now_ms();
    open_to_b("hush");
    closes(&SA, 1, "quiet");
    closes(&SB, 1, "quiet");
    assert(tr_nearby_now_ms() - since >= 200);

    open_to_b("hush");
    WAIT(SA.opened == 2 && SB.opened == 2);
    for (uint32_t i = 0; i < 10; ++i) {
        assert(send_seq(&SA, i, 4, false));
        usleep(100 * 1000);
    }
    assert(SA.closed == 1 && SB.closed == 1 && SB.got == 10);
    closes(&SA, 2, "quiet");
    closes(&SB, 2, "quiet");
    end_channels();
}

static void ends_within_a_second(int64_t since) {
    WAIT(SA.closed == 1 && SB.closed == 1);
    assert(tr_nearby_now_ms() - since < 1000);
}

static void test_revoked(void) {
    begin_channels(false, 0);
    opens();
    int64_t since = tr_nearby_now_ms();
    tr_nearby_channel_drop_device(B, tr_nearby_id(A));
    ends_within_a_second(since);
    closes(&SA, 1, "unpaired");
    closes(&SB, 1, "unpaired");
    end_channels();

    begin_channels(true, 0); /* no longer paired, without anybody calling drop_device */
    opens();
    assert(SB.ask.relation == TR_NEARBY_OWN && SA.ask.relation == TR_NEARBY_OWN);
    since = tr_nearby_now_ms();
    assert(tr_nearby_trust_remove(g_tb, tr_nearby_id(A)));
    ends_within_a_second(since);
    closes(&SB, 1, "unpaired");
    end_channels();

    begin_channels(false, 0);
    opens();
    since = tr_nearby_now_ms();
    tr_nearby_set_visible(B, false);
    ends_within_a_second(since);
    closes(&SB, 1, "hidden");
    end_channels();
}

static void test_stop(void) {
    int before = threads(), fds = count_fds();
    begin_channels(false, 0);
    opens();
    tr_nearby_channel_t *first = tr_nearby_channel_ref(SA.channel);
    opens();
    SB.block = false;
    tr_nearby_stop(B);
    B = NULL;
    WAIT(SA.closed == 2 && SB.closed == 2);
    tr_nearby_stop(A);
    A = NULL;
    /* kept beyond the end of everything */
    assert(!tr_nearby_channel_send(first, SEQ, "1234", 4, false));
    tr_nearby_channel_close(first, "late");
    tr_nearby_channel_unref(first);
    reset(&SA);
    reset(&SB);
    tr_nearby_trust_close(g_ta);
    tr_nearby_trust_close(g_tb);
    WAIT(threads() == before);
    assert(count_fds() == fds);
}

int main(void) {
    signal(SIGPIPE, SIG_IGN);
    snprintf(g_root, sizeof(g_root), "/tmp/tr-nearby-XXXXXX");
    assert(mkdtemp(g_root));
    snprintf(g_down, sizeof(g_down), "%s/down", g_root);
    assert(mkdir(g_down, 0700) == 0 && setenv("XDG_DOWNLOAD_DIR", g_down, 1) == 0);
    assert((g_transfer = tr_transfer_create()));
    test_let_in();
    int fds = count_fds();
    test_turned_away();
    test_prompts();
    assert(g_prompt_changes > 1 && g_prompt_changes % 2 == 0);
    test_prompts_full();
    test_overflow();
    test_droppable();
    test_close_both();
    test_quiet();
    test_revoked();
    test_bad_packets();
    test_limits_of_channels();
    test_stop();
    assert(count_fds() == fds);
    tr_transfer_destroy(g_transfer);
    char cmd[128];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", g_root);
    assert(system(cmd) == 0);
    puts("test_nearby_channel: ok");
    return 0;
}
