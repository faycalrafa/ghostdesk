#include "tr_nearby_account.h"

#include "tr_nearby_text.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <openssl/crypto.h>
#include <openssl/evp.h>

#define FILE_MAX 65536 /* more than 128 devices with the longest names need */
#define ROUNDS 600000
#define SALT_PREFIX "ghostdesk-account|"
#define USER_PROBLEM "A username needs 2 to 32 characters."
#define PASSKEY_PROBLEM "A passkey needs 8 to 64 characters."

/* The code point at `*s`, which moves on; -1 for anything that is not UTF-8. */
static long next_point(const unsigned char **s) {
    static const long lowest[] = {0, 0, 0x80, 0x800, 0x10000};
    const unsigned char *p = *s;
    int n = p[0] < 0x80 ? 1 : p[0] >= 0xF0 ? 4 : p[0] >= 0xE0 ? 3 : 2;
    if (p[0] >= 0x80 && (p[0] < 0xC2 || p[0] > 0xF4)) return -1;
    long cp = n == 1 ? p[0] : p[0] & (0x7F >> n);
    for (int i = 1; i < n; ++i) {
        if ((p[i] & 0xC0) != 0x80) return -1;
        cp = cp << 6 | (p[i] & 0x3F);
    }
    if (cp < lowest[n] || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) return -1;
    *s = p + n;
    return cp;
}

bool tr_nearby_user_clean(const char *in, char out[TR_NEARBY_USER_CAP]) {
    char found[TR_NEARBY_USER_CAP];
    out[0] = '\0';
    if (!in) return false;
    while (*in == ' ') ++in;
    size_t len = strlen(in);
    while (len > 0 && in[len - 1] == ' ') --len;
    if (len >= sizeof(found)) return false;
    memcpy(found, in, len);
    found[len] = '\0';
    size_t points = 0;
    for (const unsigned char *s = (const unsigned char *)found; *s; ++points) {
        long cp = next_point(&s);
        if (cp < 0x20 || (cp >= 0x7F && cp < 0xA0) || (cp >= 0x300 && cp < 0x370)) return false;
    }
    if (points < 2 || points > 32) return false;
    memcpy(out, found, len + 1);
    return true;
}

static void fold(const char *user, char out[TR_NEARBY_USER_CAP]) {
    size_t i = 0;
    for (; user[i] && i + 1 < TR_NEARBY_USER_CAP; ++i) {
        out[i] = user[i] >= 'A' && user[i] <= 'Z' ? (char)(user[i] - 'A' + 'a') : user[i];
    }
    out[i] = '\0';
}

bool tr_nearby_user_equal(const char *a, const char *b) {
    char one[TR_NEARBY_USER_CAP], two[TR_NEARBY_USER_CAP];
    if (!a || !b || !a[0] || !b[0]) return false;
    fold(a, one);
    fold(b, two);
    return strcmp(one, two) == 0;
}

const char *tr_nearby_passkey_chars(const char *passkey) {
    const unsigned char *s = (const unsigned char *)(passkey ? passkey : "");
    for (size_t i = 0; s[i]; ++i) {
        if (s[i] < 0x20 || s[i] == 0x7F || (s[i] == 0xC2 && s[i + 1] >= 0x80 && s[i + 1] < 0xA0)) {
            return "A passkey cannot contain control characters.";
        }
        if ((s[i] == 0xCC && s[i + 1] >= 0x80) || (s[i] == 0xCD && s[i + 1] >= 0x80 && s[i + 1] < 0xB0)) {
            return "This passkey contains an accent that not every device can type. Choose another character.";
        }
    }
    return NULL;
}

const char *tr_nearby_account_problem(const char *user, const char *passkey) {
    char clean[TR_NEARBY_USER_CAP];
    if (!tr_nearby_user_clean(user, clean)) return USER_PROBLEM;
    const char *why = tr_nearby_passkey_chars(passkey);
    if (why) return why;
    size_t points = 0;
    for (const char *p = passkey ? passkey : ""; *p; ++p) points += (*p & 0xC0) != 0x80;
    if (points < 8 || !tr_nearby_passkey_valid(passkey)) return PASSKEY_PROBLEM;
    return tr_nearby_easy_passkey(passkey);
}

bool tr_nearby_account_make(const char *user, const char *passkey, tr_nearby_account_t *out) {
    memset(out, 0, sizeof(*out));
    if (tr_nearby_account_problem(user, passkey) || !tr_nearby_user_clean(user, out->user)) return false;
    char salt[sizeof(SALT_PREFIX) + TR_NEARBY_USER_CAP], folded[TR_NEARBY_USER_CAP];
    fold(out->user, folded);
    int salt_len = snprintf(salt, sizeof(salt), SALT_PREFIX "%s", folded);
    uint8_t raw[32];
    bool ok = PKCS5_PBKDF2_HMAC(passkey, (int)strlen(passkey), (const unsigned char *)salt, salt_len, ROUNDS,
                                EVP_sha256(), sizeof(raw), raw) == 1;
    for (size_t i = 0; ok && i < sizeof(raw); ++i) snprintf(out->secret + i * 2, 3, "%02x", raw[i]);
    OPENSSL_cleanse(raw, sizeof(raw));
    ok = ok && tr_nearby_verifier_make(out->secret, NULL, &out->verifier);
    if (!ok) OPENSSL_cleanse(out, sizeof(*out));
    return ok;
}

bool tr_nearby_hex_read(const tr_jv_t *v, uint8_t *out, size_t len) {
    static const char digits[] = "0123456789abcdef";
    if (!tr_jv_is_str(v) || v->u.str.len != len * 2) return false;
    for (size_t i = 0; i < len * 2; ++i) {
        const char *p = v->u.str.s[i] ? strchr(digits, v->u.str.s[i]) : NULL;
        if (!p) return false;
        out[i / 2] = (uint8_t)(out[i / 2] << 4 | (p - digits));
    }
    return true;
}

void tr_nearby_hex_kv(tr_jb_t *jb, const char *key, const uint8_t *bytes, size_t len) {
    char hex[TR_NEARBY_SRP_LEN * 2 + 1];
    for (size_t i = 0; i < len; ++i) snprintf(hex + i * 2, 3, "%02x", bytes[i]);
    tr_jb_kv_str(jb, key, hex);
}

char *tr_nearby_account_json(const tr_nearby_account_t *account, size_t *len) {
    tr_jb_t jb;
    tr_jb_init(&jb, 1024); /* never grows, so no copy of the secret is left behind */
    tr_jb_obj_begin(&jb);
    tr_jb_kv_str(&jb, "user", account->user);
    tr_jb_kv_str(&jb, "secret", account->secret);
    tr_nearby_hex_kv(&jb, "salt", account->verifier.salt, sizeof(account->verifier.salt));
    tr_nearby_hex_kv(&jb, "verifier", account->verifier.v, sizeof(account->verifier.v));
    tr_jb_obj_end(&jb);
    return tr_jb_take(&jb, len);
}

bool tr_nearby_account_parse(const tr_jv_t *root, tr_nearby_account_t *out) {
    memset(out, 0, sizeof(*out));
    const char *user = tr_jv_str(tr_jv_get(root, "user"), NULL);
    uint8_t secret[32];
    bool ok = user && tr_nearby_user_clean(user, out->user) && strcmp(user, out->user) == 0 &&
              tr_nearby_hex_read(tr_jv_get(root, "secret"), secret, sizeof(secret)) &&
              tr_nearby_hex_read(tr_jv_get(root, "salt"), out->verifier.salt, sizeof(out->verifier.salt)) &&
              tr_nearby_hex_read(tr_jv_get(root, "verifier"), out->verifier.v, sizeof(out->verifier.v)) &&
              tr_nearby_verifier_valid(&out->verifier);
    if (ok) memcpy(out->secret, tr_jv_str(tr_jv_get(root, "secret"), ""), TR_NEARBY_SECRET_CAP - 1);
    else memset(out, 0, sizeof(*out));
    OPENSSL_cleanse(secret, sizeof(secret));
    return ok;
}

/* Copies a string that is 1 to cap - 1 bytes long and holds no NUL. */
static bool copy_text(const tr_jv_t *v, char *out, size_t cap) {
    if (!tr_jv_is_str(v) || v->u.str.len == 0 || v->u.str.len >= cap ||
        strlen(v->u.str.s) != v->u.str.len) {
        return false;
    }
    memcpy(out, v->u.str.s, v->u.str.len + 1);
    return true;
}

bool tr_nearby_paired_valid(const tr_nearby_paired_t *d) {
    char code[TR_NEARBY_CODE_LEN + 1], user[TR_NEARBY_USER_CAP];
    return memchr(d->id, '\0', sizeof(d->id)) && tr_nearby_code(d->id, code) && d->name[0] &&
           memchr(d->name, '\0', sizeof(d->name)) && memchr(d->type, '\0', sizeof(d->type)) &&
           (strcmp(d->type, "desktop") == 0 || strcmp(d->type, "phone") == 0) && d->since >= 0 &&
           memchr(d->user, '\0', sizeof(d->user)) &&
           (!d->user[0] || (tr_nearby_user_clean(d->user, user) && strcmp(user, d->user) == 0));
}

static bool parse_paired(const tr_jv_t *v, tr_nearby_paired_t *d) {
    const tr_jv_t *since = tr_jv_get(v, "since"), *user = tr_jv_get(v, "user");
    bool unnamed = !user || (tr_jv_is_str(user) && user->u.str.len == 0);
    d->since = tr_jv_i64(since, -1);
    return tr_jv_is_int(since) && copy_text(tr_jv_get(v, "id"), d->id, sizeof(d->id)) &&
           copy_text(tr_jv_get(v, "name"), d->name, sizeof(d->name)) &&
           copy_text(tr_jv_get(v, "type"), d->type, sizeof(d->type)) &&
           (unnamed || copy_text(user, d->user, sizeof(d->user))) && tr_nearby_paired_valid(d);
}

bool tr_nearby_list_parse(const tr_jv_t *root, tr_nearby_list_t *out) {
    memset(out, 0, sizeof(*out));
    const tr_jv_t *paired = tr_jv_get(root, "paired"), *removed = tr_jv_get(root, "removed");
    size_t count = tr_jv_len(paired), gone = tr_jv_len(removed);
    if (!tr_jv_is_arr(paired) || !tr_jv_is_arr(removed) || count > TR_NEARBY_PAIRED_MAX ||
        gone > TR_NEARBY_PAIRED_MAX) {
        return false;
    }
    for (size_t i = 0; i < count; ++i) {
        tr_nearby_paired_t d = {0};
        if (!parse_paired(tr_jv_at(paired, i), &d)) return false;
        for (size_t k = 0; k < out->count; ++k) {
            if (strcmp(out->devices[k].id, d.id) == 0) return false;
        }
        out->devices[out->count++] = d;
    }
    for (size_t i = 0; i < gone; ++i) {
        char code[TR_NEARBY_CODE_LEN + 1], *id = out->removed[out->removed_count];
        if (!copy_text(tr_jv_at(removed, i), id, sizeof(out->removed[0])) || !tr_nearby_code(id, code)) return false;
        out->removed_count++;
    }
    return true;
}

char *tr_nearby_list_json(const tr_nearby_list_t *list, size_t *len) {
    tr_jb_t jb;
    tr_jb_init(&jb, 1024);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_arr_begin(&jb, "paired");
    for (size_t i = 0; i < list->count; ++i) {
        const tr_nearby_paired_t *d = &list->devices[i];
        tr_jb_obj_begin(&jb);
        tr_jb_kv_str(&jb, "id", d->id);
        tr_jb_kv_str(&jb, "name", d->name);
        tr_jb_kv_str(&jb, "user", d->user);
        tr_jb_kv_str(&jb, "type", d->type);
        tr_jb_kv_int(&jb, "since", d->since);
        tr_jb_obj_end(&jb);
    }
    tr_jb_arr_end(&jb);
    tr_jb_kv_arr_begin(&jb, "removed");
    for (size_t i = 0; i < list->removed_count; ++i) tr_jb_str(&jb, list->removed[i]);
    tr_jb_arr_end(&jb);
    tr_jb_obj_end(&jb);
    return tr_jb_take(&jb, len);
}

tr_nearby_file_result_t tr_nearby_file_read(const char *path, tr_jv_t **root) {
    *root = NULL;
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0) {
        return errno == ENOENT                                      ? TR_NEARBY_FILE_MISSING
               : errno == ELOOP || errno == ENXIO || errno == EACCES ? TR_NEARBY_FILE_DAMAGED
                                                                     : TR_NEARBY_FILE_FAILED;
    }
    struct stat st;
    char *buf = malloc(FILE_MAX);
    tr_nearby_file_result_t res = buf && fstat(fd, &st) == 0 ? TR_NEARBY_FILE_OK : TR_NEARBY_FILE_FAILED;
    if (res == TR_NEARBY_FILE_OK && (!S_ISREG(st.st_mode) || st.st_uid != geteuid())) res = TR_NEARBY_FILE_DAMAGED;
    if (res == TR_NEARBY_FILE_OK && (st.st_mode & 077) != 0 && fchmod(fd, 0600) != 0) res = TR_NEARBY_FILE_FAILED;
    size_t len = 0;
    while (res == TR_NEARBY_FILE_OK && len < FILE_MAX) {
        ssize_t n = read(fd, buf + len, FILE_MAX - len);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) res = TR_NEARBY_FILE_FAILED;
        if (n <= 0) break;
        len += (size_t)n;
    }
    close(fd);
    if (res == TR_NEARBY_FILE_OK) {
        *root = len < FILE_MAX ? tr_json_parse(buf, len) : NULL;
        if (!*root) res = TR_NEARBY_FILE_DAMAGED;
    }
    if (buf) OPENSSL_cleanse(buf, len);
    free(buf);
    return res;
}
