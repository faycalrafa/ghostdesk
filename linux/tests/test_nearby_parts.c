/* The two stores of transfers that go on (R27): what the receiver has, and what the sender owes. */
#include "nearby/tr_nearby_outbox.h"
#include "nearby/tr_nearby_parts.h"

#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define TID "0123456789abcdef"
#define ID "fedcba9876543210"
#define PEER "0123456789abcdef0123456789abcdef"
#define OTHER "ffffffffffffffffffffffffffffffff"

static char g_root[64];

static const char *in(const char *leaf) {
    static char buf[4][128];
    static unsigned n;
    char *b = buf[n++ % 4];
    snprintf(b, sizeof(buf[0]), "%s/%s", g_root, leaf);
    return b;
}

static void write_file(const char *path, size_t size) {
    FILE *f = fopen(path, "w");
    assert(f);
    for (size_t i = 0; i < size; ++i) fputc('x', f);
    fclose(f);
}

static void test_parts(void) {
    tr_nearby_file_t files[2] = {{.name = "a.bin", .size = 100}, {.name = "b.bin", .size = 200}};
    tr_nearby_offer_t offer = {.files = files, .count = 2, .total = 300, .tid = TID, .device = "phone"};
    tr_nearby_part_info_t at;
    const char *why;
    tr_nearby_parts_t *p = tr_nearby_parts_open(in("parts.json"));
    assert(p && tr_nearby_parts_offer(p, PEER, &offer, &at, &why) == TR_NEARBY_PART_NEW);
    assert(tr_nearby_parts_begin(p, ID, PEER, "Pixel", &offer) && !tr_nearby_parts_begin(p, ID, PEER, "Pixel", &offer));
    /* Under way: a second connection must not write into the same file. */
    assert(tr_nearby_parts_offer(p, PEER, &offer, &at, &why) == TR_NEARBY_PART_NO && !strcmp(why, "busy"));
    write_file(in(".ghostdesk.part.1"), 55);
    tr_nearby_parts_at(p, TID, 1, in(".ghostdesk.part.1"), in("a.bin"));
    tr_nearby_parts_close(p); /* as after a crash: nobody said how far it was */

    p = tr_nearby_parts_open(in("parts.json"));
    assert(tr_nearby_parts_list(p, &at, 1) == 1 && at.before == 100 && at.at == 55 && !strcmp(at.id, ID));
    assert(tr_nearby_parts_offer(p, OTHER, &offer, &at, &why) == TR_NEARBY_PART_NO && !strcmp(why, "invalid"));
    files[1].size = 201; /* another list under the same tid */
    assert(tr_nearby_parts_offer(p, PEER, &offer, &at, &why) == TR_NEARBY_PART_NO && !strcmp(why, "invalid"));
    files[1].size = 200;
    assert(tr_nearby_parts_mark(p, ID, "me", NULL));
    assert(tr_nearby_parts_offer(p, PEER, &offer, &at, &why) == TR_NEARBY_PART_NO && !strcmp(why, "paused"));
    assert(tr_nearby_parts_mark(p, TID, "", NULL));
    assert(tr_nearby_parts_offer(p, PEER, &offer, &at, &why) == TR_NEARBY_PART_GO_ON && at.file == 1 && at.at == 55);
    tr_nearby_parts_end(p, TID, true);
    /* The part was removed by somebody: from the start of that file. */
    assert(unlink(in(".ghostdesk.part.1")) == 0);
    assert(tr_nearby_parts_offer(p, PEER, &offer, &at, &why) == TR_NEARBY_PART_GO_ON && at.file == 1 && at.at == 0);
    tr_nearby_parts_end(p, TID, true);
    /* Cancelled here: the part goes, and it is not asked about again. */
    write_file(in(".ghostdesk.part.2"), 10);
    assert(tr_nearby_parts_offer(p, PEER, &offer, &at, &why) == TR_NEARBY_PART_GO_ON);
    tr_nearby_parts_at(p, TID, 1, in(".ghostdesk.part.2"), NULL);
    tr_nearby_parts_end(p, TID, true);
    assert(tr_nearby_parts_mark(p, ID, "gone", NULL) && access(in(".ghostdesk.part.2"), F_OK) != 0);
    assert(tr_nearby_parts_offer(p, PEER, &offer, &at, &why) == TR_NEARBY_PART_NO && !strcmp(why, "declined"));
    assert(tr_nearby_parts_list(p, &at, 1) == 0);
    tr_nearby_parts_close(p);
}

/* A week without a byte, and a list that somebody wrote: only parts of ours are ever removed. */
static void test_old_parts(void) {
    write_file(in("precious"), 5), write_file(in(".ghostdesk.part.3"), 5);
    FILE *f = fopen(in("old.json"), "w");
    assert(f);
    fprintf(f, "[{\"tid\":\"" TID "\",\"id\":\"" ID "\",\"peer\":\"" PEER "\",\"files\":[{\"name\":\"a\",\"size\":9}],\"file\":0,"
               "\"location\":\"%s\",\"at_ms\":1000},"
               "{\"tid\":\"" ID "\",\"id\":\"" TID "\",\"peer\":\"" PEER "\",\"files\":[{\"name\":\"a\",\"size\":9}],\"file\":0,"
               "\"location\":\"%s\",\"at_ms\":1000}, 7, {\"tid\":\"short\"}]", in("precious"), in(".ghostdesk.part.3"));
    fclose(f);
    tr_nearby_part_info_t at;
    tr_nearby_parts_t *p = tr_nearby_parts_open(in("old.json"));
    assert(p && tr_nearby_parts_list(p, &at, 1) == 0);
    assert(access(in("precious"), F_OK) == 0 && access(in(".ghostdesk.part.3"), F_OK) != 0);
    tr_nearby_parts_close(p);
}

static bool yes(void *user, const char *peer) { return !user || strcmp(user, peer) == 0; }

static void test_outbox(void) {
    write_file(in("one"), 10);
    struct stat st;
    assert(stat(in("one"), &st) == 0);
    tr_nearby_source_t s = {.path = strdup(in("one"))}, *files = NULL;
    tr_nearby_source_take(&s, &st);
    tr_nearby_out_t e = {.tid = TID, .id = ID, .peer = PEER, .count = 1, .total = 10}, out;
    tr_nearby_outbox_t *o = tr_nearby_outbox_open(in("outbox.json"));
    assert(o && tr_nearby_outbox_add(o, &e, &s) && !tr_nearby_outbox_next(o, yes, NULL, &out, &files));
    tr_nearby_outbox_ended(o, TID, 4, "", NULL);
    assert(!tr_nearby_outbox_next(o, yes, NULL, &out, &files)); /* not before 2 s */
    assert(tr_nearby_outbox_pause(o, ID, "me") && !tr_nearby_outbox_next(o, yes, NULL, &out, &files));
    tr_nearby_outbox_close(o);

    o = tr_nearby_outbox_open(in("outbox.json"));
    assert(!tr_nearby_outbox_next(o, yes, NULL, &out, &files)); /* still paused by its owner */
    assert(tr_nearby_outbox_pause(o, TID, "") && !tr_nearby_outbox_next(o, yes, (void *)OTHER, &out, &files));
    assert(tr_nearby_outbox_next(o, yes, (void *)PEER, &out, &files) && out.done == 4 && tr_nearby_source_same(&files[0], &st));
    tr_nearby_sources_free(files, 1);
    write_file(in("one"), 11);
    assert(stat(in("one"), &st) == 0 && !tr_nearby_source_same(&s, &st));
    tr_nearby_outbox_ended(o, TID, 4, "", "changed");
    assert(tr_nearby_outbox_get(o, ID, &out, NULL) && out.over && !strcmp(out.why, "changed"));
    assert(!tr_nearby_outbox_pause(o, ID, "me") && tr_nearby_outbox_list(o, &out, 1) == 0);
    tr_nearby_outbox_remove(o, ID);
    assert(!tr_nearby_outbox_get(o, ID, &out, NULL));
    tr_nearby_outbox_close(o);
    free(s.path);
}

int main(void) {
    snprintf(g_root, sizeof(g_root), "/tmp/tr-parts-XXXXXX");
    assert(mkdtemp(g_root));
    test_parts();
    test_old_parts();
    test_outbox();
    char cmd[128];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", g_root);
    assert(system(cmd) == 0);
    puts("test_nearby_parts: ok");
    return 0;
}
