#include "tr_nearby_text.h"

#include <stdio.h>
#include <string.h>

#define SHOWN_MAX 60
#define MARKS_MAX 2   /* in a row: more could cover the lines around them */
#define SHOWN_TAIL 29 /* with "…" and the start: 60 */

typedef struct {
    uint32_t from, to;
} range_t;

static bool in_ranges(uint32_t cp, const range_t *r, size_t count) {
    for (size_t i = 0; i < count; ++i) {
        if (cp >= r[i].from && cp <= r[i].to) return true;
    }
    return false;
}
#define IN(cp, ranges) in_ranges(cp, ranges, sizeof(ranges) / sizeof((ranges)[0]))

/* Control characters, line and paragraph separators, marks that reorder text, and
 * characters nobody can see. */
static const range_t k_dropped[] = {
    {0x00, 0x1F},     {0x7F, 0x9F},     {0xAD, 0xAD},     {0x34F, 0x34F},     {0x61C, 0x61C},
    {0x180B, 0x180F}, {0x200B, 0x200F}, {0x2028, 0x202E}, {0x2060, 0x206F},   {0xFEFF, 0xFEFF},
    {0xFFF0, 0xFFFB}, {0x17B4, 0x17B5}, {0xFE00, 0xFE0F}, {0x1BCA0, 0x1BCA3}, {0x1D173, 0x1D17A},
    {0xE0000, 0xE0FFF},
};
#include "tr_nearby_marks.h"

/* Everything that looks like empty space */
static const range_t k_blank[] = {
    {0x20, 0x20},     {0xA0, 0xA0},     {0x115F, 0x1160}, {0x1680, 0x1680}, {0x2000, 0x200A},
    {0x202F, 0x202F}, {0x205F, 0x205F}, {0x2800, 0x2800}, {0x3000, 0x3000}, {0x3164, 0x3164},
    {0xFFA0, 0xFFA0},
};

/* Everything that looks like a dash */
static const range_t k_dashes[] = {
    {0x2D, 0x2D},     {0xAF, 0xAF},     {0x2C9, 0x2C9},   {0x2CD, 0x2CD},   {0x2D7, 0x2D7},
    {0x58A, 0x58A},   {0x5BE, 0x5BE},   {0x1173, 0x1173}, {0x1400, 0x1400}, {0x1806, 0x1806},
    {0x2010, 0x2015}, {0x203E, 0x203E}, {0x2043, 0x2043}, {0x207B, 0x207B}, {0x208B, 0x208B},
    {0x2212, 0x2212}, {0x23AF, 0x23AF}, {0x23E4, 0x23E4}, {0x2500, 0x2501}, {0x2796, 0x2796},
    {0x2E17, 0x2E17}, {0x2E1A, 0x2E1A}, {0x2E3A, 0x2E3B}, {0x2E40, 0x2E40}, {0x2F00, 0x2F00},
    {0x301C, 0x301C}, {0x3030, 0x3030}, {0x30A0, 0x30A0}, {0x30FC, 0x30FC}, {0x3161, 0x3161},
    {0x4E00, 0x4E00}, {0xFE31, 0xFE32}, {0xFE58, 0xFE58}, {0xFE63, 0xFE63}, {0xFF0D, 0xFF0D},
    {0xFF70, 0xFF70}, {0xFFDA, 0xFFDA}, {0x10110, 0x10110}, {0x10EAD, 0x10EAD},
};

/* ---- device codes in names ---- */

/* Also written full-width, in a mathematical alphabet, or with letters of Greek and
 * Cyrillic that look the same. */
static bool is_hex(uint32_t cp) {
    if (cp >= 0xFF01 && cp <= 0xFF5E) cp -= 0xFEE0;
    if (cp >= 0x1D7CE && cp <= 0x1D7FF) return true;
    if (cp >= 0x1D400 && cp <= 0x1D6A3) return (cp - 0x1D400) % 26 < 6;
    static const uint32_t alike[] = {0x391, 0x392, 0x395, 0x3F9, 0x410, 0x412, 0x415,
                                     0x421, 0x430, 0x435, 0x441, 0x3F2};
    for (size_t i = 0; i < sizeof(alike) / sizeof(alike[0]); ++i) {
        if (cp == alike[i]) return true;
    }
    return (cp >= '0' && cp <= '9') || (cp >= 'a' && cp <= 'f') || (cp >= 'A' && cp <= 'F');
}

static bool is_decimal(uint32_t cp) {
    return (cp >= '0' && cp <= '9') || (cp >= 0xFF10 && cp <= 0xFF19) || (cp >= 0x1D7CE && cp <= 0x1D7FF);
}

/* Codes mix both. Dates, photo names and words such as "Face Cafe" do not. */
static bool has_digit_and_letter(const uint32_t *cp, size_t from, size_t to) {
    bool digit = false, letter = false;
    for (; from < to; ++from) {
        if (!is_hex(cp[from])) continue;
        if (is_decimal(cp[from])) digit = true;
        else letter = true;
    }
    return digit && letter;
}

/* The end of the hex digits from `i` on, which may carry marks. */
static size_t digits_end(const uint32_t *cp, size_t count, size_t i, size_t *digits) {
    *digits = 0;
    while (i < count && (is_hex(cp[i]) || (*digits > 0 && IN(cp[i], k_marks)))) {
        *digits += is_hex(cp[i++]);
    }
    return i;
}

static size_t joiners_end(const uint32_t *cp, size_t count, size_t i) {
    while (i < count && (cp[i] == ' ' || IN(cp[i], k_dashes) || IN(cp[i], k_marks))) i++;
    return i;
}

/* The end of four groups of four digits, whatever single sign or space joins them; `i` if there are none. */
static size_t four_groups_end(const uint32_t *cp, size_t count, size_t i) {
    static const uint32_t signs[] = {'.', ',', ':', ';', '_', '/', '\\', '|', '+', '~', '*', 0xB7, 0x2022, 0x2219, 0x22C5, 0x30FB};
    size_t digits, at = i;
    for (int group = 0;; ++group) {
        size_t end = digits_end(cp, count, at, &digits);
        if (digits != 4) return i;
        if (group == 3) return end;
        at = joiners_end(cp, count, end);
        for (size_t s = 0; at < count && s < sizeof(signs) / sizeof(signs[0]); ++s) {
            if (cp[at] == signs[s]) {
                at = joiners_end(cp, count, at + 1);
                break;
            }
        }
        if (at == end) return i;
    }
}

/* Such as the end of "Code" */
static bool is_word(const uint32_t *cp, size_t from, size_t to) {
    if (to - from > 3) return false;
    while (from < to && (cp[from] | 0x20) >= 'a' && (cp[from] | 0x20) <= 'f') from++;
    return from == to;
}

/* The end of a run of digits, spaces and dashes at `i` that is as long as a code or a good
 * part of one; `i` if it is not: groups of four, 12 digits in a row, or 16 in other groups. */
static size_t long_run_end(const uint32_t *cp, size_t count, size_t i) {
    size_t digits, all, fours, end = digits_end(cp, count, i, &digits), four_end = end;
    if (digits >= 12) return end;
    all = digits;
    fours = digits == 4;
    size_t first = is_word(cp, i, end) ? digits : 0;
    for (size_t last = end;;) {
        size_t from = joiners_end(cp, count, last);
        size_t next = from > last ? digits_end(cp, count, from, &digits) : from;
        if (next == from) break;
        all += digits;
        if (digits == 4 && fours > 0 && four_end == last) {
            fours++;
            four_end = next;
        }
        end = last = next;
    }
    if (fours >= 4) return four_end;
    if (all >= 16) return first > 0 && all - first >= 16 ? i : end;
    return fours >= 2 ? four_end : i;
}

/* The end of what looks like a device code at `i`, where digits start; `i` if nothing does. */
static size_t code_end(const uint32_t *cp, size_t count, size_t i) {
    size_t end = four_groups_end(cp, count, i);
    if (end > i) return end;
    end = long_run_end(cp, count, i);
    return has_digit_and_letter(cp, i, end) ? end : i;
}

/* Puts "…" in place of every such run and returns the new count. */
static size_t hide_codes(uint32_t *cp, size_t count) {
    size_t out = 0;
    for (size_t i = 0; i < count;) {
        size_t digits, end = is_hex(cp[i]) ? code_end(cp, count, i) : i;
        if (end > i) {
            cp[out++] = 0x2026;
            i = end;
            continue;
        }
        end = digits_end(cp, count, i, &digits);
        if (end == i) end++;
        while (i < end) cp[out++] = cp[i++];
    }
    return out;
}

/* ---- names ---- */

static size_t put_utf8(char *out, uint32_t cp) {
    if (cp < 0x80) {
        out[0] = (char)cp;
        return 1;
    }
    size_t n = cp < 0x800 ? 2 : cp < 0x10000 ? 3 : 4;
    for (size_t i = n - 1; i > 0; --i, cp >>= 6) out[i] = (char)(0x80 | (cp & 0x3F));
    out[0] = (char)((0xF00u >> n) | cp);
    return n;
}

/* Moves `text` on by one character. */
static uint32_t next_char(const char **text) {
    const char *p = *text;
    unsigned char lead = (unsigned char)*p;
    size_t n = 1;
    while (((unsigned char)p[n] & 0xC0) == 0x80 && n < 4) n++;
    uint32_t cp = n == 1 ? lead : lead & (0x7Fu >> n);
    for (size_t i = 1; i < n; ++i) cp = cp << 6 | ((unsigned char)p[i] & 0x3F);
    *text += n;
    return cp;
}

void tr_nearby_display_name(const char *name, char *out, size_t cap) {
    uint32_t cps[TR_NEARBY_DISPLAY_CAP * 2];
    size_t count = 0, marks = 0;
    bool space = false;
    for (const char *p = name; *p && count + 2 < sizeof(cps) / sizeof(cps[0]);) {
        uint32_t cp = next_char(&p);
        if (IN(cp, k_blank)) {
            space = count > 0;
            marks = 0;
        } else if (!IN(cp, k_dropped)) {
            marks = IN(cp, k_marks) ? marks + 1 : 0;
            if (marks > MARKS_MAX) continue;
            if (space) cps[count++] = ' ';
            space = false;
            cps[count++] = cp;
        }
    }
    count = hide_codes(cps, count);
    if (count == 0) cps[count++] = '?';
    char text[SHOWN_MAX * 4 + 1];
    size_t len = 0;
    for (size_t i = 0; i < count; ++i) {
        if (count > SHOWN_MAX && i == SHOWN_MAX - SHOWN_TAIL - 1) {
            len += put_utf8(text + len, 0x2026);
            i = count - SHOWN_TAIL;
        }
        len += put_utf8(text + len, cps[i]);
    }
    text[len] = '\0';
    snprintf(out, cap, "%s", text);
}

void tr_nearby_quoted_name(const char *name, char *out, size_t cap) {
    char shown[TR_NEARBY_DISPLAY_CAP];
    tr_nearby_display_name(name, shown, sizeof(shown));
    size_t o = 0;
    out[o++] = '"';
    for (const char *p = shown; *p && o + 2 < cap;) {
        /* Its own quotes would seem to end it. */
        bool curly = strncmp(p, "\u201C", 3) == 0 || strncmp(p, "\u201D", 3) == 0;
        out[o++] = *p == '"' || curly ? '\'' : *p;
        p += curly ? 3 : 1;
    }
    out[o++] = '"';
    out[o] = '\0';
}

/* "·" (U+00B7) becomes a space, so that a part cannot pose as two. */
static void part(const char *text, char out[TR_NEARBY_DISPLAY_CAP]) {
    tr_nearby_display_name(text, out, TR_NEARBY_DISPLAY_CAP);
    for (char *p = out; (p = strstr(p, "\u00B7"));) {
        *p = ' ';
        memmove(p + 1, p + 2, strlen(p + 2) + 1);
    }
    char again[TR_NEARBY_DISPLAY_CAP]; /* joins the spaces that this left */
    memcpy(again, out, strlen(out) + 1);
    tr_nearby_display_name(again, out, TR_NEARBY_DISPLAY_CAP);
}

void tr_nearby_person(const char *user, const char *name, char *out) {
    char who[TR_NEARBY_DISPLAY_CAP], device[TR_NEARBY_DISPLAY_CAP];
    part(name, device);
    if (!user || !user[0]) {
        snprintf(out, TR_NEARBY_PERSON_CAP, "%s", device);
        return;
    }
    part(user, who);
    snprintf(out, TR_NEARBY_PERSON_CAP, "%s \u00B7 %s", who, device);
}

void tr_nearby_call_title(const char *name, char *out, size_t cap) {
    char shown[TR_NEARBY_DISPLAY_CAP];
    tr_nearby_display_name(name, shown, sizeof(shown));
    char safe[TR_NEARBY_DISPLAY_CAP * 5];
    tr_nearby_escape(shown, safe, sizeof(safe));
    snprintf(out, cap, "%s is calling", safe);
}

const char *tr_nearby_access_failure_text(const char *reason) {
    static const char *const texts[][2] = {
        {"declined", "The other computer refused."},
        {"cancelled", "The request was cancelled."},
        {"timeout", "Nobody answered in time."},
        {"busy", "The other computer is busy with other requests. Try again shortly."},
        {"limit", "Too many requests were not accepted. Try again in ten minutes."},
        {"hidden", "The other computer does not accept requests from this one."},
        {"unavailable", "The other computer cannot be reached that way."},
        {"invalid", "The devices did not understand each other. Update the app on both."},
        {"unreachable", "The other computer could not be reached."},
        {"identity", "Another device answered in its place."},
        {"connection", "The connection was lost."},
    };
    for (size_t i = 0; i < sizeof(texts) / sizeof(texts[0]); ++i) {
        if (strcmp(texts[i][0], reason) == 0) return texts[i][1];
    }
    return "The request failed.";
}

void tr_nearby_heading(int64_t count, char out[64]) {
    snprintf(out, 64, "A nearby device wants to send %lld file%s", (long long)count, count == 1 ? "" : "s");
}

void tr_nearby_escape(const char *text, char *out, size_t cap) {
    size_t o = 0;
    while (cap > 0 && *text) {
        const char *put = *text == '&' ? "&amp;" : *text == '<' ? "&lt;" : *text == '>' ? "&gt;" : NULL;
        size_t from = 1;
        if (!put) {
            while (((unsigned char)text[from] & 0xC0) == 0x80) from++;
        }
        size_t len = put ? strlen(put) : from;
        if (o + len >= cap) break;
        memcpy(out + o, put ? put : text, len);
        o += len;
        text += from;
    }
    if (cap > 0) out[o] = '\0';
}

const char *tr_nearby_state_name(tr_nearby_state_t state) {
    static const char *const names[] = {"waiting", "active", "done", "refused", "failed", "cancelled", "paused"};
    return (size_t)state < sizeof(names) / sizeof(names[0]) ? names[state] : "failed";
}

const char *tr_nearby_outcome_text(bool incoming, const char *state, const char *reason) {
    static const struct {
        const char *reason, *sending, *receiving;
    } texts[] = {
        {"declined", "The other device refused.", "The request was refused."},
        {"timeout", "Nobody answered in time.", "Nobody answered in time."},
        {"busy", "The other device is busy with other requests. Try again shortly.",
         "Too many requests are waiting."},
        {"limit", "Too many requests were not accepted. Try again in ten minutes.",
         "Too many requests were not accepted."},
        {"space", "The other device does not have enough free space.",
         "This computer does not have enough free space."},
        {"hidden", "The other device is hidden.", "This computer is hidden."},
        {"invalid", "The devices did not understand each other. Update the app on both.",
         "The devices did not understand each other. Update the app on both."},
        {"size", "A file changed while it was being sent.",
         "The transfer stopped before it was complete."},
        {"storage", "The files could not be read or saved.", "The files could not be saved."},
        {"unreachable", "The other device could not be reached.",
         "The other device could not be reached."},
        {"identity", "Another device answered in its place, so nothing was sent.",
         "Another device answered in its place."},
        {"connection", "The connection was lost.", "The connection was lost."},
    };
    if (strcmp(state, "done") == 0) return incoming ? "Saved in Downloads." : "Sent.";
    if (strcmp(state, "cancelled") == 0) return "The transfer was cancelled.";
    for (size_t i = 0; i < sizeof(texts) / sizeof(texts[0]); ++i) {
        if (strcmp(texts[i].reason, reason) == 0) {
            return incoming ? texts[i].receiving : texts[i].sending;
        }
    }
    return strcmp(state, "refused") == 0 ? "Refused." : "The transfer failed.";
}

const char *tr_nearby_pair_state_name(tr_nearby_pair_state_t state) {
    static const char *const names[] = {"connecting", "confirmed", "paired", "failed"};
    return (size_t)state < sizeof(names) / sizeof(names[0]) ? names[state] : "failed";
}

const char *tr_nearby_pair_failure_text(const char *reason) {
    static const char *const texts[][2] = {
        {"declined", "Pairing was refused."},
        {"cancelled", "Pairing was cancelled."},
        {"timeout", "Pairing was not confirmed in time."},
        {"busy", "The other device is busy with another pairing. Try again shortly."},
        {"limit", "Too many attempts failed. Try again later."},
        {"hidden", "The other device does not accept requests from this one."},
        {"nopasskey", "The other device has no username and passkey yet."},
        {"passkey", "The other device has another passkey."},
        {"version", "The other device needs Lightsout 1.9 or newer to pair."},
        {"invalid", "The devices did not understand each other. Update the app on both."},
        {"storage", "The pairing could not be saved. One of the devices may have too many paired devices."},
        {"unreachable", "The other device could not be reached."},
        {"identity", "Another device answered in its place, so nothing was paired."},
        {"connection", "The connection was lost."},
    };
    for (size_t i = 0; i < sizeof(texts) / sizeof(texts[0]); ++i) {
        if (strcmp(texts[i][0], reason) == 0) return texts[i][1];
    }
    return "Pairing failed.";
}

/* 1 when `b` comes after `a`, where 0 also comes after 9 as on a keyboard; -1 the other way
 * round, 0 when they are equal; otherwise 2. */
static int step(uint32_t a, uint32_t b) {
    if (a == b) return 0;
    if (b == a + 1 || (a == '9' && b == '0')) return 1;
    return a == b + 1 || (a == '0' && b == '9') ? -1 : 2;
}

const char *tr_nearby_easy_passkey(const char *passkey) {
    if (!passkey[0]) return NULL;
    uint32_t before = next_char(&passkey);
    int way = 2;
    for (bool first = true; *passkey; first = false) {
        uint32_t c = next_char(&passkey);
        int now = step(before, c);
        if (now == 2 || (!first && now != way)) return NULL;
        way = now;
        before = c;
    }
    return "This passkey is too easy to guess.";
}

void tr_nearby_size_text(uint64_t bytes, char out[24]) {
    static const char *const units[] = {"KB", "MB", "GB", "TB", "PB"};
    if (bytes < 1000) {
        snprintf(out, 24, "%u byte%s", (unsigned)bytes, bytes == 1 ? "" : "s");
        return;
    }
    double v = (double)bytes / 1000;
    size_t u = 0;
    while (v >= 999.95 && u < 4) {
        v /= 1000;
        u++;
    }
    snprintf(out, 24, "%.1f %s", v, units[u]);
}
