#include "nearby/tr_nearby_wire.h"

#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Equal values, with object members in the same order. */
static bool same(const tr_jv_t *a, const tr_jv_t *b) {
    if (!a || !b || a->type != b->type) return false;
    switch (a->type) {
    case TR_JV_NULL: return true;
    case TR_JV_BOOL: return a->u.b == b->u.b;
    case TR_JV_NUMBER: return a->u.num.d == b->u.num.d;
    case TR_JV_STRING: return a->u.str.len == b->u.str.len && memcmp(a->u.str.s, b->u.str.s, a->u.str.len) == 0;
    case TR_JV_ARRAY:
        if (a->u.arr.count != b->u.arr.count) return false;
        for (size_t i = 0; i < a->u.arr.count; ++i) {
            if (!same(a->u.arr.items[i], b->u.arr.items[i])) return false;
        }
        return true;
    case TR_JV_OBJECT:
        if (a->u.obj.count != b->u.obj.count) return false;
        for (size_t i = 0; i < a->u.obj.count; ++i) {
            if (strcmp(a->u.obj.pairs[i].key, b->u.obj.pairs[i].key) != 0) return false;
            if (!same(a->u.obj.pairs[i].val, b->u.obj.pairs[i].val)) return false;
        }
        return true;
    }
    return false;
}

static void check_fields(const tr_nearby_service_open_t *o, const tr_jv_t *want) {
    assert(strcmp(o->service, tr_jv_str(tr_jv_get(want, "service"), "?")) == 0);
    assert(strcmp(o->name, tr_jv_str(tr_jv_get(want, "name"), "?")) == 0);
    assert(strcmp(o->device, tr_jv_str(tr_jv_get(want, "device"), "?")) == 0);
    assert(strcmp(o->form, tr_jv_str(tr_jv_get(want, "form"), "?")) == 0);
    assert(strcmp(o->user, tr_jv_str(tr_jv_get(want, "user"), "?")) == 0);
    assert(same(o->args, tr_jv_get(want, "args")));
}

/* One case of the fixture, parsed and, when valid, built and parsed again. */
static void run_case(const tr_jv_t *c) {
    static char frame[TR_NEARBY_FRAME_MAX + 1];
    const char *text = tr_jv_str(tr_jv_get(c, "message"), NULL);
    const char *hex = tr_jv_str(tr_jv_get(c, "hex"), NULL);
    size_t len = 0;
    if (text) {
        len = strlen(text);
        memcpy(frame, text, len);
    } else {
        assert(hex);
        for (unsigned byte; sscanf(hex + 2 * len, "%2x", &byte) == 1; ++len) frame[len] = (char)byte;
    }
    size_t padded = (size_t)tr_jv_i64(tr_jv_get(c, "length"), 0);
    if (padded) {
        assert(padded > len && padded <= sizeof(frame));
        memset(frame + len, ' ', padded - len);
        len = padded;
    }

    tr_nearby_service_open_t o;
    bool want = tr_jv_bool(tr_jv_get(c, "ok"), false);
    assert(tr_nearby_service_parse(frame, len, &o) == want);
    if (!want) {
        assert(!o.args && !o.service[0] && !o.name[0] && !o.device[0] && !o.user[0]);
        return;
    }
    assert(tr_nearby_message_type(frame, len) == TR_NEARBY_MESSAGE_SERVICE);
    check_fields(&o, c);
    char *built = tr_nearby_service_build(&o);
    assert(built);
    tr_nearby_service_free(&o);
    assert(tr_nearby_service_parse(built, strlen(built), &o));
    check_fields(&o, c);
    tr_nearby_service_free(&o);
    free(built);
}

static void test_fixture(void) {
    static char buf[16384];
    FILE *f = fopen(FIXTURES "/nearby-services.json", "rb");
    assert(f);
    size_t n = fread(buf, 1, sizeof(buf), f);
    assert(n < sizeof(buf));
    fclose(f);
    tr_jv_t *root = tr_json_parse(buf, n);
    const tr_jv_t *opens = tr_jv_get(root, "opens");
    assert(tr_jv_len(opens) >= 14);
    for (size_t i = 0; i < tr_jv_len(opens); ++i) run_case(tr_jv_at(opens, i));
    tr_json_free(root);
}

static void test_build_refuses(void) {
    tr_nearby_service_open_t o = {.service = "chat", .name = "Desk"};
    char *built = tr_nearby_service_build(&o);
    assert(built);
    free(built);
    o.service[0] = 'C';
    assert(!tr_nearby_service_build(&o));
    memcpy(o.service, "chat", 5);
    o.name[0] = '\0';
    assert(!tr_nearby_service_build(&o));
    memcpy(o.name, "Desk", 5);
    o.args = tr_json_parse("[]", 2);
    assert(!tr_nearby_service_build(&o));
    tr_json_free(o.args);

    static char big[TR_NEARBY_FRAME_MAX];
    memset(big, 'a', sizeof(big) - 1);
    memcpy(big, "{\"a\":\"", 6);
    memcpy(big + sizeof(big) - 3, "\"}", 2);
    assert(!tr_nearby_service_accept(big)); /* does not fit in one frame */
}

static void test_accept(void) {
    char *json = tr_nearby_service_accept("{\"form\":\"tv\",\"text\":true}");
    assert(json);
    tr_jv_t *args = NULL;
    assert(tr_nearby_service_accepted(json, strlen(json), &args));
    assert(tr_jv_bool(tr_jv_get(args, "text"), false));
    tr_json_free(args);
    tr_nearby_reply_t reply;
    assert(tr_nearby_reply_parse(json, strlen(json), &reply) && strcmp(reply.type, "accept") == 0);
    free(json);

    json = tr_nearby_service_accept(NULL);
    assert(json && tr_nearby_service_accepted(json, strlen(json), &args) && tr_jv_is_obj(args));
    tr_json_free(args);
    free(json);
    assert(!tr_nearby_service_accept("[]") && !tr_nearby_service_accept("{"));

    static const char refuse[] = "{\"type\":\"refuse\",\"reason\":\"off\"}";
    assert(!tr_nearby_service_accepted(refuse, strlen(refuse), &args) && !args);

    static const char *const reasons[] = {"unpaired", "off", "full", "permission"};
    for (size_t i = 0; i < sizeof(reasons) / sizeof(reasons[0]); ++i) {
        json = tr_nearby_reply_build("refuse", reasons[i], 0);
        assert(json && tr_nearby_reply_parse(json, strlen(json), &reply) && strcmp(reply.reason, reasons[i]) == 0);
        free(json);
    }
}

int main(void) {
    test_fixture();
    test_build_refuses();
    test_accept();
    puts("test_nearby_service_wire: ok");
    return 0;
}
