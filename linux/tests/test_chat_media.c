/* Files in the chat: small ones with their message, large ones offered and fetched. */
#pragma GCC diagnostic ignored "-Wunused-function" /* not every helper of the header is used */
#pragma GCC diagnostic ignored "-Wunused-variable"
#include "test_chat_sides.h"

#include "services/gd_chat_internal.h"
#include "services/gd_chat_media.h"

#include <dirent.h>
#include <openssl/evp.h>
#include <stdarg.h>
#include <utime.h>
#define SMALL_MAX (1u << 20)
static int post(side_t *s, const char *action, const char *fmt, ...) {
    char json[2048], err[128] = "";
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(json, sizeof(json), fmt, ap);
    va_end(ap);
    tr_jv_t *body = tr_json_parse(json, strlen(json));
    tr_jb_t out;
    tr_jb_init(&out, 16);
    int status = gd_services_action(s->services, "chat", action, body, &out, err, sizeof(err));
    tr_json_free(body);
    tr_jb_free(&out);
    return status;
}
static void fill_file(const char *path, size_t size, unsigned seed) {
    FILE *f = fopen(path, "w");
    assert(f);
    for (size_t i = 0; i < size; ++i) assert(fputc((int)((i * 31 + seed + (i >> 9)) & 0xff), f) != EOF);
    assert(fclose(f) == 0);
}
static void digest(const char *path, char out[65]) {
    static char buf[8u << 20]; /* larger than any file here */
    FILE *f = fopen(path, "r");
    assert(f);
    unsigned char raw[32];
    assert(EVP_Digest(buf, fread(buf, 1, sizeof(buf), f), raw, NULL, EVP_sha256(), NULL) == 1);
    for (int i = 0; i < 32; ++i) snprintf(out + 2 * i, 3, "%02x", raw[i]);
    fclose(f);
}
static bool there(const char *path) { return access(path, F_OK) == 0; }
/* The value of `key` of the message in the open thread whose file has this size, in it or in its
 * file; a yes is "true". "" without one. */
static void field(side_t *s, size_t size, const char *key, char out[128]) {
    tr_jv_t *root;
    const tr_jv_t *list = tr_jv_get(tr_jv_get(chat_state(s, &root), "open"), "messages");
    out[0] = '\0';
    for (size_t i = 0; i < tr_jv_len(list); ++i) {
        const tr_jv_t *m = tr_jv_at(list, i), *file = tr_jv_get(m, "file"), *v = tr_jv_get(m, key);
        if ((size_t)tr_jv_i64(tr_jv_get(file, "size"), 0) != size) continue;
        if (!v) v = tr_jv_get(file, key);
        snprintf(out, 128, "%s", tr_jv_bool(v, false) ? "true" : tr_jv_str(v, ""));
    }
    tr_json_free(root);
}
static bool is(side_t *s, size_t size, const char *key, const char *value) {
    char got[128];
    field(s, size, key, got);
    return strcmp(got, value) == 0;
}
static bool arrived_file(side_t *s, size_t size) {
    return is(s, size, "state", "delivered") || is(s, size, "state", "seen");
}
static void media_path(const side_t *s, const char *sha, char out[600]) {
    snprintf(out, 600, "%s/ghostdesk/chat/media/%s", s->config, sha);
}
/* Where this side saved the file of a message, or "". */
static bool saved(const side_t *s, const char *id, char out[600]) {
    char path[600], text[8192];
    snprintf(path, sizeof(path), "%s/ghostdesk/chat/saved.json", s->config);
    FILE *f = fopen(path, "r");
    size_t n = f ? fread(text, 1, sizeof(text), f) : 0;
    if (f) fclose(f);
    tr_jv_t *v = tr_json_parse(text, n);
    snprintf(out, 600, "%s", tr_jv_str(tr_jv_get(v, id), ""));
    tr_json_free(v);
    return out[0] != '\0';
}
static bool is_saved(const side_t *s, const char *id) {
    char path[600];
    return saved(s, id, path);
}
/* In Downloads itself, with the content of `like`. */
static void check_saved(const side_t *s, const char *id, const char *like) {
    char path[600], a[65], b[65];
    size_t n = strlen(g_down);
    assert(saved(s, id, path) && strncmp(path, g_down, n) == 0 && path[n] == '/' && !strchr(path + n + 1, '/'));
    digest(path, a), digest(like, b);
    assert(strcmp(a, b) == 0);
}
static void meet_both(void) { introduce(g_a.n, g_b.n), introduce(g_b.n, g_a.n); }
static void stop_two(void) { stop_side(&g_a), stop_side(&g_b); }
static void two_friends(const char *a, const char *b) {
    fresh(&g_a, a), fresh(&g_b, b);
    befriend(&g_a, &g_b), befriend(&g_b, &g_a);
    assert(act(&g_a, "open", g_b.id, NULL) == 200 && act(&g_b, "open", g_a.id, NULL) == 200);
}
static int send_file(const char *path) {
    return post(&g_a, "file", "{\"id\":\"%s\",\"path\":\"%s\",\"text\":\"look\",\"photo\":false}", g_b.id, path);
}
/* `save`, `fetch` or `fetch-stop` of a message on `g_b`. */
static int on_b(const char *action, const char *id) {
    return post(&g_b, action, "{\"id\":\"%s\",\"message\":\"%s\"}", g_a.id, id);
}
/* A small file is acknowledged once its bytes are on disk; the limit itself is still small. */
static void test_small(void) {
    two_friends("sa", "sb");
    char path[600], media[600], sha[65], got[65], id[128], copy[600];
    snprintf(path, sizeof(path), "%s", in_root("picture.png"));
    fill_file(path, SMALL_MAX, 1);
    digest(path, sha);
    assert(send_file(path) == 200 && is(&g_a, SMALL_MAX, "state", "waiting"));
    meet_both();
    WAIT(arrived_file(&g_a, SMALL_MAX));
    media_path(&g_b, sha, media);
    assert(there(media)); /* before the acknowledgement */
    digest(media, got);
    assert(strcmp(sha, got) == 0 && !is(&g_b, SMALL_MAX, "lost", "true"));
    assert(is(&g_b, SMALL_MAX, "mime", "image/png"));
    field(&g_b, SMALL_MAX, "id", id);
    assert(on_b("save", id) == 200);
    check_saved(&g_b, id, path);
    assert(on_b("fetch", id) == 404 && send_file("relative") == 400 && send_file(in_root("nothing")) == 400);
    assert(saved(&g_b, id, copy) && unlink(copy) == 0);
    stop_two();
}
static atomic_int g_wants;
static void (*g_packets)(void *, tr_nearby_channel_t *, uint8_t, const uint8_t *, size_t);
static void count_wants(void *user, tr_nearby_channel_t *ch, uint8_t kind, const uint8_t *data, size_t len) {
    if (kind == TR_NEARBY_PACKET_JSON && memmem(data, len, "\"want\"", 6)) atomic_fetch_add(&g_wants, 1);
    g_packets(user, ch, kind, data, len);
}
static tr_nearby_service_t *chat_service(side_t *s) {
    size_t i = 0;
    while (strcmp(s->n->services[i].name, "chat") != 0) assert(++i < s->n->service_count);
    return &s->n->services[i];
}
static void test_wrong_hash(void) {
    two_friends("ha", "hb");
    char path[600], media[600], sha[65];
    snprintf(path, sizeof(path), "%s", in_root("bent.bin"));
    fill_file(path, 200000, 2);
    digest(path, sha);
    assert(send_file(path) == 200);
    media_path(&g_a, sha, media);
    fill_file(media, 200000, 3); /* the same size, other bytes */
    tr_nearby_service_t *s = chat_service(&g_a);
    g_packets = s->on_packet, s->on_packet = count_wants;
    meet_both();
    WAIT(arrived_file(&g_a, 200000));
    assert(atomic_load(&g_wants) == 2 && is(&g_b, 200000, "lost", "true"));
    media_path(&g_b, "", media);
    DIR *d = opendir(media);
    for (struct dirent *e; d && (e = readdir(d));) assert(e->d_name[0] == '.'); /* nothing is left */
    if (d) closedir(d);
    stop_two();
}
/* Why the channel that refused() opened was closed; its tag is the flag. */
static atomic_int g_turned, g_cut_closed;
static atomic_bool g_did_cut, g_strip_from_next, g_retry_has_from;
static atomic_uint_fast64_t g_cut_bytes, g_cut_limit;
static atomic_int_fast64_t g_retry_from;
static _Atomic(tr_nearby_channel_t *) g_cut_ch;
static char g_reason[17], g_watch_id[128];
static void (*g_close)(void *, tr_nearby_channel_t *, const char *);
static void (*g_open)(void *, tr_nearby_channel_t *, const tr_nearby_service_ask_t *, const tr_jv_t *);
static void note_close(void *user, tr_nearby_channel_t *ch, const char *reason) {
    bool ours = tr_nearby_channel_tag(ch) == &g_turned;
    bool cut = ch == atomic_load(&g_cut_ch);
    g_close(user, ch, reason);
    if (cut) atomic_store(&g_cut_closed, 1);
    if (!ours) return;
    snprintf(g_reason, sizeof(g_reason), "%s", reason);
    atomic_store(&g_turned, 1);
}
static void cut_packet(void *user, tr_nearby_channel_t *ch, uint8_t kind, const uint8_t *data, size_t len) {
    bool watch = !atomic_load(&g_did_cut) && tr_nearby_channel_tag(ch) && kind == 0x70;
    bool on_cut = ch == atomic_load(&g_cut_ch) && kind == 0x70;
    g_packets(user, ch, kind, data, len);
    if (!watch && !on_cut) return;
    uint64_t got = atomic_fetch_add(&g_cut_bytes, len) + len;
    if (watch && got >= atomic_load(&g_cut_limit)) {
        atomic_store(&g_cut_ch, ch);
        atomic_store(&g_did_cut, true);
        tr_nearby_channel_close(ch, "connection");
    }
}
static void watch_open(void *user, tr_nearby_channel_t *ch, const tr_nearby_service_ask_t *ask,
                       const tr_jv_t *answer_args) {
    const char *fetch = tr_nearby_channel_incoming(ch) ? tr_jv_str(tr_jv_get(ask->args, "fetch"), "") : "";
    if (fetch[0] && strcmp(fetch, g_watch_id) == 0 && atomic_load(&g_did_cut)) {
        const tr_jv_t *fv = tr_jv_get(ask->args, "from");
        atomic_store(&g_retry_has_from, fv != NULL);
        atomic_store(&g_retry_from, fv ? tr_jv_i64(fv, -1) : -1);
        if (atomic_load(&g_strip_from_next)) {
            atomic_store(&g_strip_from_next, false);
            tr_card_t card;
            bool ok = tr_card_parse(tr_jv_get(ask->args, "person"), &card);
            assert(ok);
            tr_jb_t jb;
            tr_jb_init(&jb, 1024);
            tr_jb_obj_begin(&jb);
            tr_jb_kv_int(&jb, "v", 2);
            tr_jb_key(&jb, "person");
            tr_card_json(&jb, &card);
            tr_jb_kv_str(&jb, "fetch", fetch);
            tr_jb_obj_end(&jb);
            char *json = tr_jb_take(&jb, NULL);
            tr_jv_t *stripped = tr_json_parse(json, strlen(json));
            free(json);
            tr_nearby_service_ask_t copy = *ask;
            copy.args = stripped;
            g_open(user, ch, &copy, answer_args);
            tr_json_free(stripped);
            return;
        }
    }
    g_open(user, ch, ask, answer_args);
}
/* Before any channel of this side exists. */
static void listen_closes(side_t *s) {
    tr_nearby_service_t *service = chat_service(s);
    g_close = service->on_close, service->on_close = note_close; /* the same function on every side */
}
/* Asks `g_a` for a large file the way `s` would: true when it is turned away as `missing`. */
static bool refused(side_t *s, const char *message_id) {
    tr_card_t card;
    tr_person_card(s->person, &card);
    tr_jb_t jb;
    tr_jb_init(&jb, 1024);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_int(&jb, "v", 2);
    tr_jb_key(&jb, "person");
    tr_card_json(&jb, &card);
    tr_jb_kv_str(&jb, "fetch", message_id);
    tr_jb_obj_end(&jb);
    char *args = tr_jb_take(&jb, NULL), channel[17], err[320];
    introduce(s->n, g_a.n);
    atomic_store(&g_turned, 0);
    assert(tr_nearby_channel_open(s->n, g_a.id, "chat", args, &g_turned, channel, err, sizeof(err)));
    free(args);
    WAIT(atomic_load(&g_turned));
    return strcmp(g_reason, "missing") == 0;
}
/* One byte over the limit is an offer; only its reader may fetch it, and only as it was. */
static void test_large(void) {
    two_friends("la", "lb");
    fresh(&g_e, "le");
    listen_closes(&g_b), listen_closes(&g_e);
    const size_t over = SMALL_MAX + 1, big = 8u << 20, old_sz = SMALL_MAX + 101;
    char one[600], two[600], three[600], sha[65], media[600], id[128], other[128], old_id[128];
    snprintf(one, sizeof(one), "%s", in_root("over.bin"));
    snprintf(two, sizeof(two), "%s", in_root("big.bin"));
    snprintf(three, sizeof(three), "%s", in_root("old.bin"));
    fill_file(one, over, 4), fill_file(two, big, 5), fill_file(three, old_sz, 6);
    assert(send_file(one) == 200 && send_file(two) == 200 && send_file(three) == 200);
    meet_both();
    WAIT(is(&g_b, over, "state", "read") && is(&g_b, big, "state", "read") && is(&g_b, old_sz, "state", "read"));
    assert(is(&g_b, over, "holder", g_a.id) && is(&g_b, over, "sha", ""));
    digest(one, sha);
    media_path(&g_b, sha, media);
    assert(!there(media));
    field(&g_b, big, "id", id), field(&g_b, over, "id", other), field(&g_b, old_sz, "id", old_id);
    assert(refused(&g_e, id));   /* a stranger */
    assert(refused(&g_b, PEER)); /* an unknown message */
    tr_nearby_service_t *sa = chat_service(&g_a), *sb = chat_service(&g_b);
    g_open = sa->on_open, sa->on_open = watch_open;
    g_packets = sb->on_packet, sb->on_packet = cut_packet;
    snprintf(g_watch_id, sizeof(g_watch_id), "%s", id);
    atomic_store(&g_did_cut, false), atomic_store(&g_cut_closed, 0), atomic_store(&g_cut_ch, NULL);
    atomic_store(&g_cut_bytes, 0), atomic_store(&g_cut_limit, 3u << 20);
    atomic_store(&g_retry_has_from, false), atomic_store(&g_retry_from, -1);
    assert(on_b("fetch", id) == 200);
    WAIT(atomic_load(&g_cut_closed));
    gd_services_changed(atomic_load(&g_b.services));
    WAIT(is_saved(&g_b, id));
    uint64_t cut_at = atomic_load(&g_cut_bytes);
    assert(atomic_load(&g_retry_has_from) && cut_at >= (3u << 20) && (uint64_t)atomic_load(&g_retry_from) == cut_at);
    check_saved(&g_b, id, two);
    /* An answer without `from` starts again at 0 and produces the same file. */
    snprintf(g_watch_id, sizeof(g_watch_id), "%s", old_id);
    atomic_store(&g_did_cut, false), atomic_store(&g_cut_closed, 0), atomic_store(&g_cut_ch, NULL);
    atomic_store(&g_cut_bytes, 0), atomic_store(&g_cut_limit, 200u << 10);
    atomic_store(&g_strip_from_next, true);
    assert(on_b("fetch", old_id) == 200);
    WAIT(atomic_load(&g_cut_closed));
    gd_services_changed(atomic_load(&g_b.services));
    WAIT(is_saved(&g_b, old_id));
    check_saved(&g_b, old_id, three);
    struct utimbuf old = {.actime = 1000, .modtime = 1000}; /* the same bytes, another time */
    assert(utime(one, &old) == 0 && refused(&g_b, other));
    fill_file(two, big + 1, 5); /* another size */
    assert(refused(&g_b, id) && on_b("fetch", other) == 200);
    usleep(1500 * 1000);
    assert(!is_saved(&g_b, other) && on_b("fetch-stop", other) == 200);
    stop_side(&g_e), stop_two();
}
/* A holder that refuses five times is asked at 2, 4, 8, 16, 32 s, not at a device change. */
static atomic_int_fast64_t g_fake_now;
static atomic_int g_refuse_asks, g_refuse_closed;
static char g_refuse_id[128];
static void (*g_refuse_orig_open)(void *, tr_nearby_channel_t *, const tr_nearby_service_ask_t *, const tr_jv_t *);
static void (*g_refuse_orig_close)(void *, tr_nearby_channel_t *, const char *);
static int64_t fake_clock(void) { return atomic_load(&g_fake_now); }
static void refuse_open(void *user, tr_nearby_channel_t *ch, const tr_nearby_service_ask_t *ask,
                        const tr_jv_t *answer_args) {
    const char *fetch = tr_nearby_channel_incoming(ch) ? tr_jv_str(tr_jv_get(ask->args, "fetch"), "") : "";
    if (fetch[0] && strcmp(fetch, g_refuse_id) == 0) {
        int n = atomic_fetch_add(&g_refuse_asks, 1);
        if (n < 5) {
            tr_nearby_channel_close(ch, "busy");
            return;
        }
    }
    g_refuse_orig_open(user, ch, ask, answer_args);
}
static void refuse_close(void *user, tr_nearby_channel_t *ch, const char *reason) {
    bool ours = !tr_nearby_channel_incoming(ch) && tr_nearby_channel_tag(ch) != NULL;
    g_refuse_orig_close(user, ch, reason);
    if (ours) atomic_fetch_add(&g_refuse_closed, 1);
}
static void test_retries(void) {
    two_friends("ra", "rb");
    char path[600], id[128];
    snprintf(path, sizeof(path), "%s", in_root("retry.bin"));
    fill_file(path, SMALL_MAX + 1, 10);
    assert(send_file(path) == 200);
    meet_both();
    WAIT(is(&g_b, SMALL_MAX + 1, "state", "read"));
    field(&g_b, SMALL_MAX + 1, "id", id);
    snprintf(g_refuse_id, sizeof(g_refuse_id), "%s", id);
    tr_nearby_service_t *sa = chat_service(&g_a), *sb = chat_service(&g_b);
    g_refuse_orig_open = sa->on_open, sa->on_open = refuse_open;
    g_refuse_orig_close = sb->on_close, sb->on_close = refuse_close;
    atomic_store(&g_refuse_asks, 0), atomic_store(&g_refuse_closed, 0);
    int64_t t = 100000;
    atomic_store(&g_fake_now, t);
    gd_chat_fetch_test_clock(fake_clock);
    assert(on_b("fetch", id) == 200);
    WAIT(atomic_load(&g_refuse_asks) == 1 && atomic_load(&g_refuse_closed) == 1);
    static const int64_t waits[] = {2000, 4000, 8000, 16000, 32000};
    for (size_t i = 0; i < 5; ++i) {
        t += waits[i];
        atomic_store(&g_fake_now, t - 1);
        gd_services_changed(atomic_load(&g_b.services));
        usleep(120 * 1000);
        assert(atomic_load(&g_refuse_asks) == (int)i + 1);
        atomic_store(&g_fake_now, t);
        gd_services_changed(atomic_load(&g_b.services));
        if (i < 4) WAIT(atomic_load(&g_refuse_asks) == (int)i + 2 && atomic_load(&g_refuse_closed) == (int)i + 2);
        else WAIT(atomic_load(&g_refuse_asks) == 6 && is_saved(&g_b, id));
    }
    check_saved(&g_b, id, path);
    gd_chat_fetch_test_clock(NULL);
    stop_two();
}
/* "state by" of the one download at `s`, and its bytes; "" without one. */
static uint64_t download(side_t *s, const char *list, char out[32]) {
    tr_jv_t *root;
    const tr_jv_t *f = tr_jv_at(tr_jv_get(chat_state(s, &root), list), 0);
    const uint64_t done = (uint64_t)tr_jv_i64(tr_jv_get(f, "done"), 0);
    snprintf(out, 32, "%s%s%s", tr_jv_str(tr_jv_get(f, "state"), ""), f ? " " : "", tr_jv_str(tr_jv_get(f, "by"), ""));
    tr_json_free(root);
    return done;
}
static bool shows(side_t *s, const char *list, const char *want) {
    char got[32];
    (void)download(s, list, got);
    return strcmp(got, want) == 0;
}
static size_t parts(void) {
    DIR *d = opendir(g_down); size_t n = 0;
    for (struct dirent *e; d && (e = readdir(d));) n += strncmp(e->d_name, ".ghostdesk.part.", 16) == 0;
    if (d) closedir(d);
    return n;
}
/* R27: paused at either end, and stopped with its program, a download goes on from the bytes it has. */
static void test_goes_on(void) {
    two_friends("ga", "gb");
    char path[600], id[128], now[32];
    snprintf(path, sizeof(path), "%s", in_root("goes.bin"));
    const size_t size = 200u << 20;
    fill_file(path, SMALL_MAX + 5, 3);
    assert(truncate(path, (off_t)size) == 0 && send_file(path) == 200);
    meet_both();
    WAIT(is(&g_b, size, "state", "read"));
    field(&g_b, size, "id", id);
    assert(on_b("fetch", id) == 200);
    WAIT(download(&g_b, "fetches", now) > (4u << 20));
    assert(on_b("fetch-pause", id) == 200 && shows(&g_b, "fetches", "paused me"));
    WAIT(shows(&g_a, "sends", "paused them"));
    const uint64_t kept = download(&g_b, "fetches", now);
    assert(kept < size && parts() == 1);
    stop_side(&g_b); /* paused by its owner, it stays so after a restart */
    assert(parts() == 1);
    start_side(&g_b);
    assert(act(&g_b, "open", g_a.id, NULL) == 200);
    meet_both();
    usleep(1500 * 1000);
    assert(shows(&g_b, "fetches", "paused me") && download(&g_b, "fetches", now) >= kept);
    assert(on_b("fetch-go", id) == 200);
    WAIT(download(&g_b, "fetches", now) > kept + (4u << 20));
    assert(post(&g_a, "send-pause", "{\"id\":\"%s\",\"message\":\"%s\"}", g_b.id, id) == 200);
    WAIT(shows(&g_b, "fetches", "paused them") && shows(&g_a, "sends", "paused me"));
    assert(on_b("fetch-go", id) == 200); /* asked again, the holder still says no */
    usleep(300 * 1000); WAIT(shows(&g_b, "fetches", "paused them"));
    assert(post(&g_a, "send-go", "{\"id\":\"%s\",\"message\":\"%s\"}", g_b.id, id) == 200);
    assert(on_b("fetch-go", id) == 200);
    WAIT(download(&g_b, "fetches", now) > kept + (8u << 20));
    stop_side(&g_b); /* in the middle, not paused: it goes on by itself */
    start_side(&g_b);
    assert(act(&g_b, "open", g_a.id, NULL) == 200);
    assert(download(&g_b, "fetches", now) > kept);
    meet_both();
    WAIT(is_saved(&g_b, id));
    char saved_at[600], cmd[1400];
    assert(saved(&g_b, id, saved_at));
    snprintf(cmd, sizeof(cmd), "cmp -s '%s' '%s'", path, saved_at);
    assert(system(cmd) == 0 && parts() == 0 && unlink(saved_at) == 0);
    stop_two();
}
/* A name from the other side is text: it is stored as sent and saved inside Downloads only. */
static void test_name(void) {
    two_friends("na", "nb");
    char path[600], log[600], id[128], outside[600], line[4096];
    snprintf(path, sizeof(path), "%s", in_root("plain.bin"));
    fill_file(path, 1000, 6);
    assert(send_file(path) == 200);
    stop_side(&g_a);
    snprintf(log, sizeof(log), "%s/ghostdesk/chat/%s.jsonl", g_a.config, g_b.who); /* a friend's card names the person */
    FILE *f = fopen(log, "r");
    assert(f && fgets(line, sizeof(line), f) && fclose(f) == 0);
    char *name = strstr(line, "plain.bin");
    assert(name && (f = fopen(log, "w")));
    fprintf(f, "%.*s../../x%s", (int)(name - line), line, name + strlen("plain.bin"));
    assert(fclose(f) == 0);
    start_side(&g_a);
    assert(act(&g_a, "open", g_b.id, NULL) == 200);
    meet_both();
    WAIT(is(&g_b, 1000, "state", "read"));
    assert(is(&g_b, 1000, "name", "../../x"));
    field(&g_b, 1000, "id", id);
    assert(on_b("save", id) == 200);
    check_saved(&g_b, id, path);
    snprintf(outside, sizeof(outside), "%s/x", g_root);
    assert(!there(outside) && !there("/tmp/x"));
    stop_two();
}
static bool keep_first(const char *sha, void *user) { return strcmp(sha, user) == 0; }
/* The folder: nothing but a right file gets a name, and a trim keeps what waits. */
static void test_folder(void) {
    char dir[600], path[600], a[65], b[65], sha[65];
    uint64_t size = 0;
    snprintf(dir, sizeof(dir), "%s", in_root("media"));
    snprintf(path, sizeof(path), "%s", in_root("f1"));
    fill_file(path, 1000, 7);
    assert(gd_media_add(dir, path, a, &size) && size == 1000);
    fill_file(path, 1000, 8);
    assert(gd_media_add(dir, path, b, &size) && strcmp(a, b) != 0);
    fill_file(path, SMALL_MAX + 1, 9);
    assert(!gd_media_add(dir, path, sha, &size));
    assert(!gd_media_begin(dir, "../x", 1) && !gd_media_begin(dir, a, SMALL_MAX + 1));
    memset(sha, '0', 64), sha[64] = '\0';
    gd_media_t *m = gd_media_begin(dir, sha, 4), *n = gd_media_begin(dir, sha, 4);
    assert(m && n && !gd_media_write(m, "12345", 5) && !gd_media_finish(m));
    assert(gd_media_write(n, "1234", 4) && !gd_media_finish(n) && gd_media_open(dir, sha) < 0);
    gd_media_trim(dir, 0, keep_first, a); /* the older one waits */
    int fd = gd_media_open(dir, a);
    assert(fd >= 0 && gd_media_open(dir, b) < 0);
    close(fd);
}
int main(void) {
    signal(SIGPIPE, SIG_IGN);
    snprintf(g_root, sizeof(g_root), "/tmp/tr-media-XXXXXX");
    assert(mkdtemp(g_root) && snprintf(g_down, sizeof(g_down), "%s/down", g_root) > 0);
    assert(mkdir(g_down, 0700) == 0 && setenv("XDG_DOWNLOAD_DIR", g_down, 1) == 0);
    /* No notification of this test may reach the desktop. */
    FILE *f = fopen(in_root("notify-send"), "w");
    assert(f && fputs("#!/bin/sh\nexit 0\n", f) >= 0 && fclose(f) == 0);
    char path[4096];
    snprintf(path, sizeof(path), "%s:%s", g_root, getenv("PATH"));
    assert(chmod(in_root("notify-send"), 0700) == 0 && setenv("PATH", path, 1) == 0);
    assert((g_transfer = tr_transfer_create()));
    test_folder();
    test_small();
    test_wrong_hash();
    test_large();
    test_retries();
    test_goes_on();
    test_name();
    tr_transfer_destroy(g_transfer);
    char cmd[128];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", g_root);
    assert(system(cmd) == 0);
    puts("test_chat_media: ok");
    return 0;
}
