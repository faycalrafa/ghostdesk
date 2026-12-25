#include "tr_panel_account.h"
#include "tr_panel_nearby.h"

#include <stdio.h>
#include <string.h>
#include <unistd.h>

/* What has just appeared under the pointer must not take a click meant for something else. */
#define SETTLE_MS 500
#define USER_MAX 32 /* characters */
#define PASSKEY_MAX 64
/* Deriving a new passkey is slow on purpose. */
#define ACCOUNT_TIMEOUT_MS 8000

/* ---- sheets ---- */

static void wipe(tr_wl_panel_t *p) {
    explicit_bzero(p->passkey.text, sizeof(p->passkey.text));
    explicit_bzero(p->passkey.first, sizeof(p->passkey.first));
    p->state.acct.typed = p->state.acct.repeated = 0;
    tr_panel_typing_reset(p->passkey.typing);
}

static void show(tr_wl_panel_t *p, tr_panel_sheet_t sheet) {
    tr_panel_state_t *st = &p->state;
    wipe(p);
    tr_panel_typing_close(p->passkey.typing);
    p->passkey.typing = NULL;
    st->acct.error[0] = st->acct.removing[0] = '\0';
    st->acct.sheet = sheet;
    st->acct.typing_ready = st->acct.can_type = false;
    st->acct.field = 0;
}

void tr_panel_account_sync(tr_wl_panel_t *p) {
    tr_panel_state_t *st = &p->state;
    if (st->acct.sheet != TR_PANEL_SHEET_SETUP || st->acct.typing_ready) return;
    st->acct.typing_ready = true;
    wipe(p);
    tr_panel_typing_close(p->passkey.typing);
    p->passkey.typing = tr_panel_typing_open(p->keymap_fd, p->keymap_size);
    st->acct.can_type = p->passkey.typing != NULL;
    const uint32_t *m = p->kbd_state;
    tr_panel_typing_modifiers(p->passkey.typing, m[0], m[1], m[2], m[3]);
}

/* After a change on a sheet */
static void redraw(tr_wl_panel_t *p) {
    tr_panel_relayout(p);
    p->hovered = p->ptr_inside ? tr_panel_hit_test(&p->layout, &p->state, p->scroll_y, p->ptr_x, p->ptr_y)
                               : (tr_hit_t){TR_HIT_NONE, -1};
}

void tr_panel_account_open_settings(tr_wl_panel_t *p) {
    p->state.acct.top = 0;
    show(p, TR_PANEL_SHEET_SETTINGS);
    redraw(p);
}

static void open_change(tr_wl_panel_t *p) {
    tr_panel_state_t *st = &p->state;
    show(p, TR_PANEL_SHEET_SETUP);
    st->acct.changing = st->account_user[0] != '\0';
    snprintf(st->acct.user, sizeof(st->acct.user), "%s", st->account_user[0] ? st->account_user : st->suggested_user);
    tr_panel_account_sync(p);
}

void tr_panel_account_end(tr_wl_panel_t *p) {
    show(p, TR_PANEL_SHEET_NONE);
    if (p->keymap_fd >= 0) close(p->keymap_fd);
    p->keymap_fd = -1;
}

/* ---- requests ---- */

/* On failure the reason is in `acct.error`. */
static bool send_built(tr_wl_panel_t *p, const char *path, tr_jb_t *jb, int timeout_ms) {
    tr_panel_state_t *st = &p->state;
    st->acct.error[0] = '\0';
    char err[sizeof(st->acct.error)];
    bool ok = tr_panel_nearby_post(st->host_running ? st->host_port : 0, path, jb, timeout_ms, NULL, NULL, err,
                                   sizeof(err));
    if (!ok) snprintf(st->acct.error, sizeof(st->acct.error), "%s", err);
    tr_panel_invalidate_refresh(p);
    tr_panel_start_refresh_async(p);
    return ok;
}

/* A request with one value: a string, true, or without either null. */
static bool set(tr_wl_panel_t *p, const char *path, const char *key, const char *value, bool yes) {
    if (p->cfg.fuzz_steps > 0) return true;
    tr_jb_t jb;
    tr_jb_init(&jb, 128);
    tr_jb_obj_begin(&jb);
    if (value) {
        tr_jb_kv_str(&jb, key, value);
    } else if (yes) {
        tr_jb_kv_bool(&jb, key, true);
    } else {
        tr_jb_key(&jb, key);
        tr_jb_null(&jb);
    }
    tr_jb_obj_end(&jb);
    return send_built(p, path, &jb, 1500);
}

static void save(tr_wl_panel_t *p) {
    tr_panel_state_t *st = &p->state;
    if (!st->acct.can_type) return;
    st->acct.error[0] = '\0';
    if (strcmp(p->passkey.text, p->passkey.first) != 0) {
        snprintf(st->acct.error, sizeof(st->acct.error), "The two passkeys differ. Type them again.");
        wipe(p);
        st->acct.field = 1;
        return;
    }
    bool ok = true;
    if (p->cfg.fuzz_steps == 0) {
        tr_jb_t jb;
        /* Never grows, which would leave copies behind */
        tr_jb_init(&jb, (sizeof(p->passkey.text) + sizeof(st->acct.user)) * 6 + 256);
        tr_jb_obj_begin(&jb);
        tr_jb_kv_str(&jb, "user", st->acct.user);
        tr_jb_kv_str(&jb, "passkey", p->passkey.text);
        tr_jb_obj_end(&jb);
        ok = send_built(p, "/api/nearby/account", &jb, ACCOUNT_TIMEOUT_MS);
    }
    if (!ok) return; /* the host says why; what was typed stays */
    snprintf(st->account_user, sizeof(st->account_user), "%s", st->acct.user);
    st->setup_done = true;
    show(p, st->acct.changing ? TR_PANEL_SHEET_SETTINGS : TR_PANEL_SHEET_NONE);
}

/* Later on the first setup, Cancel on a change */
static void leave_setup(tr_wl_panel_t *p) {
    tr_panel_state_t *st = &p->state;
    if (st->acct.changing) {
        show(p, TR_PANEL_SHEET_SETTINGS);
        return;
    }
    if (!st->setup_done) {
        if (!set(p, "/api/nearby/account", "later", NULL, true)) tr_panel_show_toast(p, st->acct.error, 5000);
        else st->setup_done = true;
    }
    show(p, TR_PANEL_SHEET_NONE);
}

static void remove_chosen(tr_wl_panel_t *p) {
    tr_panel_state_t *st = &p->state;
    if (strcmp(st->acct.removing, TR_ACCOUNT_ITEM) == 0) {
        if (set(p, "/api/nearby/account", "user", NULL, false)) st->account_user[0] = '\0';
    } else if (set(p, "/api/nearby/unpair", "id", st->acct.removing, false)) {
        for (size_t i = 0; i < st->nearby_paired_count; ++i) {
            if (strcmp(st->nearby_paired[i].id, st->acct.removing) != 0) continue;
            st->nearby_paired_count--;
            memmove(&st->nearby_paired[i], &st->nearby_paired[i + 1],
                    (st->nearby_paired_count - i) * sizeof(st->nearby_paired[0]));
            break;
        }
    }
    st->acct.removing[0] = '\0';
}

void tr_panel_account_click(tr_wl_panel_t *p, int button) {
    tr_panel_state_t *st = &p->state;
    if (st->acct.sheet == TR_PANEL_SHEET_NONE || tr_panel_monotonic_ms() - st->acct.moved_ms < SETTLE_MS) return;
    if (button >= TR_ACCOUNT_BTN_ROW) {
        size_t i = (size_t)(button - TR_ACCOUNT_BTN_ROW);
        if (i < st->nearby_paired_count) {
            snprintf(st->acct.removing, sizeof(st->acct.removing), "%s", st->nearby_paired[i].id);
        }
    } else if (button >= TR_ACCOUNT_BTN_FIELD) {
        st->acct.field = button - TR_ACCOUNT_BTN_FIELD;
        tr_panel_typing_reset(p->passkey.typing);
    } else if (button >= TR_ACCOUNT_BTN_WHO && button < TR_ACCOUNT_BTN_WHO + 3) {
        int who = button - TR_ACCOUNT_BTN_WHO;
        if (set(p, "/api/nearby/who", "who", tr_panel_who_names[who], false)) st->nearby_who = (tr_panel_who_t)who;
    } else {
        switch (button) {
        case TR_ACCOUNT_BTN_CLOSE:
            if (st->acct.sheet == TR_PANEL_SHEET_SETUP) leave_setup(p);
            else show(p, TR_PANEL_SHEET_NONE);
            break;
        case TR_ACCOUNT_BTN_SAVE:
            save(p);
            break;
        case TR_ACCOUNT_BTN_CHANGE:
            open_change(p);
            break;
        case TR_ACCOUNT_BTN_REMOVE:
            snprintf(st->acct.removing, sizeof(st->acct.removing), TR_ACCOUNT_ITEM);
            break;
        case TR_ACCOUNT_BTN_KEEP:
            st->acct.removing[0] = '\0';
            break;
        case TR_ACCOUNT_BTN_CONFIRM:
            remove_chosen(p);
            break;
        }
    }
    redraw(p);
}

bool tr_panel_account_scroll(tr_wl_panel_t *p, double delta) {
    tr_panel_state_t *st = &p->state;
    if (st->acct.sheet == TR_PANEL_SHEET_NONE) return false;
    if (st->acct.sheet != TR_PANEL_SHEET_SETTINGS) return true;
    if (delta > 0 && st->acct.top + p->layout.pairing_rows < st->nearby_paired_count) st->acct.top++;
    if (delta < 0 && st->acct.top > 0) st->acct.top--;
    redraw(p);
    return true;
}

/* ---- typing ---- */

static size_t characters(const char *text) {
    size_t n = 0;
    for (; *text; ++text) n += ((unsigned char)*text & 0xC0) != 0x80;
    return n;
}

/* The buffer of the chosen field, its size and how many characters it may hold */
static char *field(tr_wl_panel_t *p, size_t *cap, size_t *most) {
    if (p->state.acct.field == 0) {
        *cap = sizeof(p->state.acct.user);
        *most = USER_MAX;
        return p->state.acct.user;
    }
    *cap = sizeof(p->passkey.text);
    *most = PASSKEY_MAX;
    return p->state.acct.field == 1 ? p->passkey.text : p->passkey.first;
}

static void count(tr_wl_panel_t *p) {
    p->state.acct.typed = characters(p->passkey.text);
    p->state.acct.repeated = characters(p->passkey.first);
}

static void add_typed(tr_wl_panel_t *p, const char *text) {
    size_t cap, most;
    char *into = field(p, &cap, &most);
    size_t have = strlen(into), len = strlen(text), chars = characters(text);
    if (chars == 0 || characters(into) + chars > most || have + len >= cap) return;
    memcpy(into + have, text, len + 1);
    count(p);
}

static void remove_last(tr_wl_panel_t *p) {
    size_t cap, most;
    char *from = field(p, &cap, &most);
    size_t len = strlen(from);
    if (len == 0) return;
    char removed;
    do {
        removed = from[--len];
        from[len] = '\0';
    } while (len > 0 && ((unsigned char)removed & 0xC0) == 0x80);
    count(p);
}

bool tr_panel_account_key(tr_wl_panel_t *p, uint32_t key) {
    tr_panel_state_t *st = &p->state;
    if (st->acct.sheet == TR_PANEL_SHEET_NONE || st->issue_sheet_open || st->update_sheet_open) return false;
    if (key == TR_KEY_ESC) {
        tr_panel_account_click(p, TR_ACCOUNT_BTN_CLOSE);
        return true;
    }
    if (st->acct.sheet != TR_PANEL_SHEET_SETUP) return false;
    if ((p->kbd_mods & (0x04U | 0x08U | 0x40U)) != 0) return key != TR_KEY_Q; /* Ctrl, Alt, Super */
    if (!st->acct.can_type || !p->passkey.typing) return true;
    if (key == TR_KEY_TAB || key == TR_KEY_ENTER || key == TR_KEY_KPENTER) {
        if (key != TR_KEY_TAB && st->acct.field == 2) {
            tr_panel_account_click(p, TR_ACCOUNT_BTN_SAVE);
            return true;
        }
        st->acct.field = (st->acct.field + 1) % 3;
        tr_panel_typing_reset(p->passkey.typing);
    } else if (key == TR_KEY_BACKSPACE) {
        st->acct.error[0] = '\0';
        tr_panel_typing_reset(p->passkey.typing);
        remove_last(p);
    } else {
        char text[32];
        st->acct.error[0] = '\0';
        tr_panel_typing_key(p->passkey.typing, key, text);
        add_typed(p, text);
        explicit_bzero(text, sizeof(text));
    }
    p->dirty = true;
    return true;
}
