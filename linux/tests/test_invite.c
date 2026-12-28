/* The code that finds a person (R13): the fixture that the phone reads too. */
#include "nearby/tr_invite.h"
#include "tr_json.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void ep_of(const char *text, tr_invite_ep_t *ep) {
    unsigned b[5];
    assert(sscanf(text, "%u.%u.%u.%u:%u", &b[0], &b[1], &b[2], &b[3], &b[4]) == 5);
    *ep = (tr_invite_ep_t){.ip = {(uint8_t)b[0], (uint8_t)b[1], (uint8_t)b[2], (uint8_t)b[3]}, .port = (uint16_t)b[4]};
}

static tr_invite_t of(const tr_jv_t *v) {
    tr_invite_t out;
    memset(&out, 0, sizeof(out));
    snprintf(out.id, sizeof(out.id), "%s", tr_jv_str(tr_jv_get(v, "id"), ""));
    out.at = tr_jv_i64(tr_jv_get(v, "at"), 0);
    snprintf(out.user, sizeof(out.user), "%s", tr_jv_str(tr_jv_get(v, "user"), ""));
    snprintf(out.name, sizeof(out.name), "%s", tr_jv_str(tr_jv_get(v, "name"), ""));
    const tr_jv_t *eps = tr_jv_get(v, "ep"), *nodes = tr_jv_get(v, "node");
    for (; out.ep_count < tr_jv_len(eps); ++out.ep_count) {
        ep_of(tr_jv_str(tr_jv_at(eps, out.ep_count), ""), &out.ep[out.ep_count]);
    }
    for (; out.node_count < tr_jv_len(nodes); ++out.node_count) {
        const tr_jv_t *node = tr_jv_at(nodes, out.node_count);
        snprintf(out.node[out.node_count].id, 33, "%s", tr_jv_str(tr_jv_get(node, "id"), ""));
        ep_of(tr_jv_str(tr_jv_get(node, "ep"), ""), &out.node[out.node_count].ep);
    }
    return out;
}

static void same(const tr_invite_t *a, const tr_invite_t *b) {
    assert(!strcmp(a->id, b->id) && a->at == b->at && !strcmp(a->user, b->user) && !strcmp(a->name, b->name));
    assert(a->ep_count == b->ep_count && a->node_count == b->node_count);
    for (size_t i = 0; i < a->ep_count; ++i) {
        assert(!memcmp(a->ep[i].ip, b->ep[i].ip, 4) && a->ep[i].port == b->ep[i].port);
    }
    for (size_t i = 0; i < a->node_count; ++i) {
        assert(!strcmp(a->node[i].id, b->node[i].id) && !memcmp(a->node[i].ep.ip, b->node[i].ep.ip, 4) &&
               a->node[i].ep.port == b->node[i].ep.port);
    }
}

int main(void) {
    static char json[1 << 15];
    FILE *f = fopen(FIXTURES "/invite.json", "r");
    assert(f);
    const size_t len = fread(json, 1, sizeof(json), f);
    fclose(f);
    tr_jv_t *root = tr_json_parse(json, len);
    assert(root);
    const tr_jv_t *made = tr_jv_get(root, "made"), *refused = tr_jv_get(root, "refused");
    assert(tr_jv_len(made) >= 4 && tr_jv_len(refused) >= 4);

    for (size_t i = 0; i < tr_jv_len(made); ++i) {
        const tr_jv_t *m = tr_jv_at(made, i);
        const char *want = tr_jv_str(tr_jv_get(m, "text"), "");
        tr_invite_t in = of(tr_jv_get(m, "in")), out = of(tr_jv_get(m, "out")), got;
        char text[TR_INVITE_TEXT_MAX + 1];
        assert(tr_invite_text(&in, text));
        assert(!strcmp(text, want));
        same(&in, &out);
        assert(tr_invite_parse(want, &got));
        same(&got, &out);
        /* A chat breaks long lines. */
        char broken[512];
        snprintf(broken, sizeof(broken), " %.40s\r\n %.60s\n\t%s \n", want, want + 40, want + 100);
        assert(tr_invite_parse(broken, &got));
        same(&got, &out);
    }
    for (size_t i = 0; i < tr_jv_len(refused); ++i) {
        tr_invite_t got;
        assert(!tr_invite_parse(tr_jv_str(tr_jv_get(tr_jv_at(refused, i), "text"), ""), &got));
    }
    tr_invite_t got;
    assert(!tr_invite_parse("", &got) && !tr_invite_parse("lightsout://me/", &got) &&
           !tr_invite_parse("hello", &got) && !tr_invite_parse("lightsout://me/AAAA====", &got));
    tr_json_free(root);
    puts("ok");
    return 0;
}
