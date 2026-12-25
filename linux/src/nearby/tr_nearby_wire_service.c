#define TR_NEARBY_WIRE_INTERNAL
#include "tr_nearby_wire.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The message that opens a service channel, and the answer that lets the asker in. */

static bool service_ok(const char *s, size_t len) {
    if (len == 0 || len >= sizeof(((tr_nearby_service_open_t *)0)->service)) return false;
    for (size_t i = 0; i < len; ++i) {
        if (s[i] < 'a' || s[i] > 'z') return false;
    }
    return true;
}

/* Moves "args" out of `root`; a missing one, or one that is no object, becomes an empty object. */
static tr_jv_t *take_args(tr_jv_t *root) {
    for (size_t i = 0; i < root->u.obj.count; ++i) {
        tr_jv_pair_t *pair = &root->u.obj.pairs[i];
        if (strcmp(pair->key, "args") != 0) continue;
        if (!tr_jv_is_obj(pair->val)) break;
        tr_jv_t *args = pair->val;
        pair->val = NULL;
        return args;
    }
    return tr_json_parse("{}", 2);
}

bool tr_nearby_service_parse(const char *json, size_t len, tr_nearby_service_open_t *out) {
    if (!out) return false;
    memset(out, 0, sizeof(*out));
    tr_jv_t *root = tr_nearby_wire_parse(json, len);
    if (!root) return false;
    const tr_jv_t *v = tr_jv_get(root, "v"), *service = tr_jv_get(root, "service");
    const tr_jv_t *name = tr_jv_get(root, "name"), *device = tr_jv_get(root, "device");
    bool ok = tr_jv_is_int(v) && v->u.num.i == 1 && tr_nearby_wire_is(tr_jv_get(root, "type"), "service") &&
              tr_jv_is_str(service) && service_ok(service->u.str.s, service->u.str.len) && tr_jv_is_str(name) &&
              tr_nearby_wire_text(name->u.str.s, name->u.str.len, out->name, sizeof(out->name)) && tr_jv_is_str(device);
    if (ok) {
        memcpy(out->service, service->u.str.s, service->u.str.len);
        snprintf(out->device, sizeof(out->device), "%s", tr_nearby_wire_is(device, "phone") ? "phone" : "desktop");
        if (tr_nearby_wire_is(tr_jv_get(root, "form"), "tv")) memcpy(out->form, "tv", 3);
        tr_nearby_wire_user(root, out->user);
        out->args = take_args(root);
        ok = out->args != NULL;
    }
    if (!ok) tr_nearby_service_free(out);
    tr_json_free(root);
    return ok;
}

void tr_nearby_service_free(tr_nearby_service_open_t *open) {
    if (!open) return;
    tr_json_free(open->args);
    memset(open, 0, sizeof(*open));
}

/* The builder stops at 32 levels, and then nothing is built. */
static void put_value(tr_jb_t *jb, const tr_jv_t *v) {
    if (jb->error) return;
    switch (v->type) {
    case TR_JV_NULL: tr_jb_null(jb); break;
    case TR_JV_BOOL: tr_jb_bool(jb, v->u.b); break;
    case TR_JV_NUMBER:
        if (v->u.num.is_int) tr_jb_int(jb, v->u.num.i);
        else tr_jb_double(jb, v->u.num.d);
        break;
    case TR_JV_STRING: tr_jb_strn(jb, v->u.str.s, v->u.str.len); break;
    case TR_JV_ARRAY:
        tr_jb_arr_begin(jb);
        for (size_t i = 0; i < v->u.arr.count; ++i) put_value(jb, v->u.arr.items[i]);
        tr_jb_arr_end(jb);
        break;
    case TR_JV_OBJECT:
        tr_jb_obj_begin(jb);
        for (size_t i = 0; i < v->u.obj.count; ++i) {
            tr_jb_key(jb, v->u.obj.pairs[i].key);
            put_value(jb, v->u.obj.pairs[i].val);
        }
        tr_jb_obj_end(jb);
        break;
    }
}

/* Adds "args", closes the message and keeps it only if it fits in one frame. */
static char *finish(tr_jb_t *jb, const tr_jv_t *args) {
    tr_jb_key(jb, "args");
    if (args) {
        put_value(jb, args);
    } else {
        tr_jb_obj_begin(jb);
        tr_jb_obj_end(jb);
    }
    tr_jb_obj_end(jb);
    size_t len = 0;
    char *json = tr_jb_take(jb, &len);
    if (json && len > TR_NEARBY_FRAME_MAX) {
        free(json);
        json = NULL;
    }
    return json;
}

char *tr_nearby_service_build(const tr_nearby_service_open_t *open) {
    char name[sizeof(open->name)];
    if (!open || !service_ok(open->service, strnlen(open->service, sizeof(open->service))) ||
        !tr_nearby_wire_text(open->name, strnlen(open->name, sizeof(open->name)), name, sizeof(name)) ||
        (open->args && !tr_jv_is_obj(open->args))) {
        return NULL;
    }
    tr_jb_t jb;
    tr_jb_init(&jb, 256);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_int(&jb, "v", 1);
    tr_jb_kv_str(&jb, "type", "service");
    tr_jb_kv_str(&jb, "service", open->service);
    tr_jb_kv_str(&jb, "name", name);
    tr_jb_kv_str(&jb, "device", strcmp(open->device, "phone") == 0 ? "phone" : "desktop");
    if (strcmp(open->form, "tv") == 0) tr_jb_kv_str(&jb, "form", "tv");
    if (open->user[0]) tr_jb_kv_str(&jb, "user", open->user);
    return finish(&jb, open->args);
}

char *tr_nearby_service_accept(const char *args_json) {
    tr_jv_t *args = NULL;
    if (args_json && !(args = tr_nearby_wire_parse(args_json, strlen(args_json)))) return NULL;
    tr_jb_t jb;
    tr_jb_init(&jb, 128);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_str(&jb, "type", "accept");
    char *json = finish(&jb, args);
    tr_json_free(args);
    return json;
}

bool tr_nearby_service_accepted(const char *json, size_t len, tr_jv_t **args) {
    if (!args) return false;
    *args = NULL;
    tr_jv_t *root = tr_nearby_wire_parse(json, len);
    if (!root) return false;
    if (tr_nearby_wire_is(tr_jv_get(root, "type"), "accept")) *args = take_args(root);
    tr_json_free(root);
    return *args != NULL;
}
