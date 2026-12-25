#include "tr_panel_typing.h"

#include <dlfcn.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

/* From xkbcommon.h and xkbcommon-compose.h, which are not needed to build. */
enum { KEYMAP_TEXT_V1 = 1, EVDEV_OFFSET = 8 };
enum { COMPOSE_NOTHING, COMPOSE_COMPOSING, COMPOSE_COMPOSED, COMPOSE_CANCELLED };

struct tr_panel_typing {
    void *lib;
    void *ctx, *keymap, *state;
    void *table, *compose; /* NULL without support for dead keys */

    void *(*context_new)(int);
    void (*context_unref)(void *);
    void *(*keymap_new)(void *, const char *, int, int);
    void (*keymap_unref)(void *);
    void *(*state_new)(void *);
    void (*state_unref)(void *);
    int (*state_update)(void *, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);
    uint32_t (*state_sym)(void *, uint32_t);
    int (*state_utf8)(void *, uint32_t, char *, size_t);

    void *(*table_new)(void *, const char *, int);
    void (*table_unref)(void *);
    void *(*compose_new)(void *, int);
    void (*compose_unref)(void *);
    int (*compose_feed)(void *, uint32_t);
    void (*compose_reset)(void *);
    int (*compose_status)(void *);
    int (*compose_utf8)(void *, char *, size_t);
};

static bool load(void *lib, const char *name, void *fn) {
    void *sym = dlsym(lib, name);
    memcpy(fn, &sym, sizeof(sym));
    return sym != NULL;
}

static bool load_layout(tr_panel_typing_t *t) {
    return load(t->lib, "xkb_context_new", &t->context_new) &&
           load(t->lib, "xkb_context_unref", &t->context_unref) &&
           load(t->lib, "xkb_keymap_new_from_string", &t->keymap_new) &&
           load(t->lib, "xkb_keymap_unref", &t->keymap_unref) &&
           load(t->lib, "xkb_state_new", &t->state_new) &&
           load(t->lib, "xkb_state_unref", &t->state_unref) &&
           load(t->lib, "xkb_state_update_mask", &t->state_update) &&
           load(t->lib, "xkb_state_key_get_one_sym", &t->state_sym) &&
           load(t->lib, "xkb_state_key_get_utf8", &t->state_utf8);
}

static bool load_compose(tr_panel_typing_t *t) {
    return load(t->lib, "xkb_compose_table_new_from_locale", &t->table_new) &&
           load(t->lib, "xkb_compose_table_unref", &t->table_unref) &&
           load(t->lib, "xkb_compose_state_new", &t->compose_new) &&
           load(t->lib, "xkb_compose_state_unref", &t->compose_unref) &&
           load(t->lib, "xkb_compose_state_feed", &t->compose_feed) &&
           load(t->lib, "xkb_compose_state_reset", &t->compose_reset) &&
           load(t->lib, "xkb_compose_state_get_status", &t->compose_status) &&
           load(t->lib, "xkb_compose_state_get_utf8", &t->compose_utf8);
}

static const char *locale_name(void) {
    static const char *const names[] = {"LC_ALL", "LC_CTYPE", "LANG"};
    for (size_t i = 0; i < 3; ++i) {
        const char *v = getenv(names[i]);
        if (v && v[0]) return v;
    }
    return "C";
}

static void open_compose(tr_panel_typing_t *t) {
    if (!load_compose(t)) return;
    t->table = t->table_new(t->ctx, locale_name(), 0);
    if (!t->table) t->table = t->table_new(t->ctx, "en_US.UTF-8", 0);
    if (t->table) t->compose = t->compose_new(t->table, 0);
}

static void *read_keymap(tr_panel_typing_t *t, int fd, uint32_t size) {
    if (fd < 0 || size == 0) return NULL;
    char *text = mmap(NULL, size, PROT_READ, MAP_PRIVATE, fd, 0);
    if (text == MAP_FAILED) return NULL;
    void *keymap = memchr(text, '\0', size) ? t->keymap_new(t->ctx, text, KEYMAP_TEXT_V1, 0) : NULL;
    munmap(text, size);
    return keymap;
}

tr_panel_typing_t *tr_panel_typing_open(int keymap_fd, uint32_t size) {
    tr_panel_typing_t *t = calloc(1, sizeof(*t));
    if (!t) return NULL;
    t->lib = dlopen("libxkbcommon.so.0", RTLD_LAZY | RTLD_LOCAL);
    if (t->lib && load_layout(t)) {
        t->ctx = t->context_new(0);
        t->keymap = t->ctx ? read_keymap(t, keymap_fd, size) : NULL;
        t->state = t->keymap ? t->state_new(t->keymap) : NULL;
    }
    if (!t->state) {
        tr_panel_typing_close(t);
        return NULL;
    }
    open_compose(t);
    return t;
}

void tr_panel_typing_close(tr_panel_typing_t *t) {
    if (!t) return;
    if (t->compose) t->compose_unref(t->compose);
    if (t->table) t->table_unref(t->table);
    if (t->state) t->state_unref(t->state);
    if (t->keymap) t->keymap_unref(t->keymap);
    if (t->ctx) t->context_unref(t->ctx);
    if (t->lib) dlclose(t->lib);
    free(t);
}

void tr_panel_typing_modifiers(tr_panel_typing_t *t, uint32_t depressed, uint32_t latched, uint32_t locked,
                               uint32_t group) {
    if (t) (void)t->state_update(t->state, depressed, latched, locked, 0, 0, group);
}

void tr_panel_typing_reset(tr_panel_typing_t *t) {
    if (t && t->compose) t->compose_reset(t->compose);
}

void tr_panel_typing_key(tr_panel_typing_t *t, uint32_t key, char out[32]) {
    memset(out, 0, 32);
    uint32_t code = key + EVDEV_OFFSET;
    if (t->compose) {
        (void)t->compose_feed(t->compose, t->state_sym(t->state, code));
        int status = t->compose_status(t->compose);
        if (status == COMPOSE_COMPOSED) (void)t->compose_utf8(t->compose, out, 32);
        if (status == COMPOSE_COMPOSED || status == COMPOSE_CANCELLED) t->compose_reset(t->compose);
        if (status != COMPOSE_NOTHING) return;
    }
    (void)t->state_utf8(t->state, code, out, 32);
    /* Enter, Tab, Escape and the like */
    if ((unsigned char)out[0] < 0x20 || out[0] == 0x7F) out[0] = '\0';
}
