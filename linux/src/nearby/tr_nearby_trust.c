#include "tr_nearby_trust.h"

#include "tr_json.h"
#include "tr_settings.h"

#include <errno.h>
#include <limits.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <openssl/crypto.h>

struct tr_nearby_trust {
    pthread_mutex_t mu;
    char paired_path[PATH_MAX], who_path[PATH_MAX], passkey_path[PATH_MAX], account_path[PATH_MAX],
        old_paired_path[PATH_MAX], bt_off_path[PATH_MAX]; /* exists while Bluetooth is off */
    bool paired_unread; /* a file is there but could not be read or set aside: never replace it */
    tr_nearby_list_t list;
    tr_nearby_who_t who;
    bool setup_done;
    bool has_account;
    tr_nearby_account_t account;
};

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

static size_t find(const tr_nearby_trust_t *t, const char *id) {
    size_t i = 0;
    while (i < t->list.count && (!id || strcmp(t->list.devices[i].id, id) != 0)) ++i;
    return i;
}

static size_t find_removed(const tr_nearby_list_t *list, const char *id) {
    size_t i = 0;
    while (i < list->removed_count && (!id || strcmp(list->removed[i], id) != 0)) ++i;
    return i;
}

static void drop_removed(tr_nearby_list_t *list, size_t i) {
    list->removed_count--;
    memmove(list->removed[i], list->removed[i + 1], (list->removed_count - i) * sizeof(list->removed[0]));
}

static void drop_paired(tr_nearby_list_t *list, size_t i) {
    list->count--;
    memmove(&list->devices[i], &list->devices[i + 1], (list->count - i) * sizeof(list->devices[0]));
}

/* True when the file was moved out of the way. */
static bool set_aside(const char *path, const char *what, bool damaged) {
    char aside[PATH_MAX + 16];
    snprintf(aside, sizeof(aside), "%s.damaged", path);
    bool moved = damaged && rename(path, aside) == 0;
    fprintf(stderr, "Nearby: %s could not be read, so %s%s%s\n", path, what, moved ? "; kept as " : "",
            moved ? aside : "");
    return moved;
}

static void load_devices(tr_nearby_trust_t *t) {
    tr_jv_t *root;
    tr_nearby_file_result_t res = tr_nearby_file_read(t->paired_path, &root);
    if (res == TR_NEARBY_FILE_OK && !tr_nearby_list_parse(root, &t->list)) res = TR_NEARBY_FILE_DAMAGED;
    tr_json_free(root);
    if (res == TR_NEARBY_FILE_OK || res == TR_NEARBY_FILE_MISSING) return;
    memset(&t->list, 0, sizeof(t->list));
    t->paired_unread = !set_aside(t->paired_path, "no device is paired", res == TR_NEARBY_FILE_DAMAGED);
}

/* False when there is a file that cannot be used. */
static bool load_account(tr_nearby_trust_t *t) {
    tr_jv_t *root;
    tr_nearby_file_result_t res = tr_nearby_file_read(t->account_path, &root);
    t->has_account = res == TR_NEARBY_FILE_OK && tr_nearby_account_parse(root, &t->account);
    if (res == TR_NEARBY_FILE_OK && !t->has_account) res = TR_NEARBY_FILE_DAMAGED;
    tr_json_free(root);
    if (t->has_account || res == TR_NEARBY_FILE_MISSING) return true;
    (void)set_aside(t->account_path, "there is no account", res == TR_NEARBY_FILE_DAMAGED);
    return false;
}

static void load_who(tr_nearby_trust_t *t) {
    tr_jv_t *root;
    tr_nearby_file_result_t res = tr_nearby_file_read(t->who_path, &root);
    const tr_jv_t *who = tr_jv_get(root, "who"), *visible = tr_jv_get(root, "visible");
    t->who = TR_NEARBY_WHO_EVERYONE;
    if (who ? !tr_nearby_who_parse(tr_jv_str(who, NULL), &t->who)
            : !tr_jv_is_bool(visible) && res != TR_NEARBY_FILE_MISSING) {
        t->who = TR_NEARBY_WHO_NOBODY;
        fprintf(stderr, "Nearby: %s could not be read, so this device is hidden\n", t->who_path);
    } else if (!who && !tr_jv_bool(visible, true)) { /* written before 1.9 */
        t->who = TR_NEARBY_WHO_NOBODY;
    }
    t->setup_done = tr_jv_bool(tr_jv_get(root, "setupDone"), false);
    tr_json_free(root);
}

static bool write_json(const char *path, tr_jb_t *jb) {
    size_t len = 0;
    char *json = tr_jb_take(jb, &len);
    bool ok = json && tr_settings_write_atomic_0600(path, json, len);
    free(json);
    return ok;
}

/* Called with the lock held. */
static bool store_list(const tr_nearby_trust_t *t, const tr_nearby_list_t *list) {
    if (t->paired_unread) return false;
    size_t len = 0;
    char *json = tr_nearby_list_json(list, &len);
    bool ok = json && tr_settings_write_atomic_0600(t->paired_path, json, len);
    free(json);
    return ok;
}

/* Called with the lock held: `next` replaces the list once it is on disk. */
static bool commit_list(tr_nearby_trust_t *t, const tr_nearby_list_t *next) {
    bool ok = store_list(t, next);
    if (ok) t->list = *next;
    return ok;
}

/* Called with the lock held. */
static bool add_device(tr_nearby_trust_t *t, const tr_nearby_paired_t *device) {
    size_t i = find(t, device->id);
    if (i >= TR_NEARBY_PAIRED_MAX) return false;
    tr_nearby_list_t *next = malloc(sizeof(*next));
    if (!next) return false;
    *next = t->list;
    next->devices[i] = *device;
    if (i == next->count) next->count++;
    size_t r = find_removed(next, device->id);
    if (r < next->removed_count) drop_removed(next, r);
    bool ok = commit_list(t, next);
    free(next);
    return ok;
}

/* Called with the lock held. */
static bool store_who(const tr_nearby_trust_t *t, tr_nearby_who_t who, bool setup_done) {
    tr_jb_t jb;
    tr_jb_init(&jb, 64);
    tr_jb_obj_begin(&jb);
    /* An older version reads only this: it must not show a device to more people. */
    tr_jb_kv_bool(&jb, "visible", who == TR_NEARBY_WHO_EVERYONE);
    tr_jb_kv_str(&jb, "who", tr_nearby_who_name(who));
    if (setup_done) tr_jb_kv_bool(&jb, "setupDone", true);
    tr_jb_obj_end(&jb);
    return write_json(t->who_path, &jb);
}

tr_nearby_trust_t *tr_nearby_trust_open(const char *dir) {
    tr_nearby_trust_t *t = dir && dir[0] ? calloc(1, sizeof(*t)) : NULL;
    if (!t) return NULL;
    const struct {
        char *path;
        const char *leaf;
    } files[] = {{t->paired_path, "nearby-devices.json"}, {t->who_path, "nearby.json"},
                 {t->passkey_path, "nearby-passkey.json"}, {t->account_path, "nearby-account.json"},
                 {t->old_paired_path, "nearby-paired.json"},
                 {t->bt_off_path, "nearby-bluetooth-off"}};
    bool ok = true;
    for (size_t i = 0; i < sizeof(files) / sizeof(files[0]); ++i) {
        int n = snprintf(files[i].path, PATH_MAX, "%s/%s", dir, files[i].leaf);
        ok = ok && n >= 0 && n < PATH_MAX;
    }
    if (!ok || pthread_mutex_init(&t->mu, NULL) != 0) {
        free(t);
        return NULL;
    }
    bool account_usable = load_account(t);
    load_who(t);
    if (account_usable) {
        load_devices(t);
    } else { /* nothing belongs to an account that is gone: that must hold next time too */
        (void)store_list(t, &t->list);
        if (t->setup_done) (void)store_who(t, t->who, false);
        t->setup_done = false;
    }
    return t;
}

void tr_nearby_trust_close(tr_nearby_trust_t *t) {
    if (!t) return;
    pthread_mutex_destroy(&t->mu);
    OPENSSL_cleanse(t, sizeof(*t));
    free(t);
}

bool tr_nearby_trust_add(tr_nearby_trust_t *t, const tr_nearby_paired_t *device) {
    if (!tr_nearby_paired_valid(device)) return false;
    pthread_mutex_lock(&t->mu);
    bool ok = add_device(t, device);
    pthread_mutex_unlock(&t->mu);
    return ok;
}

tr_nearby_admission_t tr_nearby_trust_admit(tr_nearby_trust_t *t, const tr_nearby_paired_t *device,
                                            const tr_nearby_verifier_t *verifier, bool wanted) {
    if (!tr_nearby_paired_valid(device)) return TR_NEARBY_NOT_STORED;
    pthread_mutex_lock(&t->mu);
    tr_nearby_admission_t res;
    if (find_removed(&t->list, device->id) < t->list.removed_count ||
        (!wanted && t->who != TR_NEARBY_WHO_EVERYONE &&
         !(t->who == TR_NEARBY_WHO_PAIRED && find(t, device->id) < t->list.count))) {
        res = TR_NEARBY_NOT_WELCOME;
    } else if (verifier && !(t->has_account && CRYPTO_memcmp(&t->account.verifier, verifier, sizeof(*verifier)) == 0)) {
        res = TR_NEARBY_OTHER_PASSKEY;
    } else {
        res = add_device(t, device) ? TR_NEARBY_ADMITTED : TR_NEARBY_NOT_STORED;
    }
    pthread_mutex_unlock(&t->mu);
    return res;
}

/* Called with the lock held. `block`: also notes it as removed. */
static bool take_off(tr_nearby_trust_t *t, const char *id, bool block) {
    size_t i = find(t, id);
    if (!block && i >= t->list.count) return false;
    tr_nearby_list_t *next = malloc(sizeof(*next));
    if (!next) return false;
    *next = t->list;
    if (i < next->count) drop_paired(next, i);
    if (block) {
        size_t r = find_removed(next, id);
        if (r < next->removed_count) drop_removed(next, r);
        else if (next->removed_count == TR_NEARBY_PAIRED_MAX) drop_removed(next, 0);
        snprintf(next->removed[next->removed_count++], sizeof(next->removed[0]), "%s", id);
    }
    bool ok = commit_list(t, next);
    free(next);
    return ok;
}

bool tr_nearby_trust_remove(tr_nearby_trust_t *t, const char *id) {
    pthread_mutex_lock(&t->mu);
    bool ok = take_off(t, id, false);
    pthread_mutex_unlock(&t->mu);
    return ok;
}

bool tr_nearby_trust_block(tr_nearby_trust_t *t, const char *id) {
    char code[TR_NEARBY_CODE_LEN + 1];
    if (!id || !tr_nearby_code(id, code)) return false;
    pthread_mutex_lock(&t->mu);
    bool ok = take_off(t, id, true);
    pthread_mutex_unlock(&t->mu);
    return ok;
}

bool tr_nearby_trust_allow(tr_nearby_trust_t *t, const char *id) {
    pthread_mutex_lock(&t->mu);
    size_t r = find_removed(&t->list, id);
    bool ok = r >= t->list.removed_count;
    tr_nearby_list_t *next = ok ? NULL : malloc(sizeof(*next));
    if (next) {
        *next = t->list;
        drop_removed(next, r);
        ok = commit_list(t, next);
        free(next);
    }
    pthread_mutex_unlock(&t->mu);
    return ok;
}

bool tr_nearby_trust_removed(tr_nearby_trust_t *t, const char *id) {
    pthread_mutex_lock(&t->mu);
    bool gone = find_removed(&t->list, id) < t->list.removed_count;
    pthread_mutex_unlock(&t->mu);
    return gone;
}

size_t tr_nearby_trust_removed_list(tr_nearby_trust_t *t, char out[TR_NEARBY_PAIRED_MAX][TR_NEARBY_ID_LEN + 1]) {
    pthread_mutex_lock(&t->mu);
    size_t count = t->list.removed_count;
    memcpy(out, t->list.removed, count * sizeof(t->list.removed[0]));
    pthread_mutex_unlock(&t->mu);
    return count;
}

bool tr_nearby_trust_find(tr_nearby_trust_t *t, const char *id, tr_nearby_paired_t *out) {
    pthread_mutex_lock(&t->mu);
    size_t i = find(t, id);
    bool ok = i < t->list.count;
    if (ok && out) *out = t->list.devices[i];
    pthread_mutex_unlock(&t->mu);
    return ok;
}

size_t tr_nearby_trust_list(tr_nearby_trust_t *t, tr_nearby_paired_t out[TR_NEARBY_PAIRED_MAX]) {
    pthread_mutex_lock(&t->mu);
    size_t count = t->list.count;
    memcpy(out, t->list.devices, count * sizeof(out[0]));
    pthread_mutex_unlock(&t->mu);
    return count;
}

bool tr_nearby_trust_account(tr_nearby_trust_t *t, tr_nearby_account_t *out) {
    pthread_mutex_lock(&t->mu);
    bool ok = t->has_account;
    if (ok && out) *out = t->account;
    pthread_mutex_unlock(&t->mu);
    return ok;
}

void tr_nearby_trust_user(tr_nearby_trust_t *t, char out[TR_NEARBY_USER_CAP]) {
    pthread_mutex_lock(&t->mu);
    memcpy(out, t->account.user, TR_NEARBY_USER_CAP); /* empty without an account */
    pthread_mutex_unlock(&t->mu);
}

bool tr_nearby_trust_set_account(tr_nearby_trust_t *t, const tr_nearby_account_t *account) {
    size_t len = 0;
    char *json = account ? tr_nearby_account_json(account, &len) : NULL;
    tr_nearby_list_t *none = calloc(1, sizeof(*none));
    pthread_mutex_lock(&t->mu);
    bool ok = none && (!account || json) && store_list(t, none);
    if (ok) {
        ok = account ? tr_settings_write_atomic_0600(t->account_path, json, len)
                     : unlink(t->account_path) == 0 || errno == ENOENT;
        if (!ok) (void)store_list(t, &t->list);
    }
    if (ok) {
        t->list = *none;
        OPENSSL_cleanse(&t->account, sizeof(t->account));
        t->has_account = account != NULL;
        if (account) {
            t->account = *account;
            (void)unlink(t->old_paired_path);
            (void)unlink(t->passkey_path);
        }
    }
    pthread_mutex_unlock(&t->mu);
    if (json) OPENSSL_cleanse(json, len);
    free(json);
    free(none);
    return ok;
}

bool tr_nearby_trust_setup_done(tr_nearby_trust_t *t) {
    pthread_mutex_lock(&t->mu);
    bool done = t->setup_done;
    pthread_mutex_unlock(&t->mu);
    return done;
}

bool tr_nearby_trust_set_setup_done(tr_nearby_trust_t *t, bool done) {
    pthread_mutex_lock(&t->mu);
    bool ok = store_who(t, t->who, done);
    if (ok) t->setup_done = done;
    pthread_mutex_unlock(&t->mu);
    return ok;
}

bool tr_nearby_trust_bluetooth(tr_nearby_trust_t *t) { return access(t->bt_off_path, F_OK) != 0; }

bool tr_nearby_trust_set_bluetooth(tr_nearby_trust_t *t, bool on) {
    if (on) return unlink(t->bt_off_path) == 0 || errno == ENOENT;
    return tr_settings_write_atomic_0600(t->bt_off_path, "off\n", 4);
}

tr_nearby_who_t tr_nearby_trust_who(tr_nearby_trust_t *t) {
    pthread_mutex_lock(&t->mu);
    tr_nearby_who_t who = t->who;
    pthread_mutex_unlock(&t->mu);
    return who;
}

bool tr_nearby_trust_set_who(tr_nearby_trust_t *t, tr_nearby_who_t who) {
    if ((size_t)who >= 3) return false;
    pthread_mutex_lock(&t->mu);
    bool ok = store_who(t, who, t->setup_done);
    if (ok) t->who = who;
    pthread_mutex_unlock(&t->mu);
    return ok;
}
