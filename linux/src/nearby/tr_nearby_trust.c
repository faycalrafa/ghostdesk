#include "tr_nearby_trust.h"

#include "tr_json.h"
#include "tr_settings.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <openssl/crypto.h>

#define FILE_MAX 65536 /* more than 64 devices with the longest names need */

struct tr_nearby_trust {
    pthread_mutex_t mu;
    char paired_path[PATH_MAX], who_path[PATH_MAX], passkey_path[PATH_MAX];
    bool paired_unread; /* a file is there but could not be read or set aside: never replace it */
    tr_nearby_paired_t devices[TR_NEARBY_PAIRED_MAX];
    size_t count;
    tr_nearby_who_t who;
    bool has_passkey;
    tr_nearby_verifier_t verifier;
};

typedef enum { READ_OK, READ_MISSING, READ_DAMAGED, READ_FAILED } read_result_t;

static const char *const who_names[] = {"everyone", "paired", "nobody"};

const char *tr_nearby_who_name(tr_nearby_who_t who) {
    return (size_t)who < 3 ? who_names[who] : "nobody";
}

bool tr_nearby_who_parse(const char *name, tr_nearby_who_t *out) {
    for (size_t i = 0; name && i < 3; ++i) {
        if (strcmp(name, who_names[i]) == 0) {
            *out = (tr_nearby_who_t)i;
            return true;
        }
    }
    return false;
}

/* Damaged: not JSON, or not a plain file of this user. The caller frees `root`. */
static read_result_t read_json(const char *path, tr_jv_t **root) {
    *root = NULL;
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0) {
        return errno == ENOENT ? READ_MISSING
               : errno == ELOOP || errno == ENXIO || errno == EACCES ? READ_DAMAGED : READ_FAILED;
    }
    struct stat st;
    char *buf = malloc(FILE_MAX);
    read_result_t res = buf && fstat(fd, &st) == 0 ? READ_OK : READ_FAILED;
    if (res == READ_OK && (!S_ISREG(st.st_mode) || st.st_uid != geteuid())) res = READ_DAMAGED;
    if (res == READ_OK && (st.st_mode & 077) != 0 && fchmod(fd, 0600) != 0) res = READ_FAILED;
    size_t len = 0;
    while (res == READ_OK && len < FILE_MAX) {
        ssize_t n = read(fd, buf + len, FILE_MAX - len);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) res = READ_FAILED;
        if (n <= 0) break;
        len += (size_t)n;
    }
    close(fd);
    if (res == READ_OK) {
        *root = len < FILE_MAX ? tr_json_parse(buf, len) : NULL;
        if (!*root) res = READ_DAMAGED;
    }
    free(buf);
    return res;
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

static bool valid_device(const tr_nearby_paired_t *d) {
    char code[TR_NEARBY_CODE_LEN + 1];
    return memchr(d->id, '\0', sizeof(d->id)) && tr_nearby_code(d->id, code) && d->name[0] &&
           memchr(d->name, '\0', sizeof(d->name)) && memchr(d->type, '\0', sizeof(d->type)) &&
           (strcmp(d->type, "desktop") == 0 || strcmp(d->type, "phone") == 0) && d->since >= 0;
}

static size_t find(const tr_nearby_trust_t *t, const char *id) {
    size_t i = 0;
    while (i < t->count && (!id || strcmp(t->devices[i].id, id) != 0)) ++i;
    return i;
}

/* One wrong entry makes the whole file damaged: nothing in it can be believed then. */
static bool parse_devices(tr_nearby_trust_t *t, const tr_jv_t *root) {
    size_t count = tr_jv_len(root);
    if (!tr_jv_is_arr(root) || count > TR_NEARBY_PAIRED_MAX) return false;
    for (size_t i = 0; i < count; ++i) {
        const tr_jv_t *v = tr_jv_at(root, i), *since = tr_jv_get(v, "since");
        tr_nearby_paired_t d = {.since = tr_jv_i64(since, -1)};
        if (!tr_jv_is_int(since) || !copy_text(tr_jv_get(v, "id"), d.id, sizeof(d.id)) ||
            !copy_text(tr_jv_get(v, "name"), d.name, sizeof(d.name)) ||
            !copy_text(tr_jv_get(v, "type"), d.type, sizeof(d.type)) || !valid_device(&d) ||
            find(t, d.id) < t->count) {
            return false;
        }
        t->devices[t->count++] = d;
    }
    return true;
}

static void load_devices(tr_nearby_trust_t *t) {
    tr_jv_t *root;
    read_result_t res = read_json(t->paired_path, &root);
    if (res == READ_OK && !parse_devices(t, root)) res = READ_DAMAGED;
    tr_json_free(root);
    if (res == READ_OK || res == READ_MISSING) return;
    memset(t->devices, 0, sizeof(t->devices));
    t->count = 0;
    char aside[PATH_MAX + 16];
    snprintf(aside, sizeof(aside), "%s.damaged", t->paired_path);
    t->paired_unread = res != READ_DAMAGED || rename(t->paired_path, aside) != 0;
    fprintf(stderr, "Nearby: the list of paired devices could not be read, so no device is paired%s%s\n",
            t->paired_unread ? "" : "; kept as ", t->paired_unread ? "" : aside);
}

static void load_who(tr_nearby_trust_t *t) {
    tr_jv_t *root;
    read_result_t res = read_json(t->who_path, &root);
    const tr_jv_t *who = tr_jv_get(root, "who"), *visible = tr_jv_get(root, "visible");
    t->who = TR_NEARBY_WHO_EVERYONE;
    if (who ? !tr_nearby_who_parse(tr_jv_str(who, NULL), &t->who)
            : !tr_jv_is_bool(visible) && res != READ_MISSING) {
        t->who = TR_NEARBY_WHO_NOBODY;
        fprintf(stderr, "Nearby: %s could not be read, so this device is hidden\n", t->who_path);
    } else if (!who && !tr_jv_bool(visible, true)) { /* written before 1.9 */
        t->who = TR_NEARBY_WHO_NOBODY;
    }
    tr_json_free(root);
}

static bool from_hex(const tr_jv_t *v, uint8_t *out, size_t len) {
    if (!tr_jv_is_str(v) || v->u.str.len != len * 2) return false;
    static const char digits[] = "0123456789abcdef";
    for (size_t i = 0; i < len * 2; ++i) {
        const char *p = v->u.str.s[i] ? strchr(digits, v->u.str.s[i]) : NULL;
        if (!p) return false;
        out[i / 2] = (uint8_t)(out[i / 2] << 4 | (p - digits));
    }
    return true;
}

static void kv_hex(tr_jb_t *jb, const char *key, const uint8_t *bytes, size_t len) {
    char hex[TR_NEARBY_SRP_LEN * 2 + 1];
    for (size_t i = 0; i < len; ++i) snprintf(hex + i * 2, 3, "%02x", bytes[i]);
    tr_jb_kv_str(jb, key, hex);
}

static void load_passkey(tr_nearby_trust_t *t) {
    tr_jv_t *root;
    read_result_t res = read_json(t->passkey_path, &root);
    t->has_passkey = from_hex(tr_jv_get(root, "salt"), t->verifier.salt, sizeof(t->verifier.salt)) &&
                     from_hex(tr_jv_get(root, "verifier"), t->verifier.v, sizeof(t->verifier.v)) &&
                     tr_nearby_verifier_valid(&t->verifier);
    tr_json_free(root);
    if (!t->has_passkey && res != READ_MISSING) {
        fprintf(stderr, "Nearby: %s could not be read, so no passkey is set\n", t->passkey_path);
    }
}

tr_nearby_trust_t *tr_nearby_trust_open(const char *dir) {
    tr_nearby_trust_t *t = dir && dir[0] ? calloc(1, sizeof(*t)) : NULL;
    if (!t) return NULL;
    int n = snprintf(t->paired_path, sizeof(t->paired_path), "%s/nearby-paired.json", dir);
    int w = snprintf(t->who_path, sizeof(t->who_path), "%s/nearby.json", dir);
    int p = snprintf(t->passkey_path, sizeof(t->passkey_path), "%s/nearby-passkey.json", dir);
    if (n < 0 || w < 0 || p < 0 || n >= PATH_MAX || w >= PATH_MAX || p >= PATH_MAX ||
        pthread_mutex_init(&t->mu, NULL) != 0) {
        free(t);
        return NULL;
    }
    load_devices(t);
    load_who(t);
    load_passkey(t);
    return t;
}

void tr_nearby_trust_close(tr_nearby_trust_t *t) {
    if (!t) return;
    pthread_mutex_destroy(&t->mu);
    OPENSSL_cleanse(&t->verifier, sizeof(t->verifier));
    free(t);
}

static bool write_json(const char *path, tr_jb_t *jb) {
    size_t len = 0;
    char *json = tr_jb_take(jb, &len);
    bool ok = json && tr_settings_write_atomic_0600(path, json, len);
    free(json);
    return ok;
}

/* Called with the lock held. */
static bool store_devices(const tr_nearby_trust_t *t, const tr_nearby_paired_t *devices, size_t count) {
    if (t->paired_unread) return false;
    tr_jb_t jb;
    tr_jb_init(&jb, 1024);
    tr_jb_arr_begin(&jb);
    for (size_t i = 0; i < count; ++i) {
        tr_jb_obj_begin(&jb);
        tr_jb_kv_str(&jb, "id", devices[i].id);
        tr_jb_kv_str(&jb, "name", devices[i].name);
        tr_jb_kv_str(&jb, "type", devices[i].type);
        tr_jb_kv_int(&jb, "since", devices[i].since);
        tr_jb_obj_end(&jb);
    }
    tr_jb_arr_end(&jb);
    return write_json(t->paired_path, &jb);
}

/* Called with the lock held. */
static bool add_device(tr_nearby_trust_t *t, const tr_nearby_paired_t *device) {
    size_t i = find(t, device->id);
    if (i >= TR_NEARBY_PAIRED_MAX) return false;
    tr_nearby_paired_t before = t->devices[i];
    t->devices[i] = *device;
    size_t count = i < t->count ? t->count : t->count + 1;
    bool ok = store_devices(t, t->devices, count);
    if (ok) t->count = count;
    else t->devices[i] = before;
    return ok;
}

bool tr_nearby_trust_add(tr_nearby_trust_t *t, const tr_nearby_paired_t *device) {
    if (!valid_device(device)) return false;
    pthread_mutex_lock(&t->mu);
    bool ok = add_device(t, device);
    pthread_mutex_unlock(&t->mu);
    return ok;
}

tr_nearby_admission_t tr_nearby_trust_admit(tr_nearby_trust_t *t, const tr_nearby_paired_t *device,
                                            const tr_nearby_verifier_t *verifier, bool wanted) {
    if (!valid_device(device)) return TR_NEARBY_NOT_STORED;
    pthread_mutex_lock(&t->mu);
    tr_nearby_admission_t res;
    if (!wanted && t->who != TR_NEARBY_WHO_EVERYONE &&
        !(t->who == TR_NEARBY_WHO_PAIRED && find(t, device->id) < t->count)) {
        res = TR_NEARBY_NOT_WELCOME;
    } else if (verifier && !(t->has_passkey && CRYPTO_memcmp(&t->verifier, verifier, sizeof(*verifier)) == 0)) {
        res = TR_NEARBY_OTHER_PASSKEY;
    } else {
        res = add_device(t, device) ? TR_NEARBY_ADMITTED : TR_NEARBY_NOT_STORED;
    }
    pthread_mutex_unlock(&t->mu);
    return res;
}

bool tr_nearby_trust_remove(tr_nearby_trust_t *t, const char *id) {
    pthread_mutex_lock(&t->mu);
    size_t i = find(t, id);
    bool ok = i < t->count;
    if (ok) {
        tr_nearby_paired_t before = t->devices[i];
        size_t after = (t->count - i - 1) * sizeof(before);
        memmove(&t->devices[i], &t->devices[i + 1], after);
        ok = store_devices(t, t->devices, t->count - 1);
        if (ok) {
            t->count--;
        } else {
            memmove(&t->devices[i + 1], &t->devices[i], after);
            t->devices[i] = before;
        }
    }
    pthread_mutex_unlock(&t->mu);
    return ok;
}

bool tr_nearby_trust_find(tr_nearby_trust_t *t, const char *id, tr_nearby_paired_t *out) {
    pthread_mutex_lock(&t->mu);
    size_t i = find(t, id);
    bool ok = i < t->count;
    if (ok && out) *out = t->devices[i];
    pthread_mutex_unlock(&t->mu);
    return ok;
}

size_t tr_nearby_trust_list(tr_nearby_trust_t *t, tr_nearby_paired_t out[TR_NEARBY_PAIRED_MAX]) {
    pthread_mutex_lock(&t->mu);
    size_t count = t->count;
    memcpy(out, t->devices, count * sizeof(out[0]));
    pthread_mutex_unlock(&t->mu);
    return count;
}

tr_nearby_who_t tr_nearby_trust_who(tr_nearby_trust_t *t) {
    pthread_mutex_lock(&t->mu);
    tr_nearby_who_t who = t->who;
    pthread_mutex_unlock(&t->mu);
    return who;
}

bool tr_nearby_trust_set_who(tr_nearby_trust_t *t, tr_nearby_who_t who) {
    if ((size_t)who >= 3) return false;
    tr_jb_t jb;
    tr_jb_init(&jb, 64);
    tr_jb_obj_begin(&jb);
    /* An older version reads only this: it must not show a device to more people. */
    tr_jb_kv_bool(&jb, "visible", who == TR_NEARBY_WHO_EVERYONE);
    tr_jb_kv_str(&jb, "who", tr_nearby_who_name(who));
    tr_jb_obj_end(&jb);
    pthread_mutex_lock(&t->mu);
    bool ok = write_json(t->who_path, &jb);
    if (ok) t->who = who;
    pthread_mutex_unlock(&t->mu);
    return ok;
}

bool tr_nearby_trust_set_passkey(tr_nearby_trust_t *t, const char *passkey) {
    tr_nearby_verifier_t verifier = {0};
    tr_jb_t jb;
    if (passkey) {
        if (!tr_nearby_verifier_make(passkey, NULL, &verifier)) return false;
        tr_jb_init(&jb, 1024);
        tr_jb_obj_begin(&jb);
        kv_hex(&jb, "salt", verifier.salt, sizeof(verifier.salt));
        kv_hex(&jb, "verifier", verifier.v, sizeof(verifier.v));
        tr_jb_obj_end(&jb);
    }
    pthread_mutex_lock(&t->mu);
    bool ok = passkey ? write_json(t->passkey_path, &jb)
                      : unlink(t->passkey_path) == 0 || errno == ENOENT;
    if (ok) {
        t->verifier = verifier;
        t->has_passkey = passkey != NULL;
    }
    pthread_mutex_unlock(&t->mu);
    OPENSSL_cleanse(&verifier, sizeof(verifier));
    return ok;
}

bool tr_nearby_trust_verifier(tr_nearby_trust_t *t, tr_nearby_verifier_t *out) {
    pthread_mutex_lock(&t->mu);
    bool ok = t->has_passkey;
    if (ok && out) *out = t->verifier;
    pthread_mutex_unlock(&t->mu);
    return ok;
}
