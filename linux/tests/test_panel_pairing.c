#include "test_panel_nearby.h"

#include <dlfcn.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

/* Pairing in the panel */

static tr_wl_panel_t g_p;
#define ST (&g_p.state)

#define HOST(who, passkey, paired, pairing) \
    "{\"visible\":true,\"who\":\"" who "\",\"passkey\":" passkey ",\"code\":\"7A15-0CE4-B296-D83F\"," \
    "\"devices\":[" DEVICE("d1", "Pixel") ",{\"id\":\"d2\",\"name\":\"Mum\",\"code\":\"2222-2222-2222-2222\",\"paired\":true}]," \
    "\"transfers\":[],\"pairedDevices\":[" paired "],\"pairing\":" pairing "}"
#define PAIRED(id) "{\"id\":\"" id "\",\"name\":\"Mum\",\"code\":\"2222-2222-2222-2222\",\"type\":\"desktop\",\"since\":1}"
#define PAIRING(id, incoming, state, number, reason) \
    "{\"id\":\"" id "\",\"peerId\":\"d1\",\"name\":\"Pixel\",\"code\":\"AAAA-BBBB-CCCC-DDDD\",\"incoming\":" incoming \
    ",\"state\":\"" state "\",\"number\":\"" number "\",\"reason\":\"" reason "\"}"

/* The host's next answer reaches the panel. */
static void hears(const char *json) {
    g_now += 1000;
    tr_panel_nearby_merge(ST, parsed(json));
    g_now += 1000;
}

static void press(int button) {
    tr_layout_t l;
    tr_panel_compute_layout(TR_PANEL_MIN_W, TR_PANEL_MAX_H, ST, &l);
    for (size_t i = 0; i < l.pairing_btn_count; ++i) {
        if (l.pairing_btns[i].id != button) continue;
        tr_hit_t h = hit_at(&l, ST, l.pairing_btns[i].r);
        assert(h.kind == TR_HIT_PAIRING_BUTTON && h.peer_index == button);
        tr_panel_pairing_click(&g_p, button);
        return;
    }
    assert(!"this button is not on the sheet");
}

static bool offered(int button) {
    tr_layout_t l;
    tr_panel_compute_layout(TR_PANEL_MIN_W, TR_PANEL_MAX_H, ST, &l);
    for (size_t i = 0; i < l.pairing_btn_count; ++i) {
        if (l.pairing_btns[i].id == button) return true;
    }
    return false;
}

static bool wiped(void) {
    static const char zero[sizeof(g_p.passkey.text)];
    return !memcmp(g_p.passkey.text, zero, sizeof(zero)) && !memcmp(g_p.passkey.first, zero, sizeof(zero));
}

static void begin(const char *json) {
    memset(&g_p, 0, sizeof(g_p));
    g_p.keymap_fd = -1;
    ST->host_running = true;
    ST->host_port = 7442;
    g_status = 200;
    g_answer = "{}";
    hears(json);
}

void test_pairing(void) {
    begin(HOST("paired", "true", PAIRED("d2"), "null"));
    assert(ST->nearby_who == TR_PANEL_WHO_PAIRED && ST->nearby_passkey && ST->nearby_paired_count == 1);
    assert(ST->nearby[0].paired && strcmp(ST->nearby[0].id, "d2") == 0 && !ST->nearby[1].paired); /* paired first */
    assert(ST->pair.sheet == TR_PANEL_SHEET_NONE && !tr_panel_nearby_busy(ST));

    /* Asked from here */
    g_answer = "{\"pairing\":\"p1\"}";
    tr_panel_nearby_click(&g_p, (tr_hit_t){TR_HIT_NEARBY_PAIR, 0}); /* paired already */
    assert(ST->pair.sheet == TR_PANEL_SHEET_NONE);
    tr_panel_nearby_click(&g_p, (tr_hit_t){TR_HIT_NEARBY_PAIR, 1});
    assert(strcmp(g_path, "/api/nearby/pair") == 0 && strcmp(g_body, "{\"id\":\"d1\"}") == 0);
    assert(ST->pair.sheet == TR_PANEL_SHEET_PAIR && !offered(TR_PAIR_BTN_MATCH) && tr_panel_nearby_busy(ST));
    g_now += 1000;
    tr_panel_nearby_merge(ST, parsed(HOST("everyone", "false", "", PAIRING("p1", "false", "compare", "123 456", ""))));
    int before = g_requests;
    press(TR_PAIR_BTN_MATCH); /* it has only just appeared */
    assert(g_requests == before);
    g_now += 1000;
    press(TR_PAIR_BTN_MATCH);
    assert(strcmp(g_path, "/api/nearby/pair-answer") == 0 && strcmp(g_body, "{\"pairing\":\"p1\",\"accept\":true}") == 0);
    assert(strcmp(ST->pair.with.number, "123 456") == 0 && !offered(TR_PAIR_BTN_MATCH));
    hears(HOST("everyone", "false", PAIRED("d1"), PAIRING("p1", "false", "paired", "", "")));
    before = g_requests;
    press(TR_PAIR_BTN_CLOSE); /* nothing is left to give up */
    assert(ST->pair.sheet == TR_PANEL_SHEET_NONE && g_requests == before && !tr_panel_nearby_busy(ST));

    /* Asked by the other device: shown by itself, and not again once refused */
    hears(HOST("everyone", "false", "", PAIRING("p2", "true", "connecting", "", "")));
    assert(ST->pair.sheet == TR_PANEL_SHEET_NONE);
    hears(HOST("everyone", "false", "", PAIRING("p2", "true", "compare", "654 321", "")));
    assert(ST->pair.sheet == TR_PANEL_SHEET_PAIR && !offered(TR_PAIR_BTN_USE_PASSKEY));
    press(TR_PAIR_BTN_CLOSE);
    assert(strcmp(g_body, "{\"pairing\":\"p2\",\"accept\":false}") == 0 && ST->pair.sheet == TR_PANEL_SHEET_NONE);
    hears(HOST("everyone", "false", "", PAIRING("p2", "true", "compare", "654 321", "")));
    assert(ST->pair.sheet == TR_PANEL_SHEET_NONE);

    /* Another pairing never takes the place of the number on screen. */
    hears(HOST("everyone", "false", "", PAIRING("p3", "true", "compare", "111 111", "")));
    hears(HOST("everyone", "false", "", PAIRING("p4", "true", "compare", "222 222", "")));
    assert(strcmp(ST->pair.with.id, "p3") == 0 && strcmp(ST->pair.with.state, "failed") == 0);
    press(TR_PAIR_BTN_CLOSE);
    hears(HOST("everyone", "false", "", PAIRING("p4", "true", "compare", "222 222", "")));
    assert(strcmp(ST->pair.with.number, "222 222") == 0);
}

void test_settings(void) {
    begin(HOST("everyone", "true", PAIRED("d2") "," PAIRED("d3"), "null"));
    tr_panel_nearby_click(&g_p, (tr_hit_t){TR_HIT_NEARBY_SETTINGS, -1});
    assert(ST->pair.sheet == TR_PANEL_SHEET_SETTINGS);
    press(TR_PAIR_BTN_WHO + TR_PANEL_WHO_NOBODY);
    assert(strcmp(g_path, "/api/nearby/who") == 0 && strcmp(g_body, "{\"who\":\"nobody\"}") == 0);
    assert(ST->nearby_who == TR_PANEL_WHO_NOBODY);

    /* Removing asks once, and the question goes away with the device. */
    int before = g_requests;
    press(TR_PAIR_BTN_ROW + 1);
    assert(g_requests == before && strcmp(ST->pair.removing, "d3") == 0);
    press(TR_PAIR_BTN_KEEP);
    press(TR_PAIR_BTN_ROW + 1);
    hears(HOST("everyone", "true", PAIRED("d2"), "null"));
    assert(!ST->pair.removing[0] && !offered(TR_PAIR_BTN_CONFIRM));
    press(TR_PAIR_BTN_ROW);
    press(TR_PAIR_BTN_CONFIRM);
    assert(strcmp(g_path, "/api/nearby/unpair") == 0 && strcmp(g_body, "{\"id\":\"d2\"}") == 0);
    assert(ST->nearby_paired_count == 0);
    press(TR_PAIR_BTN_PASSKEY_REMOVE);
    press(TR_PAIR_BTN_CONFIRM);
    assert(strcmp(g_path, "/api/nearby/passkey") == 0 && strcmp(g_body, "{\"passkey\":null}") == 0);
    assert(!ST->nearby_passkey);

    /* Without the keyboard layout there is no field that would do nothing. */
    press(TR_PAIR_BTN_PASSKEY_SET);
    assert(ST->pair.sheet == TR_PANEL_SHEET_OWN_PASSKEY && !ST->pair.can_type && !offered(TR_PAIR_BTN_SUBMIT));
    press(TR_PAIR_BTN_CLOSE);
    assert(ST->pair.sheet == TR_PANEL_SHEET_SETTINGS);
}

/* The keymap that a compositor with this layout would give; -1 where that is not installed. */
static int keymap(const char *layout, uint32_t *size) {
    struct { const char *rules, *model, *layout, *variant, *options; } names = {.rules = "evdev", .layout = layout};
    void *lib = dlopen("libxkbcommon.so.0", RTLD_LAZY);
    if (!lib) return -1;
    void *(*context)(int), *(*from_names)(void *, const void *, int);
    char *(*as_text)(void *, int);
    *(void **)&context = dlsym(lib, "xkb_context_new");
    *(void **)&from_names = dlsym(lib, "xkb_keymap_new_from_names");
    *(void **)&as_text = dlsym(lib, "xkb_keymap_get_as_string");
    void *ctx = context(0), *map = ctx ? from_names(ctx, &names, 0) : NULL;
    char *text = map ? as_text(map, 1) : NULL;
    void (*unref)(void *);
    *(void **)&unref = dlsym(lib, "xkb_keymap_unref");
    if (map) unref(map);
    *(void **)&unref = dlsym(lib, "xkb_context_unref");
    if (ctx) unref(ctx);
    if (!text) return -1;
    *size = (uint32_t)strlen(text) + 1;
    int fd = memfd_create("keymap", MFD_CLOEXEC);
    assert(fd >= 0 && write(fd, text, *size) == (ssize_t)*size);
    free(text);
    return fd;
}

static void type(const uint32_t *keys, size_t count) {
    for (size_t i = 0; i < count; ++i) assert(tr_panel_pairing_key(&g_p, keys[i]));
}
#define TYPE(...) type((const uint32_t[]){__VA_ARGS__}, sizeof((const uint32_t[]){__VA_ARGS__}) / sizeof(uint32_t))

void test_typing(void) {
    begin(HOST("everyone", "false", "", "null"));
    setenv("LC_ALL", "en_US.UTF-8", 1);
    g_p.keymap_fd = keymap("fr", &g_p.keymap_size);
    if (g_p.keymap_fd < 0) {
        puts("test_panel_nearby: no keyboard layouts here, typing not tested");
        return;
    }
    tr_panel_pairing_open_settings(&g_p);
    g_now += 1000;
    press(TR_PAIR_BTN_PASSKEY_SET);
    assert(ST->pair.can_type);
    /* On a French keyboard the key 2 gives é, Q gives a, and ^ waits for the e. */
    TYPE(3, 16, 26, 18, 48, 48);
    assert(strcmp(g_p.passkey.text, "éaêbb") == 0 && ST->pair.typed == 5);
    int before = g_requests;
    TYPE(28); /* too short */
    assert(ST->pair.error[0] && !ST->pair.again && g_requests == before);
    TYPE(14, 14, 14, 14, 14, 48, 48, 48, 48, 48, 48, 28); /* only b */
    assert(strcmp(ST->pair.error, "This passkey is too easy to guess.") == 0 && !ST->pair.again && g_requests == before);
    TYPE(14, 14, 14, 14, 14, 14, 3, 16, 26, 18, 48, 48, 48, 14, 48, 28);
    assert(ST->pair.again && !g_p.passkey.text[0] && g_requests == before);
    TYPE(3, 16, 26, 18, 48, 48, 49, 28); /* another one */
    assert(strstr(ST->pair.error, "differ") && !ST->pair.again && g_requests == before && wiped());
    TYPE(3, 16, 26, 18, 48, 48, 48, 28, 3, 16, 26, 18, 48, 48, 48, 28);
    assert(strcmp(g_path, "/api/nearby/passkey") == 0 && strcmp(g_body, "{\"passkey\":\"éaêbbb\"}") == 0);
    assert(ST->pair.sheet == TR_PANEL_SHEET_SETTINGS && ST->nearby_passkey && wiped());

    /* Their passkey, for the device that was chosen */
    press(TR_PAIR_BTN_CLOSE);
    g_answer = "{\"pairing\":\"p1\"}";
    tr_panel_nearby_click(&g_p, (tr_hit_t){TR_HIT_NEARBY_PAIR, 1});
    g_now += 1000;
    press(TR_PAIR_BTN_USE_PASSKEY);
    TYPE(48, 48, 48, 48, 48, 48, 28);
    assert(strcmp(g_path, "/api/nearby/pair") == 0 && strcmp(g_body, "{\"id\":\"d1\",\"passkey\":\"bbbbbb\"}") == 0);
    assert(ST->pair.sheet == TR_PANEL_SHEET_PAIR && ST->pair.by_passkey && wiped());
    hears(HOST("everyone", "true", "", PAIRING("p1", "false", "failed", "", "passkey")));
    press(TR_PAIR_BTN_USE_PASSKEY);
    for (int i = 0; i < 70; ++i) TYPE(3);
    assert(ST->pair.typed == 64);
    TYPE(1); /* Escape */
    assert(ST->pair.sheet == TR_PANEL_SHEET_NONE && wiped());
    tr_panel_pairing_end(&g_p);
    assert(g_p.keymap_fd == -1);
}

/* ---- paired by passkey, without being asked ---- */

#define UNASKED(id, number) PAIRING(id, "true", "paired", number, "")

void test_paired_unasked(void) {
    /* What happened before the panel opened is not news, however often it is said. */
    begin(HOST("everyone", "true", PAIRED("d1"), UNASKED("p1", "")));
    hears(HOST("everyone", "true", PAIRED("d1"), UNASKED("p1", "")));
    assert(ST->pair.sheet == TR_PANEL_SHEET_NONE);
    /* Neither is a number that was confirmed elsewhere, nor a device that was removed at once. */
    hears(HOST("everyone", "true", PAIRED("d1"), UNASKED("p2", "123 456")));
    hears(HOST("everyone", "true", PAIRED("d2"), UNASKED("p3", "")));
    assert(ST->pair.sheet == TR_PANEL_SHEET_NONE);

    hears(HOST("everyone", "true", PAIRED("d1"), UNASKED("p4", "")));
    assert(ST->pair.sheet == TR_PANEL_SHEET_PAIR && strcmp(ST->pair.with.code, "AAAA-BBBB-CCCC-DDDD") == 0);
    assert(strcmp(ST->pair.with.name, "Pixel") == 0 && !tr_panel_nearby_busy(ST) && offered(TR_PAIR_BTN_UNPAIR));
    int before = g_requests;
    press(TR_PAIR_BTN_CLOSE);
    hears(HOST("everyone", "true", PAIRED("d1"), UNASKED("p4", "")));
    assert(ST->pair.sheet == TR_PANEL_SHEET_NONE && g_requests == before); /* told once */

    /* Remove asks once more, and Keep is where it was. */
    hears(HOST("everyone", "true", PAIRED("d1"), UNASKED("p5", "")));
    press(TR_PAIR_BTN_UNPAIR);
    assert(g_requests == before && !offered(TR_PAIR_BTN_UNPAIR));
    press(TR_PAIR_BTN_KEEP);
    press(TR_PAIR_BTN_UNPAIR);
    press(TR_PAIR_BTN_CONFIRM);
    assert(strcmp(g_path, "/api/nearby/unpair") == 0 && strcmp(g_body, "{\"id\":\"d1\"}") == 0);
    assert(ST->pair.sheet == TR_PANEL_SHEET_NONE && ST->nearby_paired_count == 0);

    /* It waits behind another pairing on screen, and goes away when removed elsewhere. */
    hears(HOST("everyone", "true", "", PAIRING("p6", "true", "compare", "123 456", "")));
    hears(HOST("everyone", "true", PAIRED("d1"), UNASKED("p7", "")));
    assert(strcmp(ST->pair.with.id, "p6") == 0);
    press(TR_PAIR_BTN_CLOSE);
    hears(HOST("everyone", "true", PAIRED("d1"), UNASKED("p7", "")));
    assert(ST->pair.sheet == TR_PANEL_SHEET_PAIR && strcmp(ST->pair.with.id, "p7") == 0);
    hears(HOST("everyone", "true", "", UNASKED("p7", "")));
    assert(ST->pair.sheet == TR_PANEL_SHEET_NONE);
}

/* ---- what is said when a device is removed ---- */

static char g_drawn[8192];

static void nothing(void) {}

static void show_text(cairo_t *cr, const char *text) {
    (void)cr;
    size_t len = strlen(g_drawn);
    snprintf(g_drawn + len, sizeof(g_drawn) - len, "%s ", text);
}

static void text_extents(cairo_t *cr, const char *text, cairo_text_extents_t *ext) {
    (void)cr;
    *ext = (cairo_text_extents_t){.x_advance = 6.0 * (double)strlen(text)};
}

/* Every text on the open sheet, line after line */
static bool drawn(const char *text) {
    static tr_gfx_t g;
    void (*const none)(void) = nothing;
    for (size_t at = offsetof(tr_gfx_t, image_surface_create); at + sizeof(none) <= sizeof(g); at += sizeof(none)) {
        memcpy((char *)&g + at, &none, sizeof(none));
    }
    g.show_text = show_text;
    g.text_extents = text_extents;
    tr_layout_t l;
    tr_palette_t pal = {0};
    tr_hit_t no = {TR_HIT_NONE, -1};
    tr_panel_compute_layout(TR_PANEL_MIN_W, TR_PANEL_MIN_H, ST, &l);
    g_drawn[0] = '\0';
    tr_panel_pairing_draw(&g, NULL, &l, &pal, ST, no, no);
    return strstr(g_drawn, text) != NULL;
}

#define HINT "It can pair again with your passkey. Change that too to keep it out."

void test_removal_hint(void) {
    for (int passkey = 0; passkey < 2; ++passkey) {
        begin(passkey ? HOST("everyone", "true", PAIRED("d2"), "null") : HOST("everyone", "false", PAIRED("d2"), "null"));
        tr_panel_pairing_open_settings(&g_p);
        g_now += 1000;
        assert(!drawn(HINT));
        press(TR_PAIR_BTN_ROW);
        assert(drawn("Remove this device?") && drawn(HINT) == passkey);
        press(TR_PAIR_BTN_KEEP);
        if (passkey) press(TR_PAIR_BTN_PASSKEY_REMOVE);
        assert(!drawn(HINT));
        press(TR_PAIR_BTN_CLOSE);

        hears(passkey ? HOST("everyone", "true", PAIRED("d1"), UNASKED("p1", ""))
                      : HOST("everyone", "false", PAIRED("d1"), UNASKED("p1", "")));
        assert(drawn("Code AAAA-BBBB-CCCC-DDDD") && drawn("\"Pixel\"") && !drawn(HINT));
        press(TR_PAIR_BTN_UNPAIR);
        assert(drawn("Remove this device?") && drawn(HINT) == passkey);
    }
}
