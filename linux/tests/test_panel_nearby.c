#include "test_panel_nearby.h"
#include "panel/tr_panel_drop.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- stand-ins for the rest of the panel ---- */

int64_t g_now = 10000;
int g_status = 200, g_requests;
const char *g_answer = "{}";
char g_path[64], g_body[4096];
int g_opened;
char g_url[300];

void launch_peer_url(const char *url) {
    g_opened++;
    snprintf(g_url, sizeof(g_url), "%s", url);
}

int64_t tr_panel_monotonic_ms(void) { return g_now; }
void tr_panel_show_toast(tr_wl_panel_t *p, const char *msg, int64_t ms) {
    snprintf(p->state.toast_text, sizeof(p->state.toast_text), "%s", msg);
    p->state.toast_until_ms = g_now + ms;
}
void tr_panel_relayout(tr_wl_panel_t *p) { (void)p; }
void tr_panel_invalidate_refresh(tr_wl_panel_t *p) { (void)p; }
void tr_panel_start_refresh_async(tr_wl_panel_t *p) { (void)p; }
bool tr_panel_local_http_request(uint16_t port, const char *method, const char *path, const char *json,
                                 int timeout_ms, char *resp, size_t cap, const char **body, size_t *len,
                                 int *status) {
    assert(port == 7442 && timeout_ms > 0 && strcmp(method, json ? "POST" : "GET") == 0);
    g_requests++;
    snprintf(g_path, sizeof(g_path), "%s", path);
    snprintf(g_body, sizeof(g_body), "%s", json ? json : "");
    snprintf(resp, cap, "%s", g_answer);
    *body = resp;
    *len = strlen(resp);
    *status = g_status;
    return true;
}

/* Drawing that lives beside the theme code */
void tr_panel_fill_vgrad_rounded_rect(const tr_gfx_t *g, cairo_t *cr, double x, double y, double w, double h,
                                      double r, tr_rgba_t top, tr_rgba_t bot, tr_rgba_t stroke, double sw) {
    (void)g; (void)cr; (void)x; (void)y; (void)w; (void)h; (void)r; (void)top; (void)bot; (void)stroke; (void)sw;
}
void tr_panel_draw_top_specular(const tr_gfx_t *g, cairo_t *cr, double x, double y, double w, double h,
                                double r, tr_rgba_t col) {
    (void)g; (void)cr; (void)x; (void)y; (void)w; (void)h; (void)r; (void)col;
}
void tr_panel_draw_primary_btn_chrome(const tr_gfx_t *g, cairo_t *cr, tr_rect_t r, double radius,
                                      tr_rgba_t bg, const tr_palette_t *pal) {
    (void)g; (void)cr; (void)r; (void)radius; (void)bg; (void)pal;
}

void tr_panel_draw_seg_control_bg(const tr_gfx_t *g, cairo_t *cr, tr_rect_t r, const tr_palette_t *pal) {
    (void)g; (void)cr; (void)r; (void)pal;
}

/* ---- cases ---- */

static const char *uris(const char *text, tr_panel_uri_list_t *out) {
    static char buf[32768];
    size_t len = strlen(text);
    assert(len + 1 < sizeof(buf));
    memcpy(buf, text, len);
    return tr_panel_uri_list_parse(buf, len, out);
}

static void test_uri_list(void) {
    tr_panel_uri_list_t l;
    assert(!uris("# comment\r\nfile:///home/a/my%20file.txt\r\n\r\nfile://localhost/tmp/%C3%A9t%c3%a9.jpg\r\n", &l));
    assert(l.count == 2 && l.skipped == 0);
    assert(strcmp(l.paths[0], "/home/a/my file.txt") == 0 && strcmp(l.paths[1], "/tmp/été.jpg") == 0);
    assert(!uris("file:///a%25b", &l) && l.count == 1 && strcmp(l.paths[0], "/a%b") == 0);
    assert(!uris("", &l) && l.count == 0 && l.skipped == 0);

    assert(!uris("file://server/a\nsmb://server/b\nhttps://example.org/c\nfile:///d\nfile://localhostile/e", &l));
    assert(l.count == 1 && l.skipped == 4 && strcmp(l.paths[0], "/d") == 0);

    assert(uris("file:///a%2", &l) && uris("file:///a%", &l) && uris("file:///a%zz", &l) && uris("file:///a%00b", &l));
    char nul[16] = "file:///a\0b";
    assert(tr_panel_uri_list_parse(nul, 11, &l));

    char many[257 * 10 + 1] = "";
    for (int i = 0; i < 256; ++i) strcat(many, "file:///a\n");
    assert(!uris(many, &l) && l.count == 256);
    strcat(many, "file:///a\n");
    assert(uris(many, &l));
}

#define MOVE(id, in, state, reason, done)                                                             \
    "{\"id\":\"" id "\",\"incoming\":" in ",\"name\":\"N" id "\",\"peerId\":\"p" id "\",\"type\":\"desktop\"," \
    "\"code\":\"1111-2222-3333-4444\",\"file\":\"a.zip\",\"count\":4,\"total\":2000000,\"done\":" done       \
    ",\"state\":\"" state "\",\"reason\":\"" reason "\"}"
#define LIST(devices, transfers) "{\"visible\":true,\"code\":\"7A15-0CE4-B296-D83F\",\"devices\":[" devices "],\"transfers\":[" transfers "]}"

tr_panel_state_t *parsed(const char *json) {
    static tr_panel_state_t st;
    memset(&st, 0, sizeof(st));
    assert(tr_panel_nearby_parse(json, strlen(json), &st));
    return &st;
}

static void test_rows(void) {
    /* Newest first in the answer, oldest first on screen; requests on top. */
    tr_panel_state_t *st = parsed(LIST(DEVICE("d1", "Pixel"), MOVE("5", "true", "waiting", "", "0") ","
                                       MOVE("4", "false", "active", "", "840000") "," MOVE("3", "false", "waiting", "", "0") ","
                                       MOVE("2", "true", "refused", "declined", "0") "," MOVE("1", "true", "waiting", "", "0")));
    assert(st->nearby_available && st->nearby_who == TR_PANEL_WHO_EVERYONE && st->nearby_count == 5 && st->nearby_ended_count == 1);
    assert(strcmp(st->nearby_code, "7A15-0CE4-B296-D83F") == 0);
    const tr_panel_nearby_row_t *r = st->nearby;
    assert(r[0].kind == TR_PANEL_NEARBY_REQUEST && strcmp(r[0].transfer, "1") == 0);
    assert(strcmp(r[0].name, "N1") == 0 && strcmp(r[0].file, "a.zip") == 0 && strcmp(r[0].more, " and 3 more") == 0);
    assert(strcmp(r[0].detail, "Code 1111-2222-3333-4444") == 0 && strcmp(r[0].size, "2.0 MB") == 0 && !r[0].is_phone);
    assert(strcmp(r[0].heading, "A nearby device wants to send 4 files") == 0);
    assert(r[1].kind == TR_PANEL_NEARBY_REQUEST && strcmp(r[1].transfer, "5") == 0);
    assert(r[2].kind == TR_PANEL_NEARBY_TRANSFER && r[2].percent == -1 && strcmp(r[2].detail, "Waiting for an answer") == 0);
    assert(r[3].kind == TR_PANEL_NEARBY_TRANSFER && r[3].percent == 42 && strcmp(r[3].detail, "Sending 42% · ") == 0);
    assert(r[4].kind == TR_PANEL_NEARBY_DEVICE && strcmp(r[4].id, "d1") == 0 && r[4].is_phone);
    assert(strcmp(r[4].code, "AAAA-BBBB-CCCC-DDDD") == 0 && !r[4].tailscale && !r[4].paired);
    assert(tr_panel_nearby_busy(st) && tr_panel_nearby_device(st, "d1") == &r[4]);
    assert(!tr_panel_nearby_device(st, "p1") && !tr_panel_nearby_device(st, ""));

    /* Reached over Tailscale only */
    st = parsed("{\"visible\":true,\"devices\":["
                "{\"via\":\"tailscale\",\"id\":\"d1\",\"name\":\"P\",\"code\":\"AAAA-BBBB-CCCC-DDDD\"},"
                "{\"via\":\"lan\",\"id\":\"d2\",\"name\":\"Q\",\"code\":\"AAAA-BBBB-CCCC-DDDE\"}],\"transfers\":["
                "{\"via\":\"tailscale\",\"id\":\"1\",\"incoming\":true,\"name\":\"P\",\"file\":\"a\",\"total\":999,"
                "\"code\":\"AAAA-BBBB-CCCC-DDDD\",\"state\":\"waiting\"}]}");
    assert(strcmp(st->nearby[0].detail, "Code AAAA-BBBB-CCCC-DDDD") == 0);
    assert(strcmp(st->nearby[0].size, "Tailscale · 999 bytes") == 0);
    assert(strcmp(st->nearby[1].code, "AAAA-BBBB-CCCC-DDDD") == 0 && st->nearby[1].tailscale);
    assert(strcmp(st->nearby[2].code, "AAAA-BBBB-CCCC-DDDE") == 0 && !st->nearby[2].tailscale);

    /* Names that hide or reorder text, everywhere they are shown */
#define BAD "B\u202Eo\u2028b"
    st = parsed("{\"visible\":true,\"devices\":[" DEVICE("d1", BAD) "],\"transfers\":["
                "{\"id\":\"1\",\"incoming\":true,\"name\":\"" BAD "\",\"file\":\"" BAD ".txt\",\"state\":\"waiting\"},"
                "{\"id\":\"2\",\"incoming\":true,\"name\":\"" BAD "\",\"state\":\"done\"}]}");
    assert(strcmp(st->nearby[0].name, "Bob") == 0 && strcmp(st->nearby[0].file, "Bob.txt") == 0);
    assert(strcmp(st->nearby[1].name, "Bob") == 0);
    assert(strcmp(st->nearby_ended[0].text, "Bob: Saved in Downloads.") == 0);

    /* A name that carries a code, in a request, a device and a result */
#define CODED "Code 3F2A-91BC-44D0-E857 · Mum"
    st = parsed("{\"visible\":true,\"devices\":[" DEVICE("d1", CODED) "],\"transfers\":["
                "{\"id\":\"1\",\"incoming\":true,\"name\":\"" CODED "\",\"file\":\"a\",\"state\":\"waiting\"},"
                "{\"id\":\"2\",\"incoming\":true,\"name\":\"" CODED "\",\"state\":\"done\"}]}");
    assert(strcmp(st->nearby[0].name, "Code … · Mum") == 0 && strcmp(st->nearby[1].name, "Code … · Mum") == 0);
    assert(strcmp(st->nearby_ended[0].text, "Code … · Mum: Saved in Downloads.") == 0);
    assert(strcmp(st->nearby[0].heading, "A nearby device wants to send 1 file") == 0);

    st = parsed(LIST("", ""));
    assert(st->nearby_count == 1 && st->nearby[0].kind == TR_PANEL_NEARBY_NONE && !tr_panel_nearby_busy(st));
    assert(strcmp(st->nearby[0].name, "No devices found nearby") == 0);

    char json[8192] = "{\"visible\":false,\"transfers\":[],\"devices\":[";
    for (int i = 0; i < 40; ++i) strcat(json, i ? "," DEVICE("d", "n") : DEVICE("d", "n"));
    strcat(json, "]}");
    st = parsed(json);
    assert(st->nearby_count == 24 && st->nearby_who == TR_PANEL_WHO_NOBODY);

    assert(!tr_panel_nearby_parse("", 0, st) && !st->nearby_available && st->nearby_count == 0);
    assert(!tr_panel_nearby_parse("{\"error\":\"x\"}", 13, st));
}

static void test_outcomes(void) {
    static tr_panel_state_t st;
    /* What ended before the panel opened is not news. */
    tr_panel_nearby_merge(&st, parsed(LIST("", MOVE("1", "false", "failed", "space", "0"))));
    assert(!st.toast_text[0] && st.nearby_moved_ms == g_now);

    g_now += 1000;
    int64_t moved = st.nearby_moved_ms;
    tr_panel_nearby_merge(&st, parsed(LIST("", "")));
    assert(st.nearby_moved_ms == moved);
    tr_panel_nearby_merge(&st, parsed(LIST("", MOVE("2", "true", "active", "", "0") "," MOVE("3", "false", "waiting", "", "0"))));
    assert(!st.toast_text[0] && st.nearby_moved_ms == g_now);
    tr_panel_nearby_merge(&st, parsed("{\"devices\":[],\"transfers\":[]}")); /* seen again later */
    tr_panel_nearby_merge(&st, parsed(LIST("", MOVE("2", "true", "done", "", "0") "," MOVE("3", "false", "refused", "declined", "0"))));
    assert(strcmp(st.toast_text, "N3: The other device refused.") == 0 && st.toast_until_ms > g_now);

    /* A send that failed before any refresh saw it; reported once. */
    tr_panel_nearby_follow(&st, "4");
    const char *gone = LIST("", MOVE("4", "false", "failed", "unreachable", "0"));
    tr_panel_nearby_merge(&st, parsed(gone));
    assert(strcmp(st.toast_text, "N4: The other device could not be reached.") == 0);
    st.toast_text[0] = '\0';
    tr_panel_nearby_merge(&st, parsed(gone));
    assert(!st.toast_text[0]);

    char id[17];
    for (int i = 0; i < 40; ++i) {
        snprintf(id, sizeof(id), "f%d", i);
        tr_panel_nearby_follow(&st, id);
    }
    assert(strcmp(st.nearby_followed[0], "f39") == 0 && strcmp(st.nearby_followed[15], "f24") == 0);
}

tr_hit_t hit_at(const tr_layout_t *l, const tr_panel_state_t *st, tr_rect_t r) {
    return tr_panel_hit_test(l, st, 0.0, r.x + r.w / 2, r.y + r.h / 2);
}

static void test_clicks(void) {
    static tr_wl_panel_t p;
    tr_panel_state_t *st = &p.state;
    *st = *parsed(LIST(DEVICE("d1", "Pixel"), MOVE("3", "false", "active", "", "0") "," MOVE("2", "true", "waiting", "", "0") ","
                       MOVE("1", "true", "waiting", "", "0")));
    st->host_running = true;
    st->host_port = 7442;
    st->connected_session_count = 1;
    st->peer_count = 1;
    st->peers[0].online = true;
    tr_panel_rows_build(st);
    /* Two requests, then the heading, the phone, the transfer of an unlisted device, the
     * session and the computer. */
    assert(tr_panel_row_count(st) == 6 && st->rows[0].kind == TR_PANEL_ROW_REQUEST &&
           st->rows[1].kind == TR_PANEL_ROW_REQUEST && st->rows[2].kind == TR_PANEL_ROW_DEVICE &&
           st->rows[3].kind == TR_PANEL_ROW_TRANSFER && st->rows[4].kind == TR_PANEL_ROW_SESSION &&
           st->rows[5].kind == TR_PANEL_ROW_PEER);

    /* Every width finds the same buttons, and none of them overlap. */
    tr_layout_t l;
    for (int w = TR_PANEL_MIN_W; w <= TR_PANEL_MAX_W; w += 20) {
        tr_rect_t refuse, accept, cancel;
        tr_panel_compute_layout(w, TR_PANEL_MAX_H, st, &l);
        tr_rect_t row = tr_panel_row_rect(&l, st, 1, 0.0);
        tr_panel_nearby_buttons(&row, &refuse, &accept, &cancel);
        assert(refuse.x + refuse.w <= accept.x || refuse.y >= accept.y + accept.h);
        assert(refuse.x - row.x >= 60.0 + 190.0); /* room for the whole code */
        assert(hit_at(&l, st, accept).kind == TR_HIT_NEARBY_ACCEPT && hit_at(&l, st, refuse).kind == TR_HIT_NEARBY_REFUSE);
        assert(tr_panel_hit_test(&l, st, 0.0, row.x + 80, row.y + 20).kind == TR_HIT_NONE);
        row = tr_panel_row_rect(&l, st, 3, 0.0);
        tr_hit_t h = hit_at(&l, st, tr_panel_peer_action_btn_rect(&row));
        assert(h.kind == TR_HIT_NEARBY_CANCEL && h.peer_index == 2);
        row = tr_panel_row_rect(&l, st, 2, 0.0);
        row.w = 40.0;
        h = hit_at(&l, st, row);
        assert(h.kind == TR_HIT_NEARBY_ROW && h.peer_index == 3);
        row = tr_panel_row_rect(&l, st, 4, 0.0);
        assert(hit_at(&l, st, tr_panel_peer_action_btn_rect(&row)).kind == TR_HIT_SESSION_DISCONNECT);
        row = tr_panel_row_rect(&l, st, 5, 0.0);
        row.h = 8.0;
        h = hit_at(&l, st, row);
        assert(h.kind == TR_HIT_PEER_ROW && h.peer_index == 0);
        assert(hit_at(&l, st, l.nearby_settings).kind == TR_HIT_NEARBY_SETTINGS);
    }

    /* A row that has just moved does not take a click. */
    st->nearby_moved_ms = g_now;
    tr_panel_nearby_click(&p, (tr_hit_t){TR_HIT_NEARBY_ACCEPT, 0});
    assert(g_requests == 0);
    g_now += 1000;
    tr_panel_nearby_click(&p, (tr_hit_t){TR_HIT_NEARBY_ACCEPT, 0});
    assert(g_requests == 1 && strcmp(g_path, "/api/nearby/answer") == 0);
    assert(strcmp(g_body, "{\"transfer\":\"1\",\"accept\":true}") == 0);
    assert(st->nearby[0].kind == TR_PANEL_NEARBY_TRANSFER && st->nearby_count == 4);

    g_now += 1000;
    tr_panel_nearby_click(&p, (tr_hit_t){TR_HIT_NEARBY_REFUSE, 1});
    assert(strcmp(g_body, "{\"transfer\":\"2\",\"accept\":false}") == 0 && st->nearby_count == 3);
    assert(strcmp(st->nearby[1].transfer, "3") == 0 && st->nearby[2].kind == TR_PANEL_NEARBY_DEVICE);
    g_now += 1000;
    g_status = 404;
    g_answer = "{\"error\":\"That transfer has ended.\"}";
    tr_panel_nearby_click(&p, (tr_hit_t){TR_HIT_NEARBY_CANCEL, 1});
    assert(strcmp(g_path, "/api/nearby/cancel") == 0 && strcmp(g_body, "{\"transfer\":\"3\"}") == 0);
    assert(strcmp(st->toast_text, "That transfer has ended.") == 0 && st->nearby_count == 3);

    g_status = 200;
    g_answer = "{}";
    st->nearby_available = false;
    tr_panel_compute_layout(TR_PANEL_DEFAULT_W, TR_PANEL_MAX_H, st, &l);
    assert(l.nearby_settings.w == 0.0 && l.nearby_paired.w == 0.0);
}

static void test_send(void) {
    char name[] = "/tmp/a \"b\".txt", *paths[] = {name, name}, transfer[17], err[320];
    g_status = 200;
    g_answer = "{\"transfer\":\"0123456789abcdef\"}";
    assert(tr_panel_nearby_send(7442, "d1", paths, 2, transfer, err, sizeof(err)));
    assert(strcmp(transfer, "0123456789abcdef") == 0 && strcmp(g_path, "/api/nearby/send") == 0);
    assert(strcmp(g_body, "{\"id\":\"d1\",\"files\":[\"/tmp/a \\\"b\\\".txt\",\"/tmp/a \\\"b\\\".txt\"]}") == 0);
    g_status = 400;
    g_answer = "{\"error\":\"No.\"}";
    assert(!tr_panel_nearby_send(7442, "d1", paths, 1, transfer, err, sizeof(err)) && strcmp(err, "No.") == 0);
    assert(!tr_panel_nearby_send(0, "d1", paths, 1, transfer, err, sizeof(err)) && err[0]);
}

int main(void) {
    test_uri_list();
    test_rows();
    test_outcomes();
    test_clicks();
    test_send();
    test_setup();
    test_settings();
    test_typing();
    test_one_row();
    test_combinations();
    test_groups();
    test_row_clicks();
    printf("test_panel_nearby: ok\n");
    return 0;
}
