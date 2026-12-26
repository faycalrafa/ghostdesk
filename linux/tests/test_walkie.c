/* Three peers on loopback talking. The sound streams are faked here: no microphone is opened and
 * nothing is played. */

#include "test_nearby_util.h"

#include "services/gd_audio_io.h"
#include "services/gd_services.h"
#include "services/gd_voice.h"

#include <math.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#define LOUD 20000 /* of the spoken tone; the signal tones stay under a third of it */

/* ---- the fake sound ---- */

struct gd_audio {
    gd_audio_config_t cfg;
    bool used, heard;
};

static struct gd_audio g_audio[32];
static pthread_mutex_t g_audio_mu = PTHREAD_MUTEX_INITIALIZER;

gd_audio_t *gd_audio_open(const gd_audio_config_t *cfg) {
    assert(cfg->rate == 16000 && cfg->channels == 1);
    assert(cfg->kind == GD_AUDIO_PLAY || cfg->kind == GD_AUDIO_RECORD);
    pthread_mutex_lock(&g_audio_mu);
    size_t i = 0;
    while (g_audio[i].used) assert(++i < 32);
    g_audio[i] = (struct gd_audio){.cfg = *cfg, .used = true};
    pthread_mutex_unlock(&g_audio_mu);
    return &g_audio[i];
}

void gd_audio_write(gd_audio_t *a, const int16_t *samples, size_t frames) {
    int peak = 0; /* Opus does not give back the same samples */
    for (size_t i = 0; i < frames; ++i) peak = samples[i] > peak ? samples[i] : peak;
    pthread_mutex_lock(&g_audio_mu);
    if (peak > LOUD / 2) a->heard = true;
    pthread_mutex_unlock(&g_audio_mu);
}

int gd_audio_level(const gd_audio_t *a) { return a ? 3 : 0; }

void gd_audio_close(gd_audio_t *a) {
    if (!a) return;
    pthread_mutex_lock(&g_audio_mu);
    a->used = false;
    pthread_mutex_unlock(&g_audio_mu);
}

static size_t streams(gd_audio_kind_t kind, bool heard) {
    size_t n = 0;
    pthread_mutex_lock(&g_audio_mu);
    for (size_t i = 0; i < 32; ++i) n += g_audio[i].used && g_audio[i].cfg.kind == kind && (!heard || g_audio[i].heard);
    pthread_mutex_unlock(&g_audio_mu);
    return n;
}

static size_t mics(void) { return streams(GD_AUDIO_RECORD, false); }

static void forget_heard(void) {
    pthread_mutex_lock(&g_audio_mu);
    for (size_t i = 0; i < 32; ++i) g_audio[i].heard = false;
    pthread_mutex_unlock(&g_audio_mu);
}

/* Every open microphone hears the same voice for this long. */
static void speak(int ms) {
    int16_t block[320];
    for (size_t i = 0; i < 320; ++i) block[i] = (int16_t)(LOUD * sin(2 * 3.14159265358979 * 440 * (double)i / 16000));
    for (int t = 0; t < ms; t += 20) {
        pthread_mutex_lock(&g_audio_mu);
        for (size_t i = 0; i < 32; ++i) {
            if (g_audio[i].used && g_audio[i].cfg.kind == GD_AUDIO_RECORD) {
                g_audio[i].cfg.on_samples(g_audio[i].cfg.user, block, 320);
            }
        }
        pthread_mutex_unlock(&g_audio_mu);
        usleep(20 * 1000);
    }
}

/* ---- the peers ---- */

typedef struct {
    const char *name;
    char config[256];
    tr_nearby_t *n;
    tr_nearby_trust_t *trust;
    _Atomic(gd_services_t *) services;
} side_t;

static side_t g_a = {.name = "wa"}, g_b = {.name = "wb"}, g_c = {.name = "wc"};

static void on_devices(void *user) {
    side_t *s = user;
    gd_services_changed(atomic_load(&s->services));
}

static void start_side(side_t *s) {
    snprintf(s->config, sizeof(s->config), "%s", in_root(s->name));
    (void)mkdir(s->config, 0700);
    assert(setenv("XDG_CONFIG_HOME", s->config, 1) == 0);
    assert((s->trust = tr_nearby_trust_open(s->config)));
    char key[300];
    snprintf(key, sizeof(key), "%s/key", s->config);
    tr_nearby_config_t cfg = {.identity_path = key, .display_name = s->name, .transfer = g_transfer,
                              .trust = s->trust, .on_devices = on_devices, .user = s};
    assert((s->n = tr_nearby_start(&cfg)));
    atomic_store(&s->services, gd_services_new(s->n, s->trust));
    assert(s->services);
}

static void stop_side(side_t *s) {
    tr_nearby_stop(s->n);
    gd_services_free(atomic_exchange(&s->services, NULL));
    tr_nearby_trust_close(s->trust);
}

static void pair(const side_t *s, const side_t *other) {
    tr_nearby_paired_t d = {.user = "Karim", .type = "desktop"};
    snprintf(d.name, sizeof(d.name), "%s", other->name);
    snprintf(d.id, sizeof(d.id), "%s", tr_nearby_id(other->n));
    assert(tr_nearby_trust_add(s->trust, &d));
}

static void befriend(const side_t *s, const side_t *other) {
    tr_nearby_friend_t f = {.type = "desktop", .since = 1};
    snprintf(f.name, sizeof(f.name), "%s", other->name);
    snprintf(f.id, sizeof(f.id), "%s", tr_nearby_id(other->n));
    assert(tr_nearby_friends_add(tr_nearby_friends_of(s->n), &f));
}

/* `json` is the body; "%s" in it is the id of `other`, then `text`. */
static int act(side_t *s, const char *action, const char *json, const side_t *other, const char *text) {
    char body_text[256], err[128] = "";
    if (other) snprintf(body_text, sizeof(body_text), json, tr_nearby_id(other->n), text);
    else snprintf(body_text, sizeof(body_text), "%s", json);
    tr_jv_t *body = tr_json_parse(body_text, strlen(body_text));
    assert(body);
    tr_jb_t out;
    tr_jb_init(&out, 16);
    int status = gd_services_action(s->services, "walkie", action, body, &out, err, sizeof(err));
    assert((status == 200) == !err[0]);
    tr_json_free(body);
    tr_jb_free(&out);
    return status;
}

#define ON(s) assert(act(s, "on", "{\"on\":true}", NULL, NULL) == 200)
#define TALK(s) act(s, "talk", "{\"on\":true}", NULL, NULL)
#define HUSH(s) assert(act(s, "talk", "{\"on\":false}", NULL, NULL) == 200)

static tr_jv_t *state(side_t *s) {
    tr_jb_t jb;
    tr_jb_init(&jb, 1024);
    gd_services_state(s->services, &jb);
    char *json = tr_jb_take(&jb, NULL);
    tr_jv_t *root = tr_json_parse(json, strlen(json));
    assert(root);
    free(json);
    return root;
}

#define WALKIE(root) tr_jv_get(tr_jv_get(root, "services"), "walkie")

/* A number of "channel"; -1 outside of one. "members" counts them. */
static int64_t num(side_t *s, const char *key) {
    tr_jv_t *root = state(s);
    const tr_jv_t *c = tr_jv_get(WALKIE(root), "channel");
    int64_t n = !tr_jv_is_obj(c) ? -1
                : !strcmp(key, "members") ? (int64_t)tr_jv_len(tr_jv_get(c, key))
                                          : tr_jv_i64(tr_jv_get(c, key), -1);
    tr_json_free(root);
    return n;
}

static bool noted(side_t *s, const char *note) {
    tr_jv_t *root = state(s);
    bool yes = strcmp(tr_jv_str(tr_jv_get(WALKIE(root), "note"), ""), note) == 0;
    tr_json_free(root);
    return yes;
}

/* The one channel `s` found, or "". */
static void found(side_t *s, char id[17]) {
    tr_jv_t *root = state(s);
    const tr_jv_t *list = tr_jv_get(WALKIE(root), "channels");
    snprintf(id, 17, "%s", tr_jv_str(tr_jv_get(tr_jv_at(list, 0), "channel"), ""));
    tr_json_free(root);
}

static void join(side_t *s, const char *channel) {
    assert(act(s, "join", "{\"device\":\"%s\",\"channel\":\"%s\"}", &g_a, channel) == 200);
    WAIT(num(s, "members") >= 2);
}

/* ---- members under full control of the test: they see what the owner sends ---- */

typedef struct {
    side_t side;
    pthread_mutex_t mu;
    tr_nearby_channel_t *ch;
    char codec[8];
    int codecs, members, floor, pcm, opus;
    size_t first_opus; /* the length of the first Opus packet */
} fake_member_t;
static fake_member_t g_d = {.side = {.name = "wd"}, .mu = PTHREAD_MUTEX_INITIALIZER};
static fake_member_t g_e = {.side = {.name = "we"}, .mu = PTHREAD_MUTEX_INITIALIZER};

static tr_nearby_verdict_t fake_judge(void *user, const tr_nearby_service_ask_t *ask, const char **reason,
                                      char **answer_args) {
    (void)user, (void)ask, (void)answer_args;
    *reason = "off";
    return TR_NEARBY_TURN_AWAY;
}

static void fake_open(void *user, tr_nearby_channel_t *ch, const tr_nearby_service_ask_t *ask,
                     const tr_jv_t *answer_args) {
    (void)ask;
    fake_member_t *m = user;
    assert(tr_jv_len(tr_jv_get(answer_args, "codecs")) == (gd_voice_available() ? 1 : 0));
    pthread_mutex_lock(&m->mu);
    m->ch = tr_nearby_channel_ref(ch);
    pthread_mutex_unlock(&m->mu);
}

static void fake_packet(void *user, tr_nearby_channel_t *ch, uint8_t kind, const uint8_t *data, size_t len) {
    (void)ch;
    fake_member_t *m = user;
    tr_jv_t *root = kind == TR_NEARBY_PACKET_JSON ? tr_json_parse((const char *)data, len) : NULL;
    const char *t = tr_jv_str(tr_jv_get(root, "t"), "");
    pthread_mutex_lock(&m->mu);
    if (strcmp(t, "codec") == 0) {
        assert(m->members); /* never before "members" */
        snprintf(m->codec, sizeof(m->codec), "%s", tr_jv_str(tr_jv_get(root, "name"), ""));
        m->codecs++;
    }
    if (strcmp(t, "members") == 0) m->members = (int)tr_jv_len(tr_jv_get(root, "list"));
    if (strcmp(t, "floor") == 0) m->floor = (int)tr_jv_i64(tr_jv_get(root, "n"), 0);
    if (kind == 0x30) m->pcm++;
    if (kind == 0x31 && !m->opus++) m->first_opus = len;
    pthread_mutex_unlock(&m->mu);
    tr_json_free(root);
}

static void fake_close(void *user, tr_nearby_channel_t *ch, const char *reason) { (void)user, (void)ch, (void)reason; }

#define SEES(m, cond) \
    do { \
        bool ok_ = false; \
        for (int i_ = 0; !ok_; ++i_, usleep(1000)) { \
            assert(i_ < 20000); \
            pthread_mutex_lock(&(m)->mu); \
            ok_ = (cond); \
            pthread_mutex_unlock(&(m)->mu); \
        } \
    } while (0)

static void fake_start(fake_member_t *m) {
    side_t *s = &m->side;
    snprintf(s->config, sizeof(s->config), "%s", in_root(s->name));
    (void)mkdir(s->config, 0700);
    assert((s->trust = tr_nearby_trust_open(s->config)));
    char key[300];
    snprintf(key, sizeof(key), "%s/key", s->config);
    tr_nearby_config_t cfg = {.identity_path = key, .display_name = s->name, .transfer = g_transfer, .trust = s->trust};
    assert((s->n = tr_nearby_start(&cfg)));
    const tr_nearby_service_t service = {.name = "walkie", .judge = fake_judge, .on_open = fake_open,
                                         .on_packet = fake_packet, .on_close = fake_close, .user = m};
    assert(tr_nearby_service_add(s->n, &service));
    pair(&g_a, s), pair(s, &g_a);
    introduce(g_a.n, s->n), introduce(s->n, g_a.n);
}

static void fake_join(fake_member_t *m, const char *room, const char *codecs) {
    pthread_mutex_lock(&m->mu);
    m->codecs = m->members = m->floor = m->pcm = m->opus = 0;
    pthread_mutex_unlock(&m->mu);
    char args[160], out[17], err[128];
    snprintf(args, sizeof(args), "{\"op\":\"join\",\"channel\":\"%s\",\"callsign\":\"raw\"%s}", room, codecs);
    assert(tr_nearby_channel_open(m->side.n, tr_nearby_id(g_a.n), "walkie", args, NULL, out, err, sizeof(err)));
    SEES(m, m->ch && m->codecs == 1);
}

static void fake_leave(fake_member_t *m) {
    pthread_mutex_lock(&m->mu);
    tr_nearby_channel_t *ch = m->ch;
    m->ch = NULL;
    pthread_mutex_unlock(&m->mu);
    tr_nearby_channel_close(ch, "ended");
    tr_nearby_channel_unref(ch);
}

static void fake_say(fake_member_t *m, const char *json) {
    assert(tr_nearby_channel_send(m->ch, TR_NEARBY_PACKET_JSON, json, strlen(json), false));
}

#define HAS_OPUS ",\"codecs\":[\"opus\"]"
static void forget_sound(fake_member_t *m) {
    pthread_mutex_lock(&m->mu), (m->pcm = m->opus = 0), pthread_mutex_unlock(&m->mu);
}

/* `b` and `c` are already in. */
static void test_codecs(const char *room) {
    if (!gd_voice_available()) {
        puts("test_walkie: the Opus cases are skipped, libopus.so.0 is missing");
        return;
    }
    fake_start(&g_d), fake_start(&g_e);
    fake_join(&g_d, room, HAS_OPUS);
    SEES(&g_d, strcmp(g_d.codec, "opus") == 0);

    /* Everybody has Opus: a member and the owner speak with 0x31. */
    side_t *speakers[] = {&g_b, &g_a};
    for (int i = 0; i < 2; ++i) {
        forget_heard();
        forget_sound(&g_d);
        assert(TALK(speakers[i]) == 200);
        WAIT(num(&g_c, "floor") > 0);
        speak(400);
        WAIT(streams(GD_AUDIO_PLAY, true) == 2);
        SEES(&g_d, g_d.opus > 0 && g_d.pcm == 0);
        HUSH(speakers[i]);
        WAIT(num(&g_a, "floor") == 0 && num(&g_c, "floor") == 0);
        usleep(200 * 1000); /* what was heard plays out */
    }

    /* One without Opus joins: PCM for all. It leaves: Opus again. */
    fake_join(&g_e, room, "");
    assert(strcmp(g_e.codec, "pcm") == 0);
    SEES(&g_d, strcmp(g_d.codec, "pcm") == 0);
    forget_heard();
    forget_sound(&g_d);
    assert(TALK(&g_c) == 200); /* not the one who just spoke: no pause to wait for */
    WAIT(num(&g_b, "floor") > 0);
    speak(400);
    WAIT(streams(GD_AUDIO_PLAY, true) == 2);
    SEES(&g_d, g_d.pcm > 0 && g_d.opus == 0);
    SEES(&g_e, g_e.pcm > 0 && g_e.opus == 0);
    HUSH(&g_c);
    WAIT(num(&g_a, "floor") == 0);
    fake_leave(&g_e);
    SEES(&g_d, strcmp(g_d.codec, "opus") == 0);

    /* An ability that changes. */
    fake_say(&g_d, "{\"t\":\"codecs\",\"list\":[]}");
    SEES(&g_d, strcmp(g_d.codec, "pcm") == 0);
    fake_say(&g_d, "{\"t\":\"codecs\",\"list\":[\"opus\"]}");
    SEES(&g_d, strcmp(g_d.codec, "opus") == 0);

    /* Packets of 0 and 401 bytes of Opus are ignored; a member without Opus never gets 0x31. */
    fake_join(&g_e, room, HAS_OPUS);
    fake_say(&g_d, "{\"t\":\"talk\",\"on\":true}");
    SEES(&g_d, g_d.floor > 0);
    uint8_t data[2 + 401] = {0};
    assert(tr_nearby_channel_send(g_d.ch, 0x31, data, 2, false));
    assert(tr_nearby_channel_send(g_d.ch, 0x31, data, 2 + 401, false));
    assert(tr_nearby_channel_send(g_d.ch, 0x31, data, 2 + 1, false));
    SEES(&g_e, g_e.opus == 1 && g_e.first_opus == 3);
    fake_say(&g_e, "{\"t\":\"codecs\",\"list\":[]}");
    SEES(&g_e, strcmp(g_e.codec, "pcm") == 0);
    forget_sound(&g_e);
    static const uint8_t pcm[2 + 640];
    assert(tr_nearby_channel_send(g_d.ch, 0x31, data, 2 + 1, false));
    assert(tr_nearby_channel_send(g_d.ch, 0x30, pcm, sizeof(pcm), false));
    SEES(&g_e, g_e.pcm == 1);
    assert(g_e.opus == 0);
    fake_say(&g_d, "{\"t\":\"talk\",\"on\":false}");
    fake_leave(&g_e), fake_leave(&g_d);
    WAIT(num(&g_a, "members") == 3 && num(&g_a, "floor") == 0);
}

int main(void) {
    signal(SIGPIPE, SIG_IGN);
    alarm(120);
    snprintf(g_root, sizeof(g_root), "/tmp/gd-walkie-XXXXXX");
    assert(mkdtemp(g_root));
    snprintf(g_down, sizeof(g_down), "%s/down", g_root);
    assert(mkdir(g_down, 0700) == 0 && setenv("XDG_DOWNLOAD_DIR", g_down, 1) == 0);
    assert(setenv("PATH", g_root, 1) == 0); /* no notify-send: nothing reaches this desktop */
    assert((g_transfer = tr_transfer_create()));
    start_side(&g_a);
    start_side(&g_b);
    start_side(&g_c);
    pair(&g_a, &g_b);
    pair(&g_b, &g_a);
    befriend(&g_a, &g_c);
    befriend(&g_c, &g_a);
    introduce(g_a.n, g_b.n);
    introduce(g_b.n, g_a.n);
    introduce(g_a.n, g_c.n);
    introduce(g_c.n, g_a.n);

    /* Off: nothing can be done, and the channel appears nowhere. */
    assert(act(&g_a, "create", "{\"name\":\"Yard\"}", NULL, NULL) == 409);
    ON(&g_a);
    assert(act(&g_a, "create", "{\"name\":\"\"}", NULL, NULL) == 400);
    assert(act(&g_a, "create", "{\"name\":\"Yard\"}", NULL, NULL) == 200);
    char path[320];
    snprintf(path, sizeof(path), "%s/ghostdesk/walkie.json", g_a.config);
    struct stat st;
    assert(stat(path, &st) == 0 && (st.st_mode & 0777) == 0600);

    char id[17];
    ON(&g_b);
    ON(&g_c);
    assert(act(&g_b, "scan", "{}", NULL, NULL) == 200);
    WAIT((found(&g_b, id), id[0]));
    join(&g_b, id);
    join(&g_c, id);
    WAIT(num(&g_a, "members") == 3 && num(&g_b, "members") == 3);
    assert(mics() == 0 && streams(GD_AUDIO_PLAY, false) == 3);

    test_codecs(id);
    usleep(1100 * 1000);

    /* The button: the microphone is open only while it is held, and the others hear. */
    forget_heard();
    assert(TALK(&g_b) == 200 && mics() == 1);
    WAIT(num(&g_a, "floor") == 2 && num(&g_c, "floor") == 2 && num(&g_b, "floor") == 2);
    speak(400);
    WAIT(streams(GD_AUDIO_PLAY, true) == 2);
    assert(TALK(&g_a) == 409 && noted(&g_a, "busy") && mics() == 1);
    HUSH(&g_b);
    assert(mics() == 0);
    WAIT(num(&g_a, "floor") == 0 && num(&g_c, "floor") == 0);
    usleep(1100 * 1000); /* the pause */

    /* Two ask at once: one gets it, and the other microphone closes. */
    assert(TALK(&g_b) == 200 && TALK(&g_c) == 200);
    WAIT(mics() == 1 && num(&g_a, "floor") > 1);
    /* Without sound the talk ends after 1 s, and the microphone closes by itself. */
    WAIT(num(&g_a, "floor") == 0 && mics() == 0);

    /* The owner speaks. */
    usleep(1100 * 1000);
    forget_heard();
    assert(TALK(&g_a) == 200);
    speak(400);
    WAIT(streams(GD_AUDIO_PLAY, true) == 2);
    HUSH(&g_a);
    assert(mics() == 0);

    /* Kicked, then called back by a member. */
    assert(act(&g_b, "kick", "{\"member\":3}", NULL, NULL) == 403);
    assert(act(&g_a, "kick", "{\"member\":3}", NULL, NULL) == 200);
    WAIT(num(&g_c, "members") == -1 && num(&g_b, "members") == 2);
    assert(act(&g_b, "invite", "{\"device\":\"%s\"}", &g_c, NULL) == 200);
    char prompt[17] = "";
    for (int i = 0; !prompt[0]; ++i, usleep(10 * 1000)) {
        assert(i < 1000);
        tr_jv_t *root = state(&g_c);
        const tr_jv_t *p = tr_jv_at(tr_jv_get(root, "prompts"), 0);
        snprintf(prompt, sizeof(prompt), "%s", tr_jv_str(tr_jv_get(p, "id"), ""));
        assert(!prompt[0] || strstr(tr_jv_str(tr_jv_get(p, "args"), ""), "\"name\":\"Yard\""));
        tr_json_free(root);
    }
    assert(gd_services_answer(g_c.services, prompt, true));
    WAIT(num(&g_c, "members") == 3 && num(&g_a, "members") == 3);

    /* An ended friendship removes the member within 1 s. */
    assert(tr_nearby_friends_remove(tr_nearby_friends_of(g_a.n), tr_nearby_id(g_c.n)));
    for (int i = 0; num(&g_a, "members") != 2; ++i, usleep(10 * 1000)) assert(i < 100);
    WAIT(num(&g_c, "members") == -1);
    assert(act(&g_a, "invite", "{\"device\":\"%s\"}", &g_c, NULL) == 404);

    /* Off while joined leaves. */
    assert(TALK(&g_b) == 200);
    assert(act(&g_b, "on", "{\"on\":false}", NULL, NULL) == 200);
    assert(mics() == 0 && num(&g_b, "members") == -1);
    WAIT(num(&g_a, "members") == 1 && num(&g_a, "floor") == 0);

    /* The owner leaves: all get "ended". */
    ON(&g_b);
    join(&g_b, id);
    assert(act(&g_a, "leave", "{}", NULL, NULL) == 200);
    WAIT(num(&g_b, "members") == -1 && noted(&g_b, "ended"));
    assert(mics() == 0 && streams(GD_AUDIO_PLAY, false) == 0);

    stop_side(&g_a);
    stop_side(&g_b);
    stop_side(&g_c);
    for (fake_member_t *const *m = (fake_member_t *[]){&g_d, &g_e, NULL}; *m && (*m)->side.n; ++m) {
        tr_nearby_stop((*m)->side.n);
        tr_nearby_trust_close((*m)->side.trust);
    }
    tr_transfer_destroy(g_transfer);
    char cmd[128];
    snprintf(cmd, sizeof(cmd), "/bin/rm -rf '%s'", g_root);
    assert(system(cmd) == 0);
    puts("test_walkie: ok");
    return 0;
}
