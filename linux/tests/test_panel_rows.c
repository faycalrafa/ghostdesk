#include "test_panel_nearby.h"
#include "panel/tr_panel_hub.h"

#include <stdio.h>
#include <string.h>
#include <unistd.h>

/* One row per device */

static tr_wl_panel_t g_p;
#define ST (&g_p.state)

#define ID "5c08e2f16b7a90d45c08e2f16b7a90d4"
#define OTHER "b41d77e09a52c3f8b41d77e09a52c3f8"
#define ADDRESS "100.101.2.3"
#define TICKET "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"

/* A device that is ours or somebody's, a phone or a computer */
static int device(char *out, size_t cap, const char *id, const char *name, const char *user, bool phone, bool paired) {
    return snprintf(out, cap,
                    "{\"id\":\"%s\",\"name\":\"%s\",\"user\":\"%s\",\"type\":\"%s\",\"paired\":%s,"
                    "\"tailnetAddress\":\"" ADDRESS "\",\"code\":\"AAAA-BBBB-CCCC-DDDD\"}",
                    id, name, user, phone ? "phone" : "desktop", paired ? "true" : "false");
}

static void hears(const char *devices, const char *transfers, const char *more) {
    static char json[16384];
    snprintf(json, sizeof(json),
             "{\"visible\":true,\"setupDone\":true,\"account\":{\"user\":\"Faycal\"},\"devices\":[%s],\"transfers\":[%s]%s}",
             devices, transfers, more);
    tr_panel_nearby_merge(ST, parsed(json));
}

static void session(size_t i, const char *device_id, const char *ip) {
    tr_panel_session_t *s = &ST->connected_sessions[i];
    memset(s, 0, sizeof(*s));
    snprintf(s->id, sizeof(s->id), "s%zu", i);
    snprintf(s->device_id, sizeof(s->device_id), "%s", device_id);
    snprintf(s->client_ip, sizeof(s->client_ip), "%s", ip);
    snprintf(s->connection_state, sizeof(s->connection_state), "connected");
    s->width = 1920, s->height = 1200, s->fps = 60;
    ST->connected_session_count = i + 1;
}

static void computer(void) {
    ST->peer_count = 1;
    memset(&ST->peers[0], 0, sizeof(ST->peers[0]));
    snprintf(ST->peers[0].hostname, sizeof(ST->peers[0].hostname), "studio");
    snprintf(ST->peers[0].ipv4, sizeof(ST->peers[0].ipv4), ADDRESS);
    ST->peers[0].online = true;
}

static void reset(void) {
    memset(&g_p, 0, sizeof(g_p));
    g_p.keymap_fd = -1;
    ST->host_running = true;
    ST->host_port = 7442;
    g_status = 200;
    g_answer = "{}";
}

/* Rows that are a device or something of one, not headings */
static size_t listed(void) {
    size_t n = 0;
    for (size_t i = 0; i < ST->row_count; ++i) n += ST->rows[i].kind != TR_PANEL_ROW_HEADING;
    return n;
}

static const tr_panel_row_t *first(void) {
    for (size_t i = 0; i < ST->row_count; ++i) {
        if (ST->rows[i].kind != TR_PANEL_ROW_HEADING) return &ST->rows[i];
    }
    return NULL;
}

static tr_hit_t button_of_row(const tr_panel_row_t *row) {
    static tr_layout_t l;
    tr_panel_compute_layout(TR_PANEL_DEFAULT_W, TR_PANEL_MAX_H, ST, &l);
    tr_rect_t r = tr_panel_row_rect(&l, ST, (size_t)(row - ST->rows), 0.0);
    tr_rect_t btn = tr_panel_peer_action_btn_rect(&r);
    if (row->nearby >= 0) btn.x -= 36.0; /* the ⋯ button stands at the right */
    return hit_at(&l, ST, btn);
}

/* The 28 px at the right of a row, where a device has its ⋯ button */
static tr_hit_t more_of_row(const tr_panel_row_t *row) {
    static tr_layout_t l;
    tr_panel_compute_layout(TR_PANEL_DEFAULT_W, TR_PANEL_MAX_H, ST, &l);
    tr_rect_t r = tr_panel_row_rect(&l, ST, (size_t)(row - ST->rows), 0.0);
    tr_rect_t btn = tr_panel_peer_action_btn_rect(&r);
    btn.x += btn.w - 28.0;
    btn.w = 28.0;
    return hit_at(&l, ST, btn);
}

/* The owner's screenshot: a phone that controls this computer was listed twice. */
void test_one_row(void) {
    reset();
    char d[512];
    device(d, sizeof(d), ID, "Pixel 5", "Faycal", true, true);
    session(0, ID, "192.168.1.105");
    hears(d, "", "");
    assert(listed() == 1 && first()->kind == TR_PANEL_ROW_DEVICE && first()->session == 0 && first()->nearby == 0);
    assert(button_of_row(first()).kind == TR_HIT_SESSION_DISCONNECT);

    /* Away from the network and still connected: one row, under its name */
    hears("", "", ",\"pairedDevices\":[{\"id\":\"" ID "\",\"name\":\"Pixel 5\"}]");
    assert(listed() == 1 && first()->kind == TR_PANEL_ROW_SESSION && strcmp(first()->label, "Pixel 5") == 0);
    ST->connected_session_count = 0;
    tr_panel_rows_build(ST);
    assert(listed() == 1 && first()->kind == TR_PANEL_ROW_NONE);
}

#define MOVE(id) "{\"id\":\"1\",\"incoming\":false,\"peerId\":\"" id "\",\"name\":\"N\",\"file\":\"a\",\"total\":100,\"done\":42,\"state\":\"active\"}"

void test_combinations(void) {
    for (int c = 0; c < 32; ++c) {
        bool with_session = c & 1, with_transfer = c & 2, with_peer = c & 4, own = c & 8, phone = c & 16;
        reset();
        char d[512];
        device(d, sizeof(d), ID, "Thing", own ? "Faycal" : "Karim", phone, own);
        if (with_session) session(0, ID, ADDRESS);
        if (with_peer) computer();
        hears(d, with_transfer ? MOVE(ID) : "", "");
        assert(listed() == 1);
        const tr_panel_row_t *row = first();
        assert(row->kind == TR_PANEL_ROW_DEVICE && (row->session >= 0) == with_session);
        assert((row->transfer >= 0) == with_transfer && (row->peer >= 0) == with_peer);
        tr_hit_kind_t want = with_session ? TR_HIT_SESSION_DISCONNECT
                             : with_transfer ? TR_HIT_NEARBY_CANCEL
                             : phone ? TR_HIT_NEARBY_ROW
                                     : TR_HIT_NEARBY_CONNECT;
        tr_hit_t got = button_of_row(row);
        assert(got.kind == want);
        assert(more_of_row(row).kind == TR_HIT_NEARBY_MORE && more_of_row(row).peer_index == row->nearby);

        /* Files can be dropped anywhere on its row. */
        tr_layout_t l;
        tr_panel_compute_layout(TR_PANEL_DEFAULT_W, TR_PANEL_MAX_H, ST, &l);
        tr_rect_t r = tr_panel_row_rect(&l, ST, (size_t)(row - ST->rows), 0.0);
        assert(strcmp(tr_panel_rows_device_at(&l, ST, 0.0, r.y + r.h / 2), ID) == 0);
        assert(!tr_panel_rows_device_at(&l, ST, 0.0, r.y - 4.0)[0]);
    }

    /* Two phones behind one address are not joined, nor is a computer joined to either. */
    reset();
    char a[512], b[512], both[1100];
    device(a, sizeof(a), ID, "One", "Faycal", true, true);
    device(b, sizeof(b), OTHER, "Two", "Faycal", true, true);
    snprintf(both, sizeof(both), "%s,%s", a, b);
    session(0, ID, ADDRESS);
    session(1, OTHER, ADDRESS);
    computer();
    hears(both, "", "");
    assert(listed() == 3);
    size_t devices = 0;
    for (size_t i = 0; i < ST->row_count; ++i) {
        if (ST->rows[i].kind != TR_PANEL_ROW_DEVICE) continue;
        assert(ST->rows[i].session == (int)devices && ST->rows[i].peer == -1);
        devices++;
    }
    assert(devices == 2);

    /* A viewer from a Tailscale computer that is not listed shares its row. */
    reset();
    computer();
    session(0, "", ADDRESS);
    hears("", "", "");
    assert(listed() == 1 && first()->kind == TR_PANEL_ROW_PEER && first()->session == 0);
    assert(button_of_row(first()).kind == TR_HIT_SESSION_DISCONNECT);
}

static const char *heading(size_t n) {
    for (size_t i = 0; i < ST->row_count; ++i) {
        if (ST->rows[i].kind == TR_PANEL_ROW_HEADING && n-- == 0) return ST->rows[i].label;
    }
    return "";
}

void test_groups(void) {
    reset();
    char a[512], b[512], c[512], d[512], e[512], all[2600];
    device(a, sizeof(a), "d1", "Zed's", "zed", false, false);
    device(b, sizeof(b), "d2", "Mine", "Faycal", false, true);
    device(c, sizeof(c), "d3", "Bare", "", false, false);
    device(d, sizeof(d), "d4", "Anna's", "Anna", true, false);
    device(e, sizeof(e), "d5", "Anna's too", "anna", true, false);
    snprintf(all, sizeof(all), "%s,%s,%s,%s,%s", a, b, c, d, e);
    hears(all, "", ",\"access\":[{\"id\":\"7\",\"peerId\":\"d1\",\"name\":\"Zed's\",\"incoming\":true,\"state\":\"waiting\"}]");
    assert(ST->rows[0].kind == TR_PANEL_ROW_REQUEST && listed() == 6);
    assert(strcmp(heading(0), "My devices") == 0 && strcmp(heading(1), "Anna") == 0 && strcmp(heading(2), "zed") == 0);
    assert(strcmp(heading(3), "Other devices") == 0 && !heading(4)[0]);
    /* Headings are lower than the other rows, and all of them can be scrolled to. */
    assert(tr_panel_rows_height(ST) == 4.0 * TR_PANEL_HEADING_H + 6.0 * TR_PEER_ROW_H);
    tr_layout_t l;
    tr_panel_compute_layout(TR_PANEL_DEFAULT_W, TR_PANEL_MIN_H, ST, &l);
    double max = tr_panel_max_peers_scroll(&l, ST);
    tr_rect_t last = tr_panel_row_rect(&l, ST, ST->row_count - 1, max);
    assert(max > 0.0 && last.y + last.h <= l.peers_card.y + l.peers_card.h);

    /* A stranger with the own username is marked, in its row and in what it asks. */
    reset();
    device(a, sizeof(a), "d9", "Fake", "faycal", false, false);
    hears(a, "", ",\"access\":[{\"id\":\"8\",\"peerId\":\"d9\",\"name\":\"Fake\",\"user\":\"FAYCAL\",\"incoming\":true,\"state\":\"waiting\"}]");
    assert(tr_panel_rows_lookalike(ST, "d9", "faycal") && !tr_panel_rows_lookalike(ST, "d9", "zed"));
    assert(strcmp(ST->nearby[0].heading, "Not yours, but has your username") == 0);

    /* One group and no account needs no heading. */
    static char json[1024];
    snprintf(json, sizeof(json), "{\"visible\":true,\"devices\":[%s],\"transfers\":[]}", c);
    reset();
    tr_panel_nearby_merge(ST, parsed(json));
    assert(ST->row_count == 1 && !heading(0)[0]);
}

#define ACCESS(state, reason, url) \
    ",\"access\":[{\"id\":\"a1\",\"peerId\":\"" ID "\",\"incoming\":false,\"state\":\"" state "\",\"reason\":\"" reason "\",\"url\":\"" url "\"}]"

void test_row_clicks(void) {
    reset();
    char d[512];
    device(d, sizeof(d), ID, "Studio", "Faycal", false, true);
    hears(d, "", "");
    g_now += 1000;
    g_opened = 0;

    /* ⋯ asks for a ticket on a worker and opens the device's page with it. */
    g_answer = "{\"ticket\":\"" TICKET "\"}";
    tr_panel_nearby_click(&g_p, more_of_row(first()));
    for (int i = 0; i < 2000 && g_p.hub_job; ++i) {
        usleep(1000);
        tr_panel_hub_poll(&g_p);
    }
    assert(strcmp(g_path, "/api/hub/ticket") == 0 && g_opened == 1);
    assert(strcmp(g_url, "http://127.0.0.1:7442/hub/enter/" TICKET "#device=" ID) == 0);
    g_answer = "{}";
    tr_panel_nearby_click(&g_p, more_of_row(first()));
    for (int i = 0; i < 2000 && g_p.hub_job; ++i) {
        usleep(1000);
        tr_panel_hub_poll(&g_p);
    }
    assert(g_opened == 1 && strcmp(ST->toast_text, "The page could not be opened.") == 0);
    g_opened = 0;

    g_answer = "{\"access\":\"a1\"}";
    tr_panel_nearby_click(&g_p, button_of_row(first()));
    assert(strcmp(g_path, "/api/nearby/connect") == 0 && strcmp(g_body, "{\"id\":\"" ID "\"}") == 0);
    assert(button_of_row(first()).kind == TR_HIT_NEARBY_ROW && tr_panel_nearby_busy(ST)); /* Asking… */
    hears(d, "", ACCESS("waiting", "", ""));
    assert(g_opened == 0);
    hears(d, "", ACCESS("granted", "", "http://192.168.1.9:7444/t/abc"));
    hears(d, "", ACCESS("granted", "", "http://192.168.1.9:7444/t/abc"));
    assert(g_opened == 1 && strcmp(g_url, "http://192.168.1.9:7444/t/abc") == 0 && !ST->access[0].url[0]);
    g_now += 1000;
    tr_panel_nearby_click(&g_p, button_of_row(first()));
    hears(d, "", ACCESS("refused", "declined", ""));
    assert(g_opened == 1 && strcmp(ST->toast_text, "The other computer refused.") == 0);
    /* A permission given to somebody else's request opens nothing. */
    ST->asking[0].id[0] = '\0';
    hears(d, "", ACCESS("granted", "", "http://192.168.1.9:7444/t/abc"));
    assert(g_opened == 1);

    /* Allow waits until the request has stood still. */
    reset();
    hears("", "", ",\"access\":[{\"id\":\"7\",\"peerId\":\"d1\",\"name\":\"Z\",\"incoming\":true,\"state\":\"waiting\"}]");
    int before = g_requests;
    tr_panel_nearby_click(&g_p, (tr_hit_t){TR_HIT_NEARBY_ACCESS_ALLOW, 0});
    assert(g_requests == before);
    g_now += 1000;
    tr_layout_t l;
    tr_panel_compute_layout(TR_PANEL_DEFAULT_W, TR_PANEL_MAX_H, ST, &l);
    tr_rect_t r = tr_panel_row_rect(&l, ST, 0, 0.0), refuse, accept, cancel;
    tr_panel_nearby_buttons(&r, &refuse, &accept, &cancel);
    assert(hit_at(&l, ST, refuse).kind == TR_HIT_NEARBY_ACCESS_REFUSE);
    tr_panel_nearby_click(&g_p, hit_at(&l, ST, accept));
    assert(strcmp(g_path, "/api/nearby/access-answer") == 0 && strcmp(g_body, "{\"access\":\"7\",\"accept\":true}") == 0);
    assert(ST->nearby_count == 0 && ST->row_count == 0);

    /* A removed device is paired again on request. */
    reset();
    hears("{\"id\":\"d1\",\"name\":\"Old\",\"removed\":true}", "", "");
    g_now += 1000;
    g_answer = "{\"pairing\":\"p1\"}";
    tr_panel_nearby_click(&g_p, button_of_row(first()));
    assert(strcmp(g_path, "/api/nearby/pair") == 0 && strcmp(ST->pair_again, "p1") == 0);
    hears("", "", ",\"pairing\":{\"id\":\"p1\",\"state\":\"failed\",\"reason\":\"passkey\"}");
    assert(strcmp(ST->toast_text, "The other device has another passkey.") == 0 && !ST->pair_again[0]);
}
