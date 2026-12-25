#include "tr_panel_nearby.h"
#include "tr_panel_pairing.h"
#include "nearby/tr_nearby_text.h"

#include <stdio.h>
#include <string.h>
#include <unistd.h>

/* What has just appeared under the pointer must not take a click meant for something else. */
#define SETTLE_MS 500
#define PASSKEY_MIN 6
#define PASSKEY_MAX 64
/* Deriving a new passkey is slow on purpose. */
#define PASSKEY_TIMEOUT_MS 8000

/* ---- sheets ---- */

static void wipe(tr_wl_panel_t *p) {
    explicit_bzero(p->passkey.text, sizeof(p->passkey.text));
    explicit_bzero(p->passkey.first, sizeof(p->passkey.first));
    p->state.pair.typed = 0;
    p->state.pair.again = false;
    tr_panel_typing_reset(p->passkey.typing);
}

static void show(tr_wl_panel_t *p, tr_panel_sheet_t sheet) {
    tr_panel_state_t *st = &p->state;
    wipe(p);
    tr_panel_typing_close(p->passkey.typing);
    p->passkey.typing = NULL;
    st->pair.error[0] = st->pair.removing[0] = '\0';
    st->pair.sheet = sheet;
    if (sheet == TR_PANEL_SHEET_PEER_PASSKEY || sheet == TR_PANEL_SHEET_OWN_PASSKEY) {
        p->passkey.typing = tr_panel_typing_open(p->keymap_fd, p->keymap_size);
        st->pair.can_type = p->passkey.typing != NULL;
        const uint32_t *m = p->kbd_state;
        tr_panel_typing_modifiers(p->passkey.typing, m[0], m[1], m[2], m[3]);
    }
}

/* After a change on a sheet */
static void redraw(tr_wl_panel_t *p) {
    tr_panel_relayout(p);
    p->hovered = p->ptr_inside ? tr_panel_hit_test(&p->layout, &p->state, p->scroll_y, p->ptr_x, p->ptr_y)
                               : (tr_hit_t){TR_HIT_NONE, -1};
}

void tr_panel_pairing_open_settings(tr_wl_panel_t *p) {
    p->state.pair.top = 0;
    show(p, TR_PANEL_SHEET_SETTINGS);
    redraw(p);
}

void tr_panel_pairing_end(tr_wl_panel_t *p) {
    show(p, TR_PANEL_SHEET_NONE);
    if (p->keymap_fd >= 0) close(p->keymap_fd);
    p->keymap_fd = -1;
}

/* ---- requests ---- */

static void refresh(tr_wl_panel_t *p) {
    tr_panel_invalidate_refresh(p);
    tr_panel_start_refresh_async(p);
}

/* On failure the reason is in `pair.error`. */
static bool send_built(tr_wl_panel_t *p, const char *path, tr_jb_t *jb, int timeout_ms, char pairing[17]) {
    tr_panel_state_t *st = &p->state;
    st->pair.error[0] = '\0';
    char err[sizeof(st->pair.error)];
    bool ok = tr_panel_nearby_post(st->host_running ? st->host_port : 0, path, jb, timeout_ms, "pairing", pairing,
                                   err, sizeof(err));
    if (!ok) snprintf(st->pair.error, sizeof(st->pair.error), "%s", err);
    refresh(p);
    return ok;
}

static bool set(tr_wl_panel_t *p, const char *path, const char *key, const char *value) {
    if (p->cfg.fuzz_steps > 0) return true;
    tr_jb_t jb;
    tr_jb_init(&jb, 128);
    tr_jb_obj_begin(&jb);
    if (value) {
        tr_jb_kv_str(&jb, key, value);
    } else {
        tr_jb_key(&jb, key);
        tr_jb_null(&jb);
    }
    tr_jb_obj_end(&jb);
    return send_built(p, path, &jb, 1500, NULL);
}

static bool answer(tr_wl_panel_t *p, bool accept) {
    tr_jb_t jb;
    tr_jb_init(&jb, 128);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_str(&jb, "pairing", p->state.pair.with.id);
    tr_jb_kv_bool(&jb, "accept", accept);
    tr_jb_obj_end(&jb);
    return send_built(p, "/api/nearby/pair-answer", &jb, 1500, NULL);
}

/* Sends what was typed, for the device in `pair.with` or, without `id`, as our own. */
static bool send_passkey(tr_wl_panel_t *p, const char *path, const char *id, char pairing[17]) {
    tr_jb_t jb;
    tr_jb_init(&jb, sizeof(p->passkey.text) * 6 + 256); /* never grows, which would leave copies behind */
    tr_jb_obj_begin(&jb);
    if (id) tr_jb_kv_str(&jb, "id", id);
    tr_jb_kv_str(&jb, "passkey", p->passkey.text);
    tr_jb_obj_end(&jb);
    return send_built(p, path, &jb, PASSKEY_TIMEOUT_MS, pairing);
}

/* ---- pairing ---- */

/* The host has started the pairing with the device in `pair.with`. */
static void started(tr_wl_panel_t *p, const char *pairing, bool by_passkey) {
    show(p, TR_PANEL_SHEET_PAIR);
    tr_panel_pairing_t *with = &p->state.pair.with;
    snprintf(with->id, sizeof(with->id), "%s", pairing);
    snprintf(with->state, sizeof(with->state), "connecting");
    with->number[0] = with->reason[0] = '\0';
    with->incoming = false;
    p->state.pair.by_passkey = by_passkey;
}

void tr_panel_pairing_start(tr_wl_panel_t *p, const tr_panel_nearby_row_t *device) {
    tr_panel_state_t *st = &p->state;
    if (p->cfg.fuzz_steps > 0) return;
    char pairing[17];
    tr_jb_t jb;
    tr_jb_init(&jb, 128);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_str(&jb, "id", device->id);
    tr_jb_obj_end(&jb);
    memset(&st->pair.with, 0, sizeof(st->pair.with));
    snprintf(st->pair.with.peer_id, sizeof(st->pair.with.peer_id), "%s", device->id);
    snprintf(st->pair.with.code, sizeof(st->pair.with.code), "%s", device->code);
    snprintf(st->pair.with.name, sizeof(st->pair.with.name), "%s", device->name);
    if (send_built(p, "/api/nearby/pair", &jb, 1500, pairing)) {
        started(p, pairing, false);
    } else {
        tr_panel_show_toast(p, st->pair.error, 5000);
    }
    redraw(p);
}

/* Leaves the open sheet; a pairing that is not over is given up. */
static void leave(tr_wl_panel_t *p, tr_panel_sheet_t next) {
    tr_panel_state_t *st = &p->state;
    if (st->pair.sheet == TR_PANEL_SHEET_PAIR) {
        snprintf(st->pair.dismissed, sizeof(st->pair.dismissed), "%s", st->pair.with.id);
    }
    if (st->pair.sheet == TR_PANEL_SHEET_PAIR && !tr_panel_pairing_over(&st->pair.with)) {
        /* It may just have come to its end, so say when it was too late. */
        if (!answer(p, false)) tr_panel_show_toast(p, st->pair.error, 5000);
    }
    show(p, next);
}

static void submit(tr_wl_panel_t *p) {
    tr_panel_state_t *st = &p->state;
    bool own = st->pair.sheet == TR_PANEL_SHEET_OWN_PASSKEY;
    if (!st->pair.can_type) return;
    st->pair.error[0] = '\0';
    if (st->pair.typed < PASSKEY_MIN) {
        snprintf(st->pair.error, sizeof(st->pair.error), "A passkey needs %d to %d characters.", PASSKEY_MIN, PASSKEY_MAX);
        return;
    }
    if (!own) {
        char pairing[17];
        bool ok = send_passkey(p, "/api/nearby/pair", st->pair.with.peer_id, pairing);
        wipe(p);
        if (ok) started(p, pairing, true);
        return;
    }
    const char *easy = tr_nearby_easy_passkey(p->passkey.text);
    if (easy) {
        snprintf(st->pair.error, sizeof(st->pair.error), "%s", easy);
        return;
    }
    if (!st->pair.again) { /* only dots are shown, so a slip would go unseen */
        memcpy(p->passkey.first, p->passkey.text, sizeof(p->passkey.first));
        explicit_bzero(p->passkey.text, sizeof(p->passkey.text));
        st->pair.typed = 0;
        st->pair.again = true;
        return;
    }
    bool same = strcmp(p->passkey.first, p->passkey.text) == 0;
    bool ok = same && send_passkey(p, "/api/nearby/passkey", NULL, NULL);
    wipe(p);
    if (ok) {
        st->nearby_passkey = true;
        show(p, TR_PANEL_SHEET_SETTINGS);
    } else if (!same) {
        snprintf(st->pair.error, sizeof(st->pair.error), "The two passkeys differ. Start again.");
    }
}

/* ---- settings ---- */

static void remove_chosen(tr_wl_panel_t *p) {
    tr_panel_state_t *st = &p->state;
    if (strcmp(st->pair.removing, TR_PAIR_PASSKEY_ITEM) == 0) {
        if (set(p, "/api/nearby/passkey", "passkey", NULL)) st->nearby_passkey = false;
    } else if (set(p, "/api/nearby/unpair", "id", st->pair.removing)) {
        for (size_t i = 0; i < st->nearby_paired_count; ++i) {
            if (strcmp(st->nearby_paired[i].id, st->pair.removing) != 0) continue;
            st->nearby_paired_count--;
            memmove(&st->nearby_paired[i], &st->nearby_paired[i + 1],
                    (st->nearby_paired_count - i) * sizeof(st->nearby_paired[0]));
            break;
        }
        if (st->pair.sheet == TR_PANEL_SHEET_PAIR) leave(p, TR_PANEL_SHEET_NONE);
    } else if (st->pair.sheet == TR_PANEL_SHEET_PAIR) { /* which has no place for it */
        tr_panel_show_toast(p, st->pair.error, 5000);
    }
    st->pair.removing[0] = '\0';
}

void tr_panel_pairing_click(tr_wl_panel_t *p, int button) {
    tr_panel_state_t *st = &p->state;
    if (tr_panel_monotonic_ms() - st->pair.moved_ms < SETTLE_MS) return;
    if (button >= TR_PAIR_BTN_ROW) {
        size_t i = (size_t)(button - TR_PAIR_BTN_ROW);
        if (i < st->nearby_paired_count) {
            snprintf(st->pair.removing, sizeof(st->pair.removing), "%s", st->nearby_paired[i].id);
        }
    } else if (button >= TR_PAIR_BTN_WHO && button < TR_PAIR_BTN_WHO + 3) {
        int who = button - TR_PAIR_BTN_WHO;
        if (set(p, "/api/nearby/who", "who", tr_panel_who_names[who])) st->nearby_who = (tr_panel_who_t)who;
    } else {
        switch (button) {
        case TR_PAIR_BTN_CLOSE:
            leave(p, st->pair.sheet == TR_PANEL_SHEET_OWN_PASSKEY ? TR_PANEL_SHEET_SETTINGS : TR_PANEL_SHEET_NONE);
            break;
        case TR_PAIR_BTN_MATCH:
            if (answer(p, true)) snprintf(st->pair.with.state, sizeof(st->pair.with.state), "confirmed");
            break;
        case TR_PAIR_BTN_USE_PASSKEY:
            leave(p, TR_PANEL_SHEET_PEER_PASSKEY);
            break;
        case TR_PAIR_BTN_SUBMIT:
            submit(p);
            break;
        case TR_PAIR_BTN_PASSKEY_SET:
            show(p, TR_PANEL_SHEET_OWN_PASSKEY);
            break;
        case TR_PAIR_BTN_PASSKEY_REMOVE:
            snprintf(st->pair.removing, sizeof(st->pair.removing), TR_PAIR_PASSKEY_ITEM);
            break;
        case TR_PAIR_BTN_UNPAIR:
            snprintf(st->pair.removing, sizeof(st->pair.removing), "%s", st->pair.with.peer_id);
            break;
        case TR_PAIR_BTN_KEEP:
            st->pair.removing[0] = '\0';
            break;
        case TR_PAIR_BTN_CONFIRM:
            remove_chosen(p);
            break;
        }
    }
    redraw(p);
}

bool tr_panel_pairing_scroll(tr_wl_panel_t *p, double delta) {
    tr_panel_state_t *st = &p->state;
    if (st->pair.sheet == TR_PANEL_SHEET_NONE) return false;
    if (st->pair.sheet != TR_PANEL_SHEET_SETTINGS) return true;
    if (delta > 0 && st->pair.top + p->layout.pairing_rows < st->nearby_paired_count) st->pair.top++;
    if (delta < 0 && st->pair.top > 0) st->pair.top--;
    redraw(p);
    return true;
}

/* ---- typing ---- */

static void add_typed(tr_wl_panel_t *p, const char *text) {
    size_t have = strlen(p->passkey.text), len = strlen(text), chars = 0;
    for (size_t i = 0; i < len; ++i) chars += ((unsigned char)text[i] & 0xC0) != 0x80;
    if (chars == 0 || p->state.pair.typed + chars > PASSKEY_MAX || have + len >= sizeof(p->passkey.text)) return;
    memcpy(p->passkey.text + have, text, len + 1);
    p->state.pair.typed += chars;
}

static void remove_last(tr_wl_panel_t *p) {
    size_t len = strlen(p->passkey.text);
    if (len == 0) return;
    char removed;
    do {
        removed = p->passkey.text[--len];
        p->passkey.text[len] = '\0';
    } while (len > 0 && ((unsigned char)removed & 0xC0) == 0x80);
    p->state.pair.typed--;
}

bool tr_panel_pairing_key(tr_wl_panel_t *p, uint32_t key) {
    tr_panel_state_t *st = &p->state;
    if (st->pair.sheet == TR_PANEL_SHEET_NONE || st->issue_sheet_open || st->update_sheet_open) return false;
    if (key == TR_KEY_ESC) {
        tr_panel_pairing_click(p, TR_PAIR_BTN_CLOSE);
        return true;
    }
    if (st->pair.sheet != TR_PANEL_SHEET_PEER_PASSKEY && st->pair.sheet != TR_PANEL_SHEET_OWN_PASSKEY) return false;
    if ((p->kbd_mods & (0x04U | 0x08U | 0x40U)) != 0) return key != TR_KEY_Q; /* Ctrl, Alt, Super */
    if (!st->pair.can_type) return true;
    if (key == TR_KEY_ENTER || key == TR_KEY_KPENTER) {
        tr_panel_pairing_click(p, TR_PAIR_BTN_SUBMIT);
        return true;
    }
    st->pair.error[0] = '\0';
    if (key == TR_KEY_BACKSPACE) {
        tr_panel_typing_reset(p->passkey.typing);
        remove_last(p);
    } else {
        char text[32];
        tr_panel_typing_key(p->passkey.typing, key, text);
        add_typed(p, text);
        explicit_bzero(text, sizeof(text));
    }
    p->dirty = true;
    return true;
}
