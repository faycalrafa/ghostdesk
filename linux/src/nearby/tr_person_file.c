/* person.json: writing it whole, and reading it from a file that is checked first. */

#include "tr_person_state.h"

#include "tr_settings.h"

#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <openssl/crypto.h>

#define FILE_MAX 32768 /* more than the largest person we write, which is under JSON_ROOM */
#define JSON_ROOM 16384 /* given at once: growing would leave copies of the secret behind */

bool tr_person_write_state(const char *path, const person_state_t *s) {
    char secret[65];
    tr_card_to_hex(s->secret, 32, secret);
    tr_jb_t jb;
    tr_jb_init(&jb, JSON_ROOM);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_int(&jb, "v", 1);
    tr_jb_kv_str(&jb, "secret", secret);
    tr_jb_kv_int(&jb, "since", s->since);
    tr_jb_kv_uint(&jb, "gen", s->gen);
    tr_card_was_json(&jb, s->card.was, s->card.was_count);
    tr_jb_kv_arr_begin(&jb, "dropped");
    for (size_t i = 0; i < s->dropped_count; ++i) {
        tr_jb_obj_begin(&jb);
        tr_jb_kv_str(&jb, "id", s->dropped[i].id);
        tr_jb_kv_uint(&jb, "n", s->dropped[i].n);
        tr_jb_obj_end(&jb);
    }
    tr_jb_arr_end(&jb);
    int64_t now = (int64_t)time(NULL);
    tr_jb_kv_arr_begin(&jb, "old");
    for (size_t i = 0; i < s->old_count; ++i) {
        if (s->old[i].at + TR_PERSON_OLD_S <= now) continue;
        tr_card_to_hex(s->old[i].secret, 32, secret);
        tr_jb_obj_begin(&jb);
        tr_jb_kv_str(&jb, "key", s->old[i].key);
        tr_jb_kv_str(&jb, "secret", secret);
        tr_jb_kv_int(&jb, "at", s->old[i].at);
        tr_jb_obj_end(&jb);
    }
    tr_jb_arr_end(&jb);
    tr_jb_key(&jb, "card");
    tr_card_json(&jb, &s->card);
    tr_jb_obj_end(&jb);
    size_t len = 0;
    char *json = tr_jb_take(&jb, &len);
    bool ok = json && len < FILE_MAX && tr_settings_write_atomic_0600(path, json, len);
    if (json) OPENSSL_cleanse(json, len);
    free(json);
    OPENSSL_cleanse(secret, sizeof(secret));
    return ok;
}

/* The earlier keys: one that is not right or too old is left out, which loses nothing else. */
static void parse_old(const tr_jv_t *list, person_state_t *s) {
    int64_t now = (int64_t)time(NULL);
    s->old_count = 0;
    for (size_t i = 0; i < tr_jv_len(list) && s->old_count < TR_PERSON_OLD_MAX; ++i) {
        const tr_jv_t *v = tr_jv_at(list, i), *secret = tr_jv_get(v, "secret");
        person_old_t *o = &s->old[s->old_count];
        o->at = tr_jv_i64(tr_jv_get(v, "at"), -1);
        if (!tr_jv_is_str(secret) || secret->u.str.len != 64 || !tr_card_from_hex(secret->u.str.s, o->secret, 32) ||
            o->at < 0 || o->at > TR_PERSON_SINCE_MAX || o->at + TR_PERSON_OLD_S <= now) {
            continue;
        }
        EVP_PKEY *pair = tr_card_key(o->secret, o->key);
        if (pair && strcmp(o->key, tr_jv_str(tr_jv_get(v, "key"), "")) == 0) ++s->old_count;
        EVP_PKEY_free(pair);
    }
}

static bool parse_state(const tr_jv_t *root, person_state_t *s) {
    const tr_jv_t *secret = tr_jv_get(root, "secret"), *dropped = tr_jv_get(root, "dropped");
    if (tr_jv_i64(tr_jv_get(root, "v"), 0) != 1 || !tr_jv_is_str(secret) || secret->u.str.len != 64 ||
        !tr_card_from_hex(secret->u.str.s, s->secret, 32) || !tr_jv_is_arr(dropped) ||
        tr_jv_len(dropped) > TR_PERSON_DROPPED_MAX || !tr_card_parse(tr_jv_get(root, "card"), &s->card)) {
        return false;
    }
    s->since = tr_jv_i64(tr_jv_get(root, "since"), -1);
    int64_t gen = tr_jv_i64(tr_jv_get(root, "gen"), -1);
    if (gen < 0 || gen > TR_PERSON_GEN_MAX) return false;
    s->gen = (uint32_t)gen;
    for (size_t i = 0; i < tr_jv_len(dropped); ++i) {
        const tr_jv_t *v = tr_jv_at(dropped, i), *id = tr_jv_get(v, "id");
        int64_t n = tr_jv_i64(tr_jv_get(v, "n"), 0);
        if (!tr_jv_is_str(id) || id->u.str.len != TR_NEARBY_ID_LEN || !tr_card_is_id(id->u.str.s) || n < 1 ||
            n > UINT32_MAX || tr_person_noted(s, id->u.str.s)) {
            return false;
        }
        tr_person_note(s, id->u.str.s, (uint32_t)n);
    }
    parse_old(tr_jv_get(root, "old"), s);
    char public_hex[131];
    EVP_PKEY *pair = tr_card_key(s->secret, public_hex);
    EVP_PKEY_free(pair);
    return pair && strcmp(public_hex, s->card.key) == 0 && s->since >= 0 && s->since <= TR_PERSON_SINCE_MAX;
}

static void wipe(const tr_jv_t *secret) {
    if (tr_jv_is_str(secret)) OPENSSL_cleanse(secret->u.str.s, secret->u.str.len);
}

load_t tr_person_load(const char *path, person_state_t *s) {
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0) {
        if (errno == ENOENT) return LOAD_MISSING;
        return errno == ELOOP || errno == ENXIO ? LOAD_DAMAGED : LOAD_FAILED;
    }
    struct stat st;
    char *buf = malloc(FILE_MAX);
    load_t res = buf && fstat(fd, &st) == 0 ? LOAD_OK : LOAD_FAILED;
    if (res == LOAD_OK && (!S_ISREG(st.st_mode) || st.st_uid != geteuid())) res = LOAD_DAMAGED;
    if (res == LOAD_OK && (st.st_mode & 077) != 0 && fchmod(fd, 0600) != 0) res = LOAD_FAILED;
    size_t len = 0;
    while (res == LOAD_OK && len < FILE_MAX) {
        ssize_t n = read(fd, buf + len, FILE_MAX - len);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) res = LOAD_FAILED;
        if (n <= 0) break;
        len += (size_t)n;
    }
    close(fd);
    if (res == LOAD_OK) {
        tr_jv_t *root = len < FILE_MAX ? tr_json_parse(buf, len) : NULL;
        if (!root || !parse_state(root, s)) res = LOAD_DAMAGED;
        wipe(tr_jv_get(root, "secret"));
        const tr_jv_t *old = tr_jv_get(root, "old");
        for (size_t i = 0; i < tr_jv_len(old); ++i) wipe(tr_jv_get(tr_jv_at(old, i), "secret"));
        tr_json_free(root);
    }
    if (buf) OPENSSL_cleanse(buf, len);
    free(buf);
    if (res != LOAD_OK) OPENSSL_cleanse(s, sizeof(*s));
    return res;
}
