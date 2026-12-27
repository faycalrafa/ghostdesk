/* One message of the chat: its text rules, its JSON and the reading of it. */

#include "gd_chat_store.h"

#include <stdlib.h>
#include <string.h>

#define NUMBER_MAX (((int64_t)1 << 53) - 1)
#define NAME_MAX_BYTES 255

static const char *const STATES[] = {"waiting", "delivered", "seen", "new", "read"};
static const char *const KINDS[] = {"text", "file", "voice", "react", "ask", "call"};

bool gd_chat_id_ok(const char *id) {
    return id && strlen(id) == GD_CHAT_ID_LEN && strspn(id, "0123456789abcdef") == GD_CHAT_ID_LEN;
}

/* One code point at `s`; its length in bytes, or 0 when it is not UTF-8. */
static size_t point(const unsigned char *s, size_t left, uint32_t *cp) {
    size_t len = s[0] < 0x80 ? 1 : (s[0] & 0xE0) == 0xC0 ? 2 : (s[0] & 0xF0) == 0xE0 ? 3 : (s[0] & 0xF8) == 0xF0 ? 4 : 0;
    if (len == 0 || len > left) return 0;
    static const uint32_t least[] = {0, 0, 0x80, 0x800, 0x10000};
    uint32_t c = len == 1 ? s[0] : s[0] & (0x7Fu >> len);
    for (size_t i = 1; i < len; ++i) {
        if ((s[i] & 0xC0) != 0x80) return 0;
        c = c << 6 | (s[i] & 0x3F);
    }
    if (c < least[len] || c > 0x10FFFF || (c >= 0xD800 && c <= 0xDFFF)) return 0;
    *cp = c;
    return len;
}

size_t gd_chat_text_clean(const char *in, size_t len, char *out) {
    size_t o = 0, points = 0;
    for (size_t i = 0, step; i < len; i += step, ++points) {
        uint32_t c = 0;
        step = point((const unsigned char *)in + i, len - i, &c);
        if (!step || points >= GD_CHAT_TEXT_MAX) return 0;
        if ((c < 0x20 && c != '\n' && c != '\t') || (c >= 0x7F && c <= 0x9F)) {
            out[o++] = ' ';
        } else {
            memcpy(out + o, in + i, step);
            o += step;
        }
    }
    out[o] = '\0';
    return points;
}

size_t gd_chat_text_cut(const char *text, size_t points) {
    size_t i = 0;
    for (; text[i]; ++i) {
        if (((unsigned char)text[i] & 0xC0) != 0x80 && points-- == 0) break;
    }
    return i;
}

/* ---- reading ---- */

/* The text of a message of this kind, cleaned; NULL when the kind does not allow it. */
static char *take_text(const tr_jv_t *v, gd_chat_kind_t kind, bool gone) {
    if (!tr_jv_is_str(v)) return NULL;
    char *clean = malloc(v->u.str.len + 1);
    if (!clean) return NULL;
    size_t len = v->u.str.len, points = gone ? 0 : gd_chat_text_clean(v->u.str.s, len, clean);
    bool ok = gone || points > 0;
    if (!points) clean[0] = '\0';
    if (!gone) {
        if (kind == GD_KIND_FILE || kind == GD_KIND_VOICE) {
            ok = len == 0 || (points > 0 && points <= GD_CHAT_CAPTION_MAX);
        } else if (kind == GD_KIND_REACT) {
            ok = len == 0 || (points > 0 && strlen(clean) <= 32);
        } else if (kind == GD_KIND_ASK) {
            ok = !strcmp(clean, "control") || !strcmp(clean, "screen") || !strcmp(clean, "folders");
        }
    }
    if (!ok) {
        free(clean);
        return NULL;
    }
    return clean;
}

/* An optional string: absent leaves `out` empty. */
static bool take_str(const tr_jv_t *v, char *out, size_t min, size_t max, const char *set) {
    if (!v) return true;
    if (!tr_jv_is_str(v) || v->u.str.len < min || v->u.str.len > max || strlen(v->u.str.s) != v->u.str.len ||
        strspn(v->u.str.s, set) != v->u.str.len) {
        return false;
    }
    memcpy(out, v->u.str.s, v->u.str.len + 1);
    return true;
}

static bool take_num(const tr_jv_t *v, int64_t max, int64_t *out) {
    if (!v) return true;
    if (!tr_jv_is_int(v) || tr_jv_i64(v, -1) < 0 || tr_jv_i64(v, -1) > max) return false;
    *out = tr_jv_i64(v, 0);
    return true;
}

static bool name_ok(const tr_jv_t *v) {
    if (!tr_jv_is_str(v) || !v->u.str.len || v->u.str.len > NAME_MAX_BYTES || strlen(v->u.str.s) != v->u.str.len) {
        return false;
    }
    for (size_t i = 0, step; i < v->u.str.len; i += step) {
        uint32_t cp;
        step = point((const unsigned char *)v->u.str.s + i, v->u.str.len - i, &cp);
        if (!step) return false;
    }
    return true;
}

static gd_chat_file_t *take_file(const tr_jv_t *v) {
    static const char hex[] = "0123456789abcdef";
    static const char b64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/=";
    const tr_jv_t *name = tr_jv_get(v, "name"), *thumb = tr_jv_get(v, "thumb");
    gd_chat_file_t *f = tr_jv_is_obj(v) && name_ok(name) ? calloc(1, sizeof(*f)) : NULL;
    if (!f) return NULL;
    int64_t size = 0, w = 0, h = 0, ms = 0;
    bool ok = take_str(tr_jv_get(v, "mime"), f->mime, 3, 100, "abcdefghijklmnopqrstuvwxyz0123456789.+/-") &&
              f->mime[0] && take_num(tr_jv_get(v, "size"), NUMBER_MAX, &size) && size > 0 &&
              take_str(tr_jv_get(v, "sha"), f->sha, 64, 64, hex) &&
              take_str(tr_jv_get(v, "holder"), f->holder, GD_CHAT_ID_LEN, GD_CHAT_ID_LEN, hex) &&
              take_num(tr_jv_get(v, "w"), INT32_MAX, &w) && take_num(tr_jv_get(v, "h"), INT32_MAX, &h) &&
              take_num(tr_jv_get(v, "ms"), NUMBER_MAX, &ms) &&
              (size <= (int64_t)GD_CHAT_SMALL ? f->sha[0] && !f->holder[0] : !f->sha[0] && f->holder[0]);
    if (ok && thumb) {
        ok = tr_jv_is_str(thumb) && thumb->u.str.len > 0 && thumb->u.str.len <= GD_CHAT_THUMB_MAX &&
             thumb->u.str.len % 4 == 0 && strspn(thumb->u.str.s, b64) == thumb->u.str.len &&
             (f->thumb = strdup(thumb->u.str.s));
    }
    f->size = (uint64_t)size;
    f->w = (int)w;
    f->h = (int)h;
    f->ms = ms;
    if (ok) ok = (f->name = strdup(name->u.str.s)) != NULL;
    if (!ok) {
        free(f->thumb);
        free(f);
        return NULL;
    }
    return f;
}

bool gd_chat_msg_parse(const tr_jv_t *v, gd_chat_msg_t *m) {
    memset(m, 0, sizeof(*m));
    const tr_jv_t *out = tr_jv_get(v, "out"), *at = tr_jv_get(v, "at"), *file = tr_jv_get(v, "file");
    const char *id = tr_jv_str(tr_jv_get(v, "id"), ""), *state = tr_jv_str(tr_jv_get(v, "state"), "");
    const char *kind = tr_jv_str(tr_jv_get(v, "kind"), "text");
    size_t s = 0, k = 0;
    while (s < 5 && strcmp(STATES[s], state) != 0) ++s;
    while (k < 6 && strcmp(KINDS[k], kind) != 0) ++k;
    if (!gd_chat_id_ok(id) || s == 5 || !tr_jv_is_bool(out) || !tr_jv_is_int(at) ||
        tr_jv_bool(out, false) != (s <= GD_CHAT_SEEN)) {
        return false;
    }
    memcpy(m->id, id, sizeof(m->id));
    m->out = tr_jv_bool(out, false);
    m->state = (gd_chat_state_t)s;
    m->at = tr_jv_i64(at, 0);
    m->kind = k < 6 ? (gd_chat_kind_t)k : GD_KIND_TEXT;
    m->told = tr_jv_bool(tr_jv_get(v, "told"), false);
    m->gone = tr_jv_bool(tr_jv_get(v, "gone"), false);
    m->lost = tr_jv_bool(tr_jv_get(v, "lost"), false);
    m->held = tr_jv_bool(tr_jv_get(v, "held"), false);
    int64_t c = 0;
    m->sort = m->at;
    bool ok = take_str(tr_jv_get(v, "reply"), m->reply, GD_CHAT_ID_LEN, GD_CHAT_ID_LEN, "0123456789abcdef") &&
              take_num(tr_jv_get(v, "c"), NUMBER_MAX, &c);
    if (tr_jv_is_int(tr_jv_get(v, "sort"))) m->sort = tr_jv_i64(tr_jv_get(v, "sort"), m->at);
    m->c = (uint64_t)c;
    if (ok && m->kind == GD_KIND_CALL) {
        ok = take_num(tr_jv_get(v, "ms"), NUMBER_MAX, &m->ms) &&
             take_str(tr_jv_get(v, "why"), m->why, 0, sizeof(m->why) - 1, "abcdefghijklmnopqrstuvwxyz");
    }
    bool carries = m->kind == GD_KIND_FILE || m->kind == GD_KIND_VOICE;
    if (ok && carries && !m->gone) ok = (m->file = take_file(file)) != NULL;
    if (ok && m->kind == GD_KIND_REACT && !m->reply[0]) ok = false;
    if (ok) ok = (m->text = take_text(tr_jv_get(v, "text"), m->kind, m->gone)) != NULL;
    if (!ok) gd_chat_msg_free(m);
    return ok;
}

void gd_chat_msg_free(gd_chat_msg_t *m) {
    if (m->file) {
        free(m->file->name);
        free(m->file->thumb);
        free(m->file);
    }
    free(m->text);
    memset(m, 0, sizeof(*m));
}

bool gd_chat_msg_copy(gd_chat_msg_t *to, const gd_chat_msg_t *from) {
    gd_chat_msg_t m = *from;
    m.file = NULL;
    m.text = strdup(from->text ? from->text : "");
    bool ok = m.text != NULL;
    if (ok && from->file) {
        ok = (m.file = malloc(sizeof(*m.file))) != NULL;
        if (ok) {
            *m.file = *from->file;
            m.file->name = strdup(from->file->name ? from->file->name : "");
            m.file->thumb = from->file->thumb ? strdup(from->file->thumb) : NULL;
            ok = m.file->name && (!from->file->thumb || m.file->thumb);
        }
    }
    if (!ok) gd_chat_msg_free(&m);
    else *to = m;
    return ok;
}

/* ---- writing ---- */

static void file_json(tr_jb_t *jb, const gd_chat_file_t *f, const gd_chat_view_t *view) {
    tr_jb_kv_obj_begin(jb, "file");
    tr_jb_kv_str(jb, "name", f->name);
    tr_jb_kv_str(jb, "mime", f->mime);
    tr_jb_kv_uint(jb, "size", f->size);
    if (f->sha[0]) tr_jb_kv_str(jb, "sha", f->sha);
    if (f->w) tr_jb_kv_int(jb, "w", f->w);
    if (f->h) tr_jb_kv_int(jb, "h", f->h);
    if (f->ms) tr_jb_kv_int(jb, "ms", f->ms);
    if (f->thumb) tr_jb_kv_str(jb, "thumb", f->thumb);
    if (f->holder[0]) tr_jb_kv_str(jb, "holder", f->holder);
    if (view) {
        tr_jb_kv_bool(jb, "here", view->here);
        tr_jb_kv_bool(jb, "saved", view->saved);
    }
    tr_jb_obj_end(jb);
}

/* The fields the page and the line share. */
static void common_json(tr_jb_t *jb, const gd_chat_msg_t *m, size_t max_points, const gd_chat_view_t *view) {
    tr_jb_kv_str(jb, "id", m->id);
    tr_jb_kv_bool(jb, "out", m->out);
    tr_jb_key(jb, "text");
    tr_jb_strn(jb, m->text, gd_chat_text_cut(m->text, max_points));
    tr_jb_kv_int(jb, "at", m->at);
    tr_jb_kv_str(jb, "state", STATES[m->state]);
    if (m->kind != GD_KIND_TEXT) tr_jb_kv_str(jb, "kind", KINDS[m->kind]);
    if (m->reply[0]) tr_jb_kv_str(jb, "reply", m->reply);
    if (m->kind == GD_KIND_CALL) {
        tr_jb_kv_int(jb, "ms", m->ms);
        tr_jb_kv_str(jb, "why", m->why);
    }
    if (m->file) file_json(jb, m->file, view);
    if (m->gone) tr_jb_kv_bool(jb, "gone", true);
    if (m->lost) tr_jb_kv_bool(jb, "lost", true);
    if (m->held) tr_jb_kv_bool(jb, "held", true);
}

void gd_chat_msg_json(tr_jb_t *jb, const gd_chat_msg_t *m, size_t max_points, const gd_chat_view_t *view) {
    tr_jb_obj_begin(jb);
    common_json(jb, m, max_points, view);
    if (view) {
        tr_jb_kv_str(jb, "mine", view->mine);
        tr_jb_kv_str(jb, "theirs", view->theirs);
    }
    tr_jb_obj_end(jb);
}

void gd_chat_msg_line(tr_jb_t *jb, const gd_chat_msg_t *m) {
    tr_jb_obj_begin(jb);
    common_json(jb, m, GD_CHAT_TEXT_MAX, NULL);
    tr_jb_kv_int(jb, "sort", m->sort);
    if (m->told) tr_jb_kv_bool(jb, "told", true);
    tr_jb_kv_uint(jb, "c", m->c);
    tr_jb_obj_end(jb);
}
