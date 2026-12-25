#include "test_panel_nearby.h"

#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

/* The account in the panel */

static tr_wl_panel_t g_p;
#define ST (&g_p.state)

#define HOST(done, account, paired) \
    "{\"visible\":true,\"who\":\"paired\",\"setupDone\":" done ",\"account\":" account ",\"suggestedUser\":\"faycal\"," \
    "\"code\":\"7A15-0CE4-B296-D83F\",\"devices\":[" DEVICE("d1", "Pixel") "],\"transfers\":[],\"pairedDevices\":[" paired "]}"
#define ACCOUNT "{\"user\":\"Faycal\"}"
#define PAIRED(id) "{\"id\":\"" id "\",\"name\":\"Mum\",\"code\":\"2222-2222-2222-2222\",\"type\":\"desktop\",\"since\":1}"

/* The host's next answer reaches the panel. */
static void hears(const char *json) {
    g_now += 1000;
    tr_panel_nearby_merge(ST, parsed(json));
    tr_panel_account_sync(&g_p);
    g_now += 1000;
}

static bool offered(int button) {
    tr_layout_t l;
    tr_panel_compute_layout(TR_PANEL_MIN_W, TR_PANEL_MIN_H, ST, &l);
    for (size_t i = 0; i < l.pairing_btn_count; ++i) {
        if (l.pairing_btns[i].id == button) return true;
    }
    return false;
}

static void press(int button) {
    tr_layout_t l;
    tr_panel_compute_layout(TR_PANEL_MIN_W, TR_PANEL_MIN_H, ST, &l);
    for (size_t i = 0; i < l.pairing_btn_count; ++i) {
        if (l.pairing_btns[i].id != button) continue;
        tr_hit_t h = hit_at(&l, ST, l.pairing_btns[i].r);
        assert(h.kind == TR_HIT_PAIRING_BUTTON && h.peer_index == button);
        tr_panel_account_click(&g_p, button);
        return;
    }
    assert(!"this button is not on the sheet");
}

static bool wiped(void) {
    static const char zero[sizeof(g_p.passkey.text)];
    return !memcmp(g_p.passkey.text, zero, sizeof(zero)) && !memcmp(g_p.passkey.first, zero, sizeof(zero));
}

static void begin(const char *json) {
    tr_panel_account_end(&g_p);
    memset(&g_p, 0, sizeof(g_p));
    g_p.keymap_fd = -1;
    ST->host_running = true;
    ST->host_port = 7442;
    g_status = 200;
    g_answer = "{}";
    hears(json);
}

void test_setup(void) {
    memset(&g_p, 0, sizeof(g_p));
    g_p.keymap_fd = -1;
    /* Not over another sheet, and then by itself, once */
    ST->issue_sheet_open = true;
    hears(HOST("false", "null", ""));
    assert(ST->acct.sheet == TR_PANEL_SHEET_NONE);
    ST->issue_sheet_open = false;
    hears(HOST("false", "null", ""));
    assert(ST->acct.sheet == TR_PANEL_SHEET_SETUP && strcmp(ST->acct.user, "faycal") == 0 && !ST->acct.changing);
    /* Without the keyboard layout there is no field that would do nothing. */
    assert(!ST->acct.can_type && !offered(TR_ACCOUNT_BTN_SAVE) && !offered(TR_ACCOUNT_BTN_FIELD));
    ST->host_running = true;
    ST->host_port = 7442;
    g_status = 200;
    g_answer = "{}";
    press(TR_ACCOUNT_BTN_CLOSE); /* Later */
    assert(strcmp(g_path, "/api/nearby/account") == 0 && strcmp(g_body, "{\"later\":true}") == 0);
    assert(ST->acct.sheet == TR_PANEL_SHEET_NONE);
    hears(HOST("false", "null", ""));
    assert(ST->acct.sheet == TR_PANEL_SHEET_NONE);

    begin(HOST("true", "null", ""));
    assert(ST->acct.sheet == TR_PANEL_SHEET_NONE);
}

void test_settings(void) {
    begin(HOST("true", ACCOUNT, PAIRED("d2") "," PAIRED("d3")));
    assert(ST->nearby_who == TR_PANEL_WHO_PAIRED && strcmp(ST->account_user, "Faycal") == 0);
    tr_panel_nearby_click(&g_p, (tr_hit_t){TR_HIT_NEARBY_SETTINGS, -1});
    assert(ST->acct.sheet == TR_PANEL_SHEET_SETTINGS);
    g_now += 1000;
    press(TR_ACCOUNT_BTN_WHO + TR_PANEL_WHO_NOBODY);
    assert(strcmp(g_path, "/api/nearby/who") == 0 && strcmp(g_body, "{\"who\":\"nobody\"}") == 0);
    assert(ST->nearby_who == TR_PANEL_WHO_NOBODY);

    /* Removing asks once, and the question goes away with the device. */
    int before = g_requests;
    press(TR_ACCOUNT_BTN_ROW + 1);
    assert(g_requests == before && strcmp(ST->acct.removing, "d3") == 0);
    press(TR_ACCOUNT_BTN_KEEP);
    press(TR_ACCOUNT_BTN_ROW + 1);
    hears(HOST("true", ACCOUNT, PAIRED("d2")));
    assert(!ST->acct.removing[0] && !offered(TR_ACCOUNT_BTN_CONFIRM));
    press(TR_ACCOUNT_BTN_ROW);
    press(TR_ACCOUNT_BTN_CONFIRM);
    assert(strcmp(g_path, "/api/nearby/unpair") == 0 && strcmp(g_body, "{\"id\":\"d2\"}") == 0);
    assert(ST->nearby_paired_count == 0);
    press(TR_ACCOUNT_BTN_REMOVE);
    press(TR_ACCOUNT_BTN_CONFIRM);
    assert(strcmp(g_path, "/api/nearby/account") == 0 && strcmp(g_body, "{\"user\":null}") == 0);
    assert(!ST->account_user[0] && offered(TR_ACCOUNT_BTN_CHANGE));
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

#define TYPE(...) type((const uint32_t[]){__VA_ARGS__}, sizeof((const uint32_t[]){__VA_ARGS__}) / sizeof(uint32_t))

static void type(const uint32_t *keys, size_t count) {
    for (size_t i = 0; i < count; ++i) assert(tr_panel_account_key(&g_p, keys[i]));
}

/* The state is copied and drawn, so nothing typed into a passkey field may be in it. */
static bool in_state(const char *text) {
    const char *bytes = (const char *)ST;
    size_t len = strlen(text);
    for (size_t i = 0; i + len <= sizeof(*ST); ++i) {
        if (memcmp(bytes + i, text, len) == 0) return true;
    }
    return false;
}

void test_typing(void) {
    setenv("LC_ALL", "en_US.UTF-8", 1);
    uint32_t size = 0;
    int fd = keymap("fr", &size);
    if (fd < 0) {
        puts("test_panel_nearby: no keyboard layouts here, typing not tested");
        return;
    }
    begin(HOST("true", ACCOUNT, ""));
    g_p.keymap_fd = fd;
    g_p.keymap_size = size;
    tr_panel_account_open_settings(&g_p);
    g_now += 1000;
    press(TR_ACCOUNT_BTN_CHANGE);
    assert(ST->acct.sheet == TR_PANEL_SHEET_SETUP && ST->acct.changing && ST->acct.can_type);
    assert(strcmp(ST->acct.user, "Faycal") == 0 && ST->acct.field == 0);
    g_now += 1000;

    TYPE(14, 48); /* Faycab */
    assert(strcmp(ST->acct.user, "Faycab") == 0);
    TYPE(TR_KEY_TAB);
    /* On a French keyboard the key 2 gives é, Q gives a, and ^ waits for the e. */
    TYPE(3, 16, 26, 18, 48, 48, 48, 48);
    assert(strcmp(g_p.passkey.text, "éaêbbbb") == 0 && ST->acct.typed == 7 && !in_state(g_p.passkey.text));
    TYPE(28); /* Enter goes on */
    assert(ST->acct.field == 2);
    TYPE(3, 16);
    assert(ST->acct.repeated == 2);
    int before = g_requests;
    TYPE(28); /* different */
    assert(strstr(ST->acct.error, "differ") && ST->acct.field == 1 && g_requests == before && wiped());

    TYPE(3, 16, 26, 18, 48, 48, 48, 48, 28, 3, 16, 26, 18, 48, 48, 48, 48);
    g_status = 400;
    g_answer = "{\"error\":\"This passkey is too easy to guess.\"}";
    TYPE(28);
    assert(ST->acct.sheet == TR_PANEL_SHEET_SETUP && strcmp(ST->acct.error, "This passkey is too easy to guess.") == 0);
    g_status = 200;
    g_answer = "{}";
    TYPE(28);
    assert(strcmp(g_path, "/api/nearby/account") == 0);
    assert(strcmp(g_body, "{\"user\":\"Faycab\",\"passkey\":\"éaêbbbb\"}") == 0);
    assert(ST->acct.sheet == TR_PANEL_SHEET_SETTINGS && wiped());

    g_now += 1000;
    press(TR_ACCOUNT_BTN_CHANGE);
    g_now += 1000;
    press(TR_ACCOUNT_BTN_FIELD + 1);
    for (int i = 0; i < 70; ++i) TYPE(3);
    assert(ST->acct.typed == 64);
    TYPE(1); /* Escape */
    assert(ST->acct.sheet == TR_PANEL_SHEET_SETTINGS && wiped());
    tr_panel_account_end(&g_p);
    assert(g_p.keymap_fd == -1);
}
