#include "host/tr_host_internal.h"
#include "capture/tr_capture_internal.h"
#include "capture/tr_portal_session.h"
#include "transfer_pacer.h"
#include "util/tr_curl.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(cond)                                                             \
    do {                                                                        \
        if (!(cond)) {                                                          \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);     \
            return 1;                                                           \
        }                                                                       \
    } while (0)

static struct {
    int binary_calls;
    uint8_t binary_buf[64];
    size_t binary_len;

    int text_dc_calls;
    char text_dc_buf[128];
    size_t text_dc_len;

    int mouse_move_calls;
    double mouse_x;
    double mouse_y;

    int mouse_button_calls;
    uint32_t mouse_button;
    bool mouse_down;

    int mouse_wheel_calls;
    double wheel_dx;
    double wheel_dy;

    int key_calls;
    char key_code[256];
    bool key_down;
    uint8_t key_mods;

    int text_calls;
    char text_buf[1024];
    size_t text_len;

    int magnify_calls;
    tr_magnify_phase_t magnify_phase;
    bool magnify_has_pos;
    double magnify_x;
    double magnify_y;
    double magnify_amount;

    int settle_calls;

    int pad_create_calls;
    int pad_update_calls;
    int pad_destroy_calls;
    gd_gamepad_type_t pad_type;
    gd_gamepad_state_t pad_state;

    int steady_calls;
    bool steady;
    int http_status;
} g_rec;

static int g_dummy_pad;

gd_gamepad_t *__wrap_gd_gamepad_create(gd_gamepad_type_t type);
void __wrap_gd_gamepad_update(gd_gamepad_t *pad, const gd_gamepad_state_t *state);
void __wrap_gd_gamepad_destroy(gd_gamepad_t *pad);

gd_gamepad_t *__wrap_gd_gamepad_create(gd_gamepad_type_t type) {
    g_rec.pad_create_calls++;
    g_rec.pad_type = type;
    return (gd_gamepad_t *)&g_dummy_pad;
}

void __wrap_gd_gamepad_update(gd_gamepad_t *pad, const gd_gamepad_state_t *state) {
    (void)pad;
    g_rec.pad_update_calls++;
    g_rec.pad_state = *state;
}

void __wrap_gd_gamepad_destroy(gd_gamepad_t *pad) {
    (void)pad;
    g_rec.pad_destroy_calls++;
}

static void reset_rec(void) {
    memset(&g_rec, 0, sizeof(g_rec));
}

int tailrtc_send_datachannel_binary(tailrtc_t *rtc, const uint8_t *data, size_t len) {
    (void)rtc;
    g_rec.binary_calls++;
    g_rec.binary_len = len < sizeof(g_rec.binary_buf) ? len : sizeof(g_rec.binary_buf);
    if (data && g_rec.binary_len > 0) memcpy(g_rec.binary_buf, data, g_rec.binary_len);
    return 0;
}

int tailrtc_send_datachannel(tailrtc_t *rtc, const char *utf8, size_t len) {
    (void)rtc;
    g_rec.text_dc_calls++;
    g_rec.text_dc_len = len < sizeof(g_rec.text_dc_buf) - 1u ? len : sizeof(g_rec.text_dc_buf) - 1u;
    if (utf8 && g_rec.text_dc_len > 0) memcpy(g_rec.text_dc_buf, utf8, g_rec.text_dc_len);
    g_rec.text_dc_buf[g_rec.text_dc_len] = '\0';
    return 0;
}

tailrtc_t *tailrtc_create(const tailrtc_config_t *config) { (void)config; return (tailrtc_t *)&g_dummy_pad; }
void tailrtc_destroy(tailrtc_t *rtc) { (void)rtc; }
int tailrtc_send_video_frame_ex(tailrtc_t *rtc, const tailrtc_video_frame_t *frame) { (void)rtc; (void)frame; return 0; }
int tailrtc_send_audio_packet(tailrtc_t *rtc, const uint8_t *opus_data, size_t len, uint32_t rtp_ts_48khz) { (void)rtc; (void)opus_data; (void)len; (void)rtp_ts_48khz; return 0; }

void tr_input_mouse_move(tr_input_t *in, double norm_x, double norm_y) {
    (void)in;
    g_rec.mouse_move_calls++;
    g_rec.mouse_x = norm_x;
    g_rec.mouse_y = norm_y;
}

void tr_input_mouse_button(tr_input_t *in, uint32_t button_index, bool down) {
    (void)in;
    g_rec.mouse_button_calls++;
    g_rec.mouse_button = button_index;
    g_rec.mouse_down = down;
}

void tr_input_mouse_wheel(tr_input_t *in, double dx, double dy) {
    (void)in;
    g_rec.mouse_wheel_calls++;
    g_rec.wheel_dx = dx;
    g_rec.wheel_dy = dy;
}

void tr_input_magnify(tr_input_t *in, tr_magnify_phase_t phase,
                      bool has_pos, double norm_x, double norm_y, double amount) {
    (void)in;
    g_rec.magnify_calls++;
    g_rec.magnify_phase = phase;
    g_rec.magnify_has_pos = has_pos;
    g_rec.magnify_x = norm_x;
    g_rec.magnify_y = norm_y;
    g_rec.magnify_amount = amount;
}

void tr_input_key(tr_input_t *in, const char *dom_code, bool down, uint8_t mods) {
    (void)in;
    g_rec.key_calls++;
    snprintf(g_rec.key_code, sizeof(g_rec.key_code), "%s", dom_code ? dom_code : "");
    g_rec.key_down = down;
    g_rec.key_mods = mods;
}

void tr_input_text(tr_input_t *in, const char *utf8_text) {
    (void)in;
    g_rec.text_calls++;
    size_t n = utf8_text ? strlen(utf8_text) : 0u;
    g_rec.text_len = n;
    if (n >= sizeof(g_rec.text_buf)) n = sizeof(g_rec.text_buf) - 1u;
    if (utf8_text && n > 0) memcpy(g_rec.text_buf, utf8_text, n);
    g_rec.text_buf[n] = '\0';
}

void tr_input_release_all(tr_input_t *in) { (void)in; }
void tr_input_set_portal_session(tr_input_t *in, struct tr_portal_session *portal) { (void)in; (void)portal; }
void tr_input_destroy(tr_input_t *in) { (void)in; }

tr_capture_t *tr_capture_create(const char *display_id, int fps, tr_frame_cb cb, void *userdata) { (void)display_id; (void)fps; (void)cb; (void)userdata; return (tr_capture_t *)&g_dummy_pad; }
void tr_capture_set_show_cursor(tr_capture_t *cap, bool show_cursor) { (void)cap; (void)show_cursor; }
void tr_capture_set_steady(tr_capture_t *cap, bool steady) { (void)cap; g_rec.steady_calls++; g_rec.steady = steady; }
void tr_capture_stop(tr_capture_t *cap) { (void)cap; }
void tr_capture_destroy(tr_capture_t *cap) { (void)cap; }
void tr_capture_disable_dmabuf(tr_capture_t *cap) { (void)cap; }
int tr_capture_get_drm_render_idx(const tr_capture_t *cap) { (void)cap; return 0; }
void tr_capture_request_settle(tr_capture_t *cap) { (void)cap; g_rec.settle_calls++; }

tr_encoder_t *tr_encoder_create(const tr_encoder_cfg_t *cfg, tr_packet_cb cb, void *userdata) { (void)cfg; (void)cb; (void)userdata; return NULL; }
void tr_encoder_destroy(tr_encoder_t *enc) { (void)enc; }
int tr_encoder_encode(tr_encoder_t *enc, const tr_frame_t *frame, bool force_idr) { (void)enc; (void)frame; (void)force_idr; return 0; }
int tr_encoder_set_bitrate(tr_encoder_t *enc, uint32_t bitrate_bps) { (void)enc; (void)bitrate_bps; return 0; }
const char *tr_encoder_backend_name(const tr_encoder_t *enc) { (void)enc; return "sw_h264"; }
tr_codec_t tr_encoder_codec(const tr_encoder_t *enc) { (void)enc; return TR_CODEC_H264; }

tr_audio_t *tr_audio_create(tr_audio_pkt_cb cb, void *userdata) { (void)cb; (void)userdata; return NULL; }
int tr_audio_start(tr_audio_t *audio) { (void)audio; return 0; }
void tr_audio_stop(tr_audio_t *audio) { (void)audio; }
void tr_audio_destroy(tr_audio_t *audio) { (void)audio; }

uint64_t tr_host_now_ms(void) { return 0; }
void tr_host_refresh_idle_inhibit_locked(tr_host_t *host) { (void)host; }
void tr_host_sync_sleep_inhibit(tr_host_t *host) { (void)host; }

void tailhttp_pacer_session_started(void) {}
void tailhttp_pacer_session_ended(void) {}
void tailhttp_pacer_note_congestion(void) {}

/* Used only by the offer and stream routes below. A capture never starts, so an offer ends right after it is set up. */
int tailhttp_send_error(tailhttp_conn_t *conn, int status, const char *message, const char *code, bool auth_required) { (void)conn; (void)message; (void)code; (void)auth_required; g_rec.http_status = status; return 0; }
int tailhttp_send_json(tailhttp_conn_t *conn, int status, const char *json, size_t len, const char *extra_headers) { (void)conn; (void)json; (void)len; (void)extra_headers; g_rec.http_status = status; return 0; }
void tailrtc_get_stats(tailrtc_t *rtc, tailrtc_stats_t *out) { (void)rtc; memset(out, 0, sizeof(*out)); }
int tailrtc_handle_offer(tailrtc_t *rtc, const char *offer_sdp, const char *const *host_ips, size_t host_ip_count, char *answer_buf, size_t answer_cap) { (void)rtc; (void)offer_sdp; (void)host_ips; (void)host_ip_count; if (answer_cap) answer_buf[0] = '\0'; return 0; }
int tailrtc_renegotiate_offer(tailrtc_t *rtc, const char *offer_sdp, const char *const *host_ips, size_t host_ip_count, char *answer_buf, size_t answer_cap) { (void)rtc; (void)offer_sdp; (void)host_ips; (void)host_ip_count; (void)answer_buf; (void)answer_cap; return -1; }
void tailrtc_set_bitrate_limits(tailrtc_t *rtc, uint32_t min_bps, uint32_t max_bps) { (void)rtc; (void)min_bps; (void)max_bps; }
void tailrtc_set_preferred_codec(tailrtc_t *rtc, const char *codec) { (void)rtc; (void)codec; }
tr_capture_backend_t tr_capture_detect_backend(void) { return (tr_capture_backend_t)0; }
int tr_capture_ensure_headless(int width, int height, int fps, float scale, char *out_name, size_t out_cap, bool *out_created) { (void)width; (void)height; (void)fps; (void)scale; (void)out_name; (void)out_cap; (void)out_created; return -1; }
struct tr_portal_session *tr_capture_get_portal_session(tr_capture_t *cap) { (void)cap; return NULL; }
int tr_capture_list_displays(tr_display_t *out, int max_out) { (void)max_out; memset(out, 0, sizeof(*out)); snprintf(out->id, sizeof(out->id), "d1"); return 1; }
int tr_capture_remove_headless(const char *name) { (void)name; return -1; }
void tr_capture_set_fps(tr_capture_t *cap, int fps) { (void)cap; (void)fps; }
int tr_capture_start(tr_capture_t *cap) { (void)cap; return -1; }
const tr_curl_api_t *tr_curl_get(void) { return NULL; }
size_t tr_curl_write_buf_cb(char *ptr, size_t size, size_t nmemb, void *userdata) { (void)ptr; (void)size; (void)nmemb; (void)userdata; return 0; }
bool tr_encoder_supports_hevc(void) { return false; }
bool tr_host_detach_session_locked(tr_host_t *host, tr_session_t *s) { (void)host; (void)s; return false; }
bool tr_host_generate_random_hex(char *out, size_t nbytes) { memset(out, 'a', nbytes * 2u); out[nbytes * 2u] = '\0'; return true; }
void tr_host_get_caller_ip(const tr_host_t *host, const tailhttp_req_t *req, bool is_direct_req, char *out, size_t cap) { (void)host; (void)req; (void)is_direct_req; snprintf(out, cap, "100.64.0.2"); }
bool tr_host_is_local_request(const tr_host_t *host, const tailhttp_req_t *req, bool is_direct_req) { (void)host; (void)req; (void)is_direct_req; return false; }
void tr_host_reap_stale_sessions(tr_host_t *host) { (void)host; }
bool tr_host_update_idle_state_locked(tr_host_t *host) { (void)host; return false; }
void tr_host_wake_reaper(tr_host_t *host) { (void)host; }
void tr_host_write_display_json(tr_jb_t *jb, const tr_display_t *d) { (void)jb; (void)d; }
tr_input_t *tr_input_create_for_display(const char *display_id) { (void)display_id; return NULL; }
void tr_input_set_output(tr_input_t *in, const char *display_id) { (void)in; (void)display_id; }
tr_portal_vdisp_caps_t tr_portal_detect_vdisp_caps(void) { return (tr_portal_vdisp_caps_t){0}; }
int tr_tailscale_iface_priority(const char *ifname, const char *ip) { (void)ifname; (void)ip; return 2; }
int tr_tailscale_query(tr_ts_status_t *out, uint16_t https_port) { (void)out; (void)https_port; return -1; }
bool tr_tailscale_peer_network_path(const tr_ts_status_t *st, const char *peer_ip, char *out, size_t out_cap) { (void)st; (void)peer_ip; (void)out; (void)out_cap; return false; }

typedef struct {
    const char *fields; /* appended to the JSON body */
    bool offer_steady;
    int stream_calls;    /* 0 when /stream must leave the pacing alone */
    bool stream_steady;
} steady_case_t;

static void set_post(tailhttp_req_t *req, const char *path, char *body) {
    memset(req, 0, sizeof(*req));
    snprintf(req->method, sizeof(req->method), "POST");
    snprintf(req->path, sizeof(req->path), "%s", path);
    req->body = body;
    req->body_len = strlen(body);
}

static int test_steady_routes(void) {
    static const steady_case_t cases[] = {
        { "", false, 0, false },
        { ",\"steady\":true", true, 1, true },
        { ",\"steady\":false", false, 1, false },
        { ",\"steady\":1", false, 0, false },
        { ",\"steady\":\"true\"", false, 0, false },
        { ",\"steady\":null,\"preset\":\"game_720p30\"", true, 1, true },
        { ",\"preset\":\"game_720p60\"", true, 1, true },
        { ",\"preset\":\"saver\"", false, 1, false },
        { ",\"preset\":\"native\",\"steady\":true", true, 1, true },
        { ",\"preset\":\"game_720p60\",\"steady\":false", false, 1, false },
    };
    static tr_host_t host;
    pthread_mutex_init(&host.mu, NULL);
    pthread_mutex_init(&host.vdisp_mu, NULL);
    host.cfg.allow_local_offer = true;
    tr_session_t *s = calloc(1, sizeof(*s));
    CHECK(s != NULL);
    pthread_mutex_init(&s->media_mu, NULL);
    snprintf(s->id, sizeof(s->id), "abc");
    snprintf(s->owner, sizeof(s->owner), "100.64.0.2");
    s->cap = (tr_capture_t *)&g_dummy_pad;
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        const steady_case_t *c = &cases[i];
        char body[256];
        tailhttp_req_t req;
        snprintf(body, sizeof(body), "{\"sdp\":\"v=0\",\"displayID\":\"d1\"%s}", c->fields);
        set_post(&req, "/api/offer", body);
        reset_rec();
        host.sessions[0] = NULL;
        tr_host_handle_offer(&host, NULL, &req, false, 0, NULL);
        CHECK(g_rec.http_status == 500 && g_rec.steady_calls == 1);
        CHECK(g_rec.steady == c->offer_steady);

        snprintf(body, sizeof(body), "{\"x\":0%s}", c->fields);
        set_post(&req, "/api/sessions/abc/stream", body);
        reset_rec();
        host.sessions[0] = s;
        s->steady_fps = !c->stream_steady;
        tr_host_handle_session_routes(&host, NULL, &req, false);
        CHECK(g_rec.http_status == 200 && g_rec.steady_calls == c->stream_calls);
        CHECK(s->steady_fps == (c->stream_calls ? c->stream_steady : !c->stream_steady));
        CHECK(!c->stream_calls || g_rec.steady == c->stream_steady);
    }
    pthread_mutex_destroy(&s->media_mu);
    free(s);
    return 0;
}

static void write_le16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v & 0xffu);
    p[1] = (uint8_t)((v >> 8) & 0xffu);
}

static void write_le_f32(uint8_t *p, float v) {
    uint32_t u = 0;
    memcpy(&u, &v, sizeof(u));
    p[0] = (uint8_t)(u & 0xffu);
    p[1] = (uint8_t)((u >> 8) & 0xffu);
    p[2] = (uint8_t)((u >> 16) & 0xffu);
    p[3] = (uint8_t)((u >> 24) & 0xffu);
}

int main(void) {
    tr_session_t s;
    memset(&s, 0, sizeof(s));
    pthread_mutex_init(&s.media_mu, NULL);
    pthread_mutex_init(&s.gamepad_mu, NULL);
    int dummy_rtc = 1;
    int dummy_input = 1;
    int dummy_cap = 1;
    s.rtc = (tailrtc_t *)&dummy_rtc;
    s.input = (tr_input_t *)&dummy_input;
    s.cap = (tr_capture_t *)&dummy_cap;

    reset_rec();
    tr_host_media_on_datachannel_open(&s, "input");
    CHECK(g_rec.binary_calls == 1);
    CHECK(g_rec.binary_len == 2);
    CHECK(g_rec.binary_buf[0] == 0x10u);
    CHECK(g_rec.binary_buf[1] == 0x00u);
    CHECK(g_rec.text_dc_calls == 0);

    reset_rec();
    atomic_store(&s.codec_mismatch, true);
    tr_host_media_on_datachannel_open(&s, "input");
    CHECK(g_rec.binary_calls == 1);
    CHECK(g_rec.binary_buf[0] == 0x10u && g_rec.binary_buf[1] == 0x00u);
    CHECK(g_rec.text_dc_calls == 1);
    CHECK(strcmp(g_rec.text_dc_buf, "display-configuration-changed") == 0);

    reset_rec();
    const char *utf8 = "hello \xE4\xB8\x96\xE7\x95\x8C";
    uint16_t ulen = (uint16_t)strlen(utf8);
    uint8_t text_frame[64];
    text_frame[0] = 0x07u;
    write_le16(text_frame + 1, ulen);
    memcpy(text_frame + 3, utf8, ulen);
    tr_host_media_on_datachannel_message(&s, text_frame, 3u + ulen);
    CHECK(g_rec.text_calls == 1);
    CHECK(strcmp(g_rec.text_buf, utf8) == 0);

    reset_rec();
    uint8_t big_frame[3 + 600];
    big_frame[0] = 0x07u;
    write_le16(big_frame + 1, 600u);
    memset(big_frame + 3, 'A', 600u);
    tr_host_media_on_datachannel_message(&s, big_frame, sizeof(big_frame));
    CHECK(g_rec.text_calls == 1);
    CHECK(g_rec.text_len == 600u);
    CHECK(g_rec.text_buf[0] == 'A' && g_rec.text_buf[599] == 'A' && g_rec.text_buf[600] == '\0');

    reset_rec();
    uint8_t nul_text[6] = { 0x07u, 3u, 0u, 'A', 0x00u, 'B' };
    tr_host_media_on_datachannel_message(&s, nul_text, sizeof(nul_text));
    CHECK(g_rec.text_calls == 1);
    CHECK(strcmp(g_rec.text_buf, "AB") == 0);

    reset_rec();
    uint8_t trunc_text[5] = { 0x07u, 10u, 0u, 'a', 'b' };
    tr_host_media_on_datachannel_message(&s, trunc_text, sizeof(trunc_text));
    CHECK(g_rec.text_calls == 0);

    reset_rec();
    uint8_t mag[11];
    mag[0] = 0x08u;
    mag[1] = 1u;
    mag[2] = 0x01u;
    write_le16(mag + 3, 32768u);
    write_le16(mag + 5, 65535u);
    write_le_f32(mag + 7, 0.25f);
    tr_host_media_on_datachannel_message(&s, mag, sizeof(mag));
    CHECK(g_rec.magnify_calls == 1);
    CHECK(g_rec.magnify_phase == TR_MAGNIFY_CHANGE);
    CHECK(g_rec.magnify_has_pos == true);
    CHECK(fabs(g_rec.magnify_x - (32768.0 / 65535.0)) < 1e-6);
    CHECK(fabs(g_rec.magnify_y - 1.0) < 1e-6);
    CHECK(fabs(g_rec.magnify_amount - 0.25) < 1e-6);

    reset_rec();
    mag[1] = 2u;
    mag[2] = 0x00u;
    write_le_f32(mag + 7, NAN);
    tr_host_media_on_datachannel_message(&s, mag, sizeof(mag));
    CHECK(g_rec.magnify_calls == 1);
    CHECK(g_rec.magnify_phase == TR_MAGNIFY_END);
    CHECK(g_rec.magnify_has_pos == false);
    CHECK(g_rec.magnify_amount == 0.0);

    reset_rec();
    mag[1] = 3u;
    tr_host_media_on_datachannel_message(&s, mag, sizeof(mag));
    CHECK(g_rec.magnify_calls == 0);

    reset_rec();
    const char *legacy_json[] = {
        "{\"type\":\"pointer\",\"action\":\"down\",\"x\":0.5,\"y\":0.5,\"button\":0}",
        "{\"type\":\"key\",\"action\":\"down\",\"code\":\"KeyA\",\"modifiers\":0}",
        "{\"type\":\"text\",\"text\":\"legacy\"}",
        "{\"type\":\"magnify\",\"phase\":\"begin\",\"amount\":0.1}",
    };
    for (size_t i = 0; i < sizeof(legacy_json) / sizeof(legacy_json[0]); ++i) {
        tr_host_media_on_datachannel_message(
            &s, (const uint8_t *)legacy_json[i], strlen(legacy_json[i]));
    }
    CHECK(g_rec.mouse_move_calls == 0);
    CHECK(g_rec.mouse_button_calls == 0);
    CHECK(g_rec.key_calls == 0);
    CHECK(g_rec.text_calls == 0);
    CHECK(g_rec.magnify_calls == 0);

    reset_rec();
    atomic_store(&s.force_idr, false);
    tr_host_media_on_datachannel_message(&s, (const uint8_t *)"request-keyframe", 16);
    CHECK(atomic_load(&s.force_idr) == true);
    CHECK(g_rec.settle_calls == 1);

    reset_rec();
    const uint8_t pad_connect[2] = { 0x20u, 1u };
    const uint8_t pad_disconnect[1] = { 0x22u };
    uint8_t pad_state[17] = { 0x21u, 7u, 0u, 0u, 0u, 1u, 0u };

    tr_host_media_on_datachannel_message(&s, pad_state, sizeof(pad_state));
    CHECK(g_rec.pad_update_calls == 0); /* no pad yet */

    tr_host_media_on_datachannel_message(&s, pad_connect, sizeof(pad_connect));
    CHECK(g_rec.pad_create_calls == 1 && g_rec.pad_type == GD_GAMEPAD_XBOX);
    CHECK(s.gamepad != NULL);
    tr_host_media_on_datachannel_message(&s, pad_state, sizeof(pad_state));
    CHECK(g_rec.pad_update_calls == 1 && g_rec.pad_state.buttons == 1u);
    CHECK(s.gamepad_seq == 7u);

    tr_host_media_on_datachannel_message(&s, pad_state, sizeof(pad_state));
    pad_state[1] = 6u;
    tr_host_media_on_datachannel_message(&s, pad_state, sizeof(pad_state));
    pad_state[1] = 8u;
    tr_host_media_on_datachannel_message(&s, pad_state, sizeof(pad_state) - 1u);
    CHECK(g_rec.pad_update_calls == 1); /* stale and short messages */

    const uint8_t pad_reconnect[2] = { 0x20u, 2u };
    tr_host_media_on_datachannel_message(&s, pad_reconnect, sizeof(pad_reconnect));
    CHECK(g_rec.pad_destroy_calls == 1 && g_rec.pad_create_calls == 2);
    CHECK(g_rec.pad_type == GD_GAMEPAD_PLAYSTATION && s.gamepad_seq == 0u);
    pad_state[1] = 1u;
    tr_host_media_on_datachannel_message(&s, pad_state, sizeof(pad_state));
    CHECK(g_rec.pad_update_calls == 2);

    const uint8_t pad_unknown_type[2] = { 0x20u, 3u };
    const uint8_t pad_unknown_op[1] = { 0x23u };
    tr_host_media_on_datachannel_message(&s, pad_unknown_type, sizeof(pad_unknown_type));
    tr_host_media_on_datachannel_message(&s, pad_unknown_op, sizeof(pad_unknown_op));
    tr_host_media_on_datachannel_message(&s, pad_connect, 1u);
    CHECK(g_rec.pad_create_calls == 2 && g_rec.pad_destroy_calls == 1);

    tr_host_media_on_datachannel_message(&s, pad_disconnect, sizeof(pad_disconnect));
    CHECK(g_rec.pad_destroy_calls == 2 && s.gamepad == NULL);
    tr_host_media_on_datachannel_message(&s, pad_disconnect, sizeof(pad_disconnect));
    CHECK(g_rec.pad_destroy_calls == 2);
    atomic_store(&s.tearing_down, true);
    tr_host_media_on_datachannel_message(&s, pad_connect, sizeof(pad_connect));
    CHECK(g_rec.pad_create_calls == 2 && s.gamepad == NULL);
    CHECK(g_rec.key_calls == 0 && g_rec.mouse_move_calls == 0);

    pthread_mutex_destroy(&s.gamepad_mu);
    pthread_mutex_destroy(&s.media_mu);
    if (test_steady_routes() != 0) return 1;
    puts("test_host_media_wire: all checks passed");
    return 0;
}
