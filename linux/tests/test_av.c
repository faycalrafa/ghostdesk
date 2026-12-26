/* cap-exception: one scenario with its fakes and peers; a second file would repeat all of them. */
/* Sound, microphone and camera between peers on loopback. The sound streams, the webcam's
 * outputs and pw-metadata are faked: no device is opened, nothing is played and the default
 * output of this computer stays as it is. */

#include "test_nearby_util.h"

#include "services/gd_audio_io.h"
#include "services/gd_services.h"
#include "services/gd_vcam.h"

#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#define VOICE 1000

/* ---- the fake sound and webcam ---- */

struct gd_audio {
    gd_audio_config_t cfg;
    char label[64];
    bool used;
    int heard; /* the last sample written */
};

static struct gd_audio g_audio[16];
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static int g_frames, g_width;

gd_audio_t *gd_audio_open(const gd_audio_config_t *cfg) {
    assert(cfg->rate == 48000 && cfg->channels == (cfg->kind == GD_AUDIO_SOURCE ? 1 : 2));
    assert(cfg->kind != GD_AUDIO_RECORD); /* this computer's microphone is never opened */
    pthread_mutex_lock(&g_mu);
    size_t i = 0;
    while (g_audio[i].used) assert(++i < 16);
    g_audio[i] = (struct gd_audio){.cfg = *cfg, .used = true};
    snprintf(g_audio[i].label, sizeof(g_audio[i].label), "%s", cfg->label);
    pthread_mutex_unlock(&g_mu);
    return &g_audio[i];
}

void gd_audio_write(gd_audio_t *a, const int16_t *samples, size_t frames) {
    assert(frames == 960);
    pthread_mutex_lock(&g_mu);
    a->heard = samples[0];
    pthread_mutex_unlock(&g_mu);
}

int gd_audio_level(const gd_audio_t *a) { return a ? 3 : 0; }

void gd_audio_close(gd_audio_t *a) {
    if (!a) return;
    pthread_mutex_lock(&g_mu);
    a->used = false;
    pthread_mutex_unlock(&g_mu);
}

void gd_vcam_test_frame(const char *label, int width, int height, const uint8_t *jpeg, size_t len) {
    (void)height, (void)jpeg, (void)len;
    assert(strncmp(label, "GhostDesk: ", 11) == 0);
    pthread_mutex_lock(&g_mu);
    ++g_frames;
    g_width = width;
    pthread_mutex_unlock(&g_mu);
}

static atomic_bool g_slow;
static atomic_int g_opening;

gd_vcam_t *__real_gd_vcam_open(const char *label, int width, int height, int fps);
gd_vcam_t *__wrap_gd_vcam_open(const char *label, int width, int height, int fps);
gd_vcam_t *__wrap_gd_vcam_open(const char *label, int width, int height, int fps) {
    if (atomic_load(&g_slow)) atomic_fetch_add(&g_opening, 1);
    while (atomic_load(&g_slow)) usleep(1000);
    return __real_gd_vcam_open(label, width, height, fps);
}

static int frames(void) {
    pthread_mutex_lock(&g_mu);
    int n = g_frames;
    pthread_mutex_unlock(&g_mu);
    return n;
}

static struct gd_audio *stream(gd_audio_kind_t kind) {
    struct gd_audio *found = NULL;
    pthread_mutex_lock(&g_mu);
    for (size_t i = 0; i < 16; ++i) {
        if (g_audio[i].used && g_audio[i].cfg.kind == kind) found = &g_audio[i];
    }
    pthread_mutex_unlock(&g_mu);
    return found;
}

static int heard(gd_audio_kind_t kind) {
    struct gd_audio *a = stream(kind);
    pthread_mutex_lock(&g_mu);
    int v = a ? a->heard : -1;
    pthread_mutex_unlock(&g_mu);
    return v;
}

/* ---- the peers ---- */

typedef struct {
    const char *name;
    char config[256];
    tr_nearby_t *n;
    tr_nearby_trust_t *trust;
    _Atomic(gd_services_t *) services;
} side_t;

static side_t g_a = {.name = "av-a"}, g_b = {.name = "av-b"}, g_c = {.name = "av-c"}, g_d = {.name = "av-d"};

static void on_devices(void *user) {
    side_t *s = user;
    gd_services_t *services = atomic_load(&s->services);
    if (services) gd_services_changed(services);
}

/* `full`: with the services; else a bare device, as a phone is. */
static void start_side(side_t *s, bool full) {
    snprintf(s->config, sizeof(s->config), "%s", in_root(s->name));
    (void)mkdir(s->config, 0700);
    assert(setenv("XDG_CONFIG_HOME", s->config, 1) == 0);
    assert((s->trust = tr_nearby_trust_open(s->config)));
    char key[300];
    snprintf(key, sizeof(key), "%s/key", s->config);
    tr_nearby_config_t cfg = {.identity_path = key, .display_name = s->name, .transfer = g_transfer,
                              .trust = s->trust, .on_devices = on_devices, .user = s};
    assert((s->n = tr_nearby_start(&cfg)));
    if (!full) return;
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

/* ---- a phone that gives its speaker, microphone and camera ---- */

static _Atomic(tr_nearby_channel_t *) g_phone;
static atomic_int g_sound, g_mutes, g_volume = -1, g_camera;
static atomic_bool g_busy;

static tr_nearby_verdict_t phone_judge(void *user, const tr_nearby_service_ask_t *ask, const char **reason,
                                       char **answer_args) {
    (void)user;
    (void)ask;
    (void)answer_args;
    if (!atomic_load(&g_busy)) return TR_NEARBY_LET_IN;
    *reason = "busy";
    return TR_NEARBY_TURN_AWAY;
}

static void phone_open(void *user, tr_nearby_channel_t *ch, const tr_nearby_service_ask_t *ask,
                       const tr_jv_t *args) {
    (void)user;
    (void)ask;
    (void)args;
    tr_nearby_channel_unref(atomic_exchange(&g_phone, tr_nearby_channel_ref(ch)));
}

static void phone_packet(void *user, tr_nearby_channel_t *ch, uint8_t kind, const uint8_t *data, size_t len) {
    (void)user;
    (void)ch;
    if (kind == 0x50 && len == 2 + 3840) atomic_fetch_add(&g_sound, 1);
    if (kind != TR_NEARBY_PACKET_JSON) return;
    tr_jv_t *root = tr_json_parse((const char *)data, len);
    const char *t = tr_jv_str(tr_jv_get(root, "t"), "");
    if (!strcmp(t, "mute") && tr_jv_bool(tr_jv_get(root, "on"), false)) atomic_fetch_add(&g_mutes, 1);
    if (!strcmp(t, "volume")) atomic_store(&g_volume, (int)tr_jv_i64(tr_jv_get(root, "level"), -1));
    if (!strcmp(t, "camera") && !strcmp(tr_jv_str(tr_jv_get(root, "facing"), ""), "front")) {
        atomic_fetch_add(&g_camera, 1);
    }
    tr_json_free(root);
}

static void phone_close(void *user, tr_nearby_channel_t *ch, const char *reason) {
    (void)user;
    (void)ch;
    (void)reason;
}

static void phone_serve(side_t *s) {
    const tr_nearby_service_t service = {.name = "av", .judge = phone_judge, .on_open = phone_open,
                                         .on_packet = phone_packet, .on_close = phone_close};
    assert(tr_nearby_service_add(s->n, &service));
}

/* ---- the page ---- */

static int act(side_t *s, const char *action, const char *body_text) {
    char err[128] = "";
    tr_jv_t *body = tr_json_parse(body_text, strlen(body_text));
    assert(body);
    tr_jb_t out;
    tr_jb_init(&out, 16);
    int status = gd_services_action(s->services, "av", action, body, &out, err, sizeof(err));
    assert((status == 200) == !err[0]);
    tr_json_free(body);
    tr_jb_free(&out);
    return status;
}

static int start_mode(side_t *s, const side_t *to, const char *mode, const char *more) {
    char body[256];
    snprintf(body, sizeof(body), "{\"id\":\"%s\",\"mode\":\"%s\"%s}", tr_nearby_id(to->n), mode, more);
    return act(s, "start", body);
}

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

/* Is there an entry of `list` with this mode, state and reason? Gives its channel. */
static bool has(side_t *s, const char *list, const char *mode, const char *st, const char *why, char channel[17]) {
    tr_jv_t *root = state(s);
    const tr_jv_t *a = tr_jv_get(tr_jv_get(tr_jv_get(root, "services"), "av"), list);
    bool yes = false;
    for (size_t i = 0; !yes && i < tr_jv_len(a); ++i) {
        const tr_jv_t *e = tr_jv_at(a, i);
        yes = !strcmp(tr_jv_str(tr_jv_get(e, "mode"), ""), mode) &&
              !strcmp(tr_jv_str(tr_jv_get(e, "state"), ""), st) && !strcmp(tr_jv_str(tr_jv_get(e, "why"), ""), why);
        if (yes && channel) snprintf(channel, 17, "%s", tr_jv_str(tr_jv_get(e, "channel"), ""));
    }
    tr_json_free(root);
    return yes;
}

static int on_channel(side_t *s, const char *action, const char *channel, const char *more) {
    char body[160];
    snprintf(body, sizeof(body), "{\"channel\":\"%s\"%s}", channel, more);
    return act(s, action, body);
}

static void sound(tr_nearby_channel_t *ch, uint16_t from, size_t samples, int count) {
    uint8_t packet[2 + 3840];
    for (size_t i = 0; i < samples; ++i) packet[2 + 2 * i] = VOICE & 0xff, packet[3 + 2 * i] = VOICE >> 8;
    for (int i = 0; i < count; ++i, usleep(20 * 1000)) {
        packet[0] = (uint8_t)((from + i) >> 8);
        packet[1] = (uint8_t)(from + i);
        assert(tr_nearby_channel_send(ch, 0x50, packet, 2 + 2 * samples, true));
    }
}

static void resize(tr_nearby_channel_t *camera, int width, int height) {
    tr_jb_t jb;
    tr_jb_init(&jb, 96);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_str(&jb, "t", "size");
    tr_jb_kv_int(&jb, "width", width);
    tr_jb_kv_int(&jb, "height", height);
    tr_jb_kv_int(&jb, "fps", 30);
    tr_jb_obj_end(&jb);
    assert(tr_nearby_channel_json(camera, &jb));
}

/* A JPEG as far as the check reads it. */
static size_t jpeg(uint8_t *p, int width, int height) {
    const uint8_t head[] = {0xff, 0xd8, 0xff, 0xe0, 0, 2, 0xff, 0xc0, 0, 11, 8,
                            (uint8_t)(height >> 8), (uint8_t)height, (uint8_t)(width >> 8), (uint8_t)width,
                            1, 1, 0x11, 0, 0xff, 0xd9};
    memcpy(p, head, sizeof(head));
    return sizeof(head);
}

static void test_jpeg(void) {
    static uint8_t big[GD_VCAM_JPEG_MAX + 1];
    uint8_t p[64];
    size_t n = jpeg(p, 640, 480);
    assert(gd_vcam_jpeg_ok(p, n, 640, 480) && !gd_vcam_jpeg_ok(p, n, 1280, 720));
    assert(!gd_vcam_jpeg_ok(p, n - 1, 640, 480) && !gd_vcam_jpeg_ok(p + 1, n - 1, 640, 480));
    p[9] = 200; /* a header longer than the picture */
    assert(!gd_vcam_jpeg_ok(p, n, 640, 480));
    n = jpeg(big, 640, 480);
    big[sizeof(big) - 2] = 0xff, big[sizeof(big) - 1] = 0xd9;
    assert(!gd_vcam_jpeg_ok(big, sizeof(big), 640, 480));
    assert(!gd_vcam_open("x", 800, 600, 30));
}

/* ---- the default output, through the fake pw-metadata ---- */

static char g_sink[128];

static void sink_put(const char *value) {
    FILE *f = fopen(g_sink, "w");
    assert(f && fputs(value, f) >= 0 && fclose(f) == 0);
}

static bool sink_is(const char *want) {
    char now[256] = "";
    FILE *f = fopen(g_sink, "r");
    if (f) {
        now[fread(now, 1, sizeof(now) - 1, f)] = '\0';
        fclose(f);
    }
    return strcmp(now, want) == 0;
}

static void fake_metadata(void) {
    char path[128];
    snprintf(g_sink, sizeof(g_sink), "%s/sink", g_root);
    snprintf(path, sizeof(path), "%s/pw-metadata", g_root);
    FILE *f = fopen(path, "w");
    assert(f);
    fprintf(f,
            "#!/bin/sh\nf='%s'\n"
            "if [ \"$1\" = -d ]; then /bin/rm -f \"$f\"; exit 0; fi\n"
            "if [ $# -ge 4 ]; then printf %%s \"$3\" > \"$f\"; exit 0; fi\n"
            "[ -f \"$f\" ] && printf \"update: id:0 key:'%%s' value:'%%s' type:'Spa:String:JSON'\\n\" "
            "\"$2\" \"$(/bin/cat \"$f\")\"\nexit 0\n",
            g_sink);
    assert(fclose(f) == 0 && chmod(path, 0700) == 0);
}

#define OLD "{\"name\":\"speakers\"}"
#define THERE "{\"name\":\"GhostDesk: av-d\"}"

int main(void) {
    signal(SIGPIPE, SIG_IGN);
    alarm(120);
    test_jpeg();
    snprintf(g_root, sizeof(g_root), "/tmp/gd-av-XXXXXX");
    assert(mkdtemp(g_root));
    snprintf(g_down, sizeof(g_down), "%s/down", g_root);
    assert(mkdir(g_down, 0700) == 0 && setenv("XDG_DOWNLOAD_DIR", g_down, 1) == 0);
    assert(setenv("PATH", g_root, 1) == 0); /* only the fake pw-metadata, and no notify-send */
    fake_metadata();
    assert((g_transfer = tr_transfer_create()));

    /* Left by a crash: put back at start. */
    char path[320];
    snprintf(path, sizeof(path), "%s/av-a", g_root);
    assert(mkdir(path, 0700) == 0);
    strcat(path, "/ghostdesk");
    assert(mkdir(path, 0700) == 0);
    strcat(path, "/av-restore.json");
    FILE *f = fopen(path, "w");
    assert(f && fputs("{\"old\":\"{\\\"name\\\":\\\"speakers\\\"}\"}", f) >= 0 && fclose(f) == 0);
    assert(chmod(path, 0600) == 0);
    sink_put("{\"name\":\"GhostDesk: gone\"}");
    start_side(&g_a, true);
    assert(sink_is(OLD) && access(path, F_OK) != 0);

    start_side(&g_b, true);  /* own */
    start_side(&g_c, true);  /* a friend */
    start_side(&g_d, false); /* a phone, own */
    phone_serve(&g_d);
    pair(&g_a, &g_b);
    pair(&g_b, &g_a);
    pair(&g_a, &g_d);
    pair(&g_d, &g_a);
    befriend(&g_a, &g_c);
    befriend(&g_c, &g_a);
    side_t *others[] = {&g_b, &g_c, &g_d};
    for (size_t i = 0; i < 3; ++i) {
        introduce(g_a.n, others[i]->n);
        introduce(others[i]->n, g_a.n);
    }
    introduce(g_b.n, g_c.n);

    /* Who may: a computer gives neither its microphone nor its camera, and strangers nothing. */
    assert(start_mode(&g_b, &g_a, "mic", "") == 200);
    WAIT(has(&g_b, "sessions", "mic", "closed", "unavailable", NULL));
    assert(start_mode(&g_b, &g_a, "camera", "") == 200);
    WAIT(has(&g_b, "sessions", "camera", "closed", "unavailable", NULL));
    assert(start_mode(&g_b, &g_c, "speaker", "") == 200);
    WAIT(has(&g_b, "sessions", "speaker", "closed", "unpaired", NULL));
    assert(start_mode(&g_b, &g_a, "screen", "") == 400);
    assert(!stream(GD_AUDIO_PLAY) && !stream(GD_AUDIO_SINK) && !stream(GD_AUDIO_SOURCE));

    /* An own computer is let in; what it sends plays here, with its volume and mute. */
    char out[17], in[17];
    assert(start_mode(&g_b, &g_a, "speaker", "") == 200);
    WAIT(has(&g_b, "sessions", "speaker", "open", "", out) && has(&g_a, "playing", "speaker", "open", "", in));
    struct gd_audio *sink = stream(GD_AUDIO_SINK);
    assert(sink && stream(GD_AUDIO_PLAY) && !strcmp(sink->label, "av-a") && sink_is(OLD));
    int16_t block[1920];
    for (size_t i = 0; i < 1920; ++i) block[i] = VOICE;
#define SPEAK() \
    for (int k_ = 0; k_ < 10; ++k_, usleep(20 * 1000)) sink->cfg.on_samples(sink->cfg.user, block, 960)
    SPEAK();
    WAIT(heard(GD_AUDIO_PLAY) == VOICE);
    assert(on_channel(&g_b, "volume", out, ",\"level\":50") == 200);
    assert(on_channel(&g_b, "volume", out, ",\"level\":101") == 400);
    usleep(200 * 1000);
    SPEAK();
    WAIT(heard(GD_AUDIO_PLAY) == VOICE / 2);
    assert(on_channel(&g_b, "mute", out, ",\"on\":true") == 200);
    usleep(400 * 1000);
    pthread_mutex_lock(&g_mu);
    for (size_t i = 0; i < 16; ++i) g_audio[i].heard = 0;
    pthread_mutex_unlock(&g_mu);
    SPEAK();
    assert(heard(GD_AUDIO_PLAY) == 0);
    /* "Stop" here ends it there. */
    assert(on_channel(&g_a, "stop", in, "") == 200);
    WAIT(has(&g_b, "sessions", "speaker", "closed", "ended", NULL));
    WAIT(!stream(GD_AUDIO_PLAY) && !stream(GD_AUDIO_SINK));

    /* A friend is asked about. */
    assert(start_mode(&g_c, &g_a, "speaker", "") == 200);
    char prompt[17] = "";
    for (int i = 0; !prompt[0]; ++i, usleep(10 * 1000)) {
        assert(i < 1000);
        tr_jv_t *root = state(&g_a);
        const tr_jv_t *p = tr_jv_at(tr_jv_get(root, "prompts"), 0);
        snprintf(prompt, sizeof(prompt), "%s", tr_jv_str(tr_jv_get(p, "id"), ""));
        tr_json_free(root);
    }
    assert(!stream(GD_AUDIO_PLAY) && gd_services_answer(g_a.services, prompt, true));
    WAIT(has(&g_c, "sessions", "speaker", "open", "", out) && stream(GD_AUDIO_PLAY));
    assert(on_channel(&g_c, "stop", out, "") == 200);
    WAIT(!stream(GD_AUDIO_PLAY));

    /* This computer uses the phone's speaker, for all its sound, then puts the output back. */
    assert(start_mode(&g_a, &g_d, "speaker", ",\"all\":true") == 200);
    WAIT(has(&g_a, "sessions", "speaker", "open", "", out) && sink_is(THERE));
    sink = stream(GD_AUDIO_SINK);
    SPEAK();
    WAIT(atomic_load(&g_sound) >= 5);
    assert(on_channel(&g_a, "mute", out, ",\"on\":true") == 200);
    assert(on_channel(&g_a, "volume", out, ",\"level\":30") == 200);
    WAIT(atomic_load(&g_mutes) == 1 && atomic_load(&g_volume) == 30);
    assert(on_channel(&g_a, "all", out, ",\"on\":false") == 200 && sink_is(OLD));
    assert(on_channel(&g_a, "all", out, ",\"on\":true") == 200 && sink_is(THERE));
    assert(on_channel(&g_a, "stop", out, "") == 200 && sink_is(OLD) && access(path, F_OK) != 0);
    /* With no default set before, none is left. */
    assert(unlink(g_sink) == 0);
    assert(start_mode(&g_a, &g_d, "speaker", ",\"all\":true") == 200);
    WAIT(sink_is(THERE));
    assert(has(&g_a, "sessions", "speaker", "open", "", out));
    assert(on_channel(&g_a, "stop", out, "") == 200 && access(g_sink, F_OK) != 0);

    /* Its microphone appears here. */
    assert(start_mode(&g_a, &g_d, "mic", "") == 200);
    WAIT(has(&g_a, "sessions", "mic", "open", "", out) && stream(GD_AUDIO_SOURCE));
    sound(atomic_load(&g_phone), 0, 960, 15);
    WAIT(heard(GD_AUDIO_SOURCE) == VOICE);
    assert(start_mode(&g_a, &g_b, "mic", "") == 409); /* a second user: busy */
    assert(on_channel(&g_a, "stop", out, "") == 200);
    WAIT(!stream(GD_AUDIO_SOURCE));

    /* Its camera appears here; bad pictures are dropped. */
    assert(start_mode(&g_a, &g_d, "camera", ",\"width\":640,\"height\":480") == 200);
    WAIT(has(&g_a, "sessions", "camera", "open", "", out));
    assert(start_mode(&g_a, &g_b, "camera", "") == 409);
    tr_nearby_channel_t *phone = atomic_load(&g_phone);
    uint8_t picture[64];
    size_t n = jpeg(picture, 1280, 720);
    assert(tr_nearby_channel_send(phone, 0x51, picture, n, false));
    assert(tr_nearby_channel_send(phone, 0x51, "junk", 4, false));
    n = jpeg(picture, 640, 480);
    assert(tr_nearby_channel_send(phone, 0x51, picture, n, false));
    WAIT(frames() == 1 && g_width == 640);
    resize(phone, 1280, 720);
    n = jpeg(picture, 1280, 720);
    assert(tr_nearby_channel_send(phone, 0x51, picture, n, false));
    WAIT(frames() == 2 && g_width == 1280);
    assert(on_channel(&g_a, "camera", out, ",\"facing\":\"front\",\"torch\":false") == 200);
    WAIT(atomic_load(&g_camera) == 1);
    /* Sound goes on while the camera takes its time to change, and the page answers. */
    tr_nearby_channel_t *camera = tr_nearby_channel_ref(phone);
    char mic[17];
    assert(start_mode(&g_a, &g_d, "mic", "") == 200);
    WAIT(has(&g_a, "sessions", "mic", "open", "", mic) && stream(GD_AUDIO_SOURCE));
    atomic_store(&g_slow, true);
    resize(camera, 640, 480);
    WAIT(atomic_load(&g_opening) == 1);
    n = jpeg(picture, 640, 480);
    assert(tr_nearby_channel_send(camera, 0x51, picture, n, false)); /* dropped: no camera now */
    sound(atomic_load(&g_phone), 0, 960, 15);
    WAIT(heard(GD_AUDIO_SOURCE) == VOICE);
    assert(has(&g_a, "sessions", "camera", "open", "", NULL) && frames() == 2);
    atomic_store(&g_slow, false);
    for (int i = 0; frames() == 2; ++i, usleep(10 * 1000)) {
        assert(i < 500 && tr_nearby_channel_send(camera, 0x51, picture, n, false));
    }
    WAIT(g_width == 640);
    /* Stopped during a change: the new camera is closed again. */
    atomic_store(&g_slow, true);
    resize(camera, 1280, 720);
    WAIT(atomic_load(&g_opening) == 2);
    assert(on_channel(&g_a, "stop", out, "") == 200);
    atomic_store(&g_slow, false);
    assert(on_channel(&g_a, "stop", mic, "") == 200);
    WAIT(!stream(GD_AUDIO_SOURCE));
    tr_nearby_channel_unref(camera);

    /* The phone is in use by another. */
    atomic_store(&g_busy, true);
    assert(start_mode(&g_a, &g_d, "camera", "") == 200);
    WAIT(has(&g_a, "sessions", "camera", "closed", "busy", NULL));

    /* Quitting while all sound goes there puts the output back. */
    atomic_store(&g_busy, false);
    sink_put(OLD);
    assert(start_mode(&g_a, &g_d, "speaker", ",\"all\":true") == 200);
    WAIT(sink_is(THERE));

    stop_side(&g_a);
    assert(sink_is(OLD));
    stop_side(&g_b);
    stop_side(&g_c);
    tr_nearby_channel_unref(atomic_exchange(&g_phone, NULL));
    stop_side(&g_d);
    tr_transfer_destroy(g_transfer);
    char cmd[128];
    snprintf(cmd, sizeof(cmd), "/bin/rm -rf '%s'", g_root);
    assert(system(cmd) == 0);
    puts("test_av: ok");
    return 0;
}
