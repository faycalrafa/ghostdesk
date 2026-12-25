#include "test_nearby_channel.h"

#include <stdio.h>
#include <string.h>

/* ---- a peer under the control of the test ---- */

static void raw_open(raw_t *r, int host, const char *key) {
    raw_offer_from(r, host, key, NULL);
    OK(tr_nearby_frame_write(&r->t, strdup("{\"v\":1,\"type\":\"service\",\"service\":\"test\",\"name\":\"raw\","
                                           "\"device\":\"phone\",\"args\":{}}"), 5000));
}

static void raw_reads(raw_t *r, const char *want) {
    char *json = NULL;
    size_t len = 0;
    OK(tr_nearby_frame_read(&r->t, &json, &len, soon()));
    if (!strstr(json, want)) {
        fprintf(stderr, "got %s, want %s\n", json, want);
        abort();
    }
    free(json);
}

static void raw_header(raw_t *r, uint32_t n, uint8_t kind) {
    uint8_t h[5] = {(uint8_t)(n >> 24), (uint8_t)(n >> 16), (uint8_t)(n >> 8), (uint8_t)n, kind};
    OK(tr_nearby_tls_write(&r->t, h, sizeof(h), 5000));
}

void test_bad_packets(void) {
    begin_channels(false, 0);
    const struct {
        uint32_t len;
        uint8_t kind;
    } bad[] = {{0, 2}, {TR_NEARBY_PACKET_MAX + 1, 2}, {UINT32_MAX, 2}, {TR_NEARBY_JSON_MAX + 2, 1}};
    for (int i = 0; i < 4; ++i) {
        raw_t r;
        raw_open(&r, 2, "raw");
        raw_reads(&r, "accept");
        raw_header(&r, bad[i].len, bad[i].kind);
        if (bad[i].len == TR_NEARBY_JSON_MAX + 2) {
            static const uint8_t filling[TR_NEARBY_JSON_MAX];
            OK(tr_nearby_tls_write(&r.t, filling, sizeof(filling), 5000));
            OK(tr_nearby_tls_write(&r.t, filling, 1, 5000));
        }
        closes(&SB, i + 1, "invalid");
        raw_close(&r);
    }
    /* What is unknown or not an object is ignored; a reason that is no reason becomes "ended". */
    raw_t r;
    raw_open(&r, 2, "raw");
    raw_reads(&r, "accept");
    static const char *const messages[] = {"nonsense", "[1]", "{\"t\":7}", "{\"t\":\"bye\",\"reason\":\"<b>\"}"};
    for (int i = 0; i < 4; ++i) {
        raw_header(&r, (uint32_t)strlen(messages[i]) + 1, 1);
        OK(tr_nearby_tls_write(&r.t, messages[i], strlen(messages[i]), 5000));
    }
    closes(&SB, 5, "ended");
    assert(SB.json == 0 && SB.got == 0);
    raw_close(&r);

    tr_nearby_test_idle(B, 300); /* silence */
    raw_open(&r, 2, "raw");
    raw_reads(&r, "accept");
    int64_t since = tr_nearby_now_ms();
    closes(&SB, 6, "connection");
    assert(tr_nearby_now_ms() - since >= 250);
    raw_close(&r);
    end_channels();
}

void test_prompts_full(void) {
    begin_channels(false, 0);
    g_verdict = TR_NEARBY_ASK_OWNER;
    static raw_t r[TR_NEARBY_PROMPTS_MAX + 1];
    static const char *const keys[] = {"q0", "q1", "q2", "q3"};
    for (int i = 0; i < TR_NEARBY_PROMPTS_MAX; ++i) {
        raw_open(&r[i], 2 + i, keys[i]);
        (void)prompted((size_t)i + 1);
    }
    raw_open(&r[TR_NEARBY_PROMPTS_MAX], 9, keys[TR_NEARBY_PROMPTS_MAX]);
    raw_reads(&r[TR_NEARBY_PROMPTS_MAX], "\"busy\"");
    raw_close(&r[TR_NEARBY_PROMPTS_MAX]);
    OK(tr_nearby_tls_write(&r[0].t, "x", 1, 5000)); /* the asker must stay silent */
    (void)prompted(TR_NEARBY_PROMPTS_MAX - 1);
    for (int i = 0; i < TR_NEARBY_PROMPTS_MAX; ++i) raw_close(&r[i]);
    (void)prompted(0);
    assert(!SB.opened && !SB.closed);
    end_channels();
}

void test_limits_of_channels(void) {
    begin_channels(false, 0);
    static raw_t r[TR_NEARBY_CHANNELS_MAX + 3];
    static const char *const keys[] = {"p0", "p1", "p2", "p3", "p4", "p5", "p6"};
    int open = 0;
    for (int d = 0; d < 6 && open < TR_NEARBY_CHANNELS_MAX; ++d) {
        for (int i = 0; i < TR_NEARBY_CHANNELS_PER_DEVICE && open < TR_NEARBY_CHANNELS_MAX; ++i, ++open) {
            raw_open(&r[open], 2 + d, keys[d]); /* many more than the connections allowed at once */
            raw_reads(&r[open], "accept");
        }
        if (d == 0) {
            raw_open(&r[open], 2, keys[0]);
            raw_reads(&r[open], "\"limit\"");
            raw_close(&r[open]);
        }
    }
    raw_open(&r[open], 9, keys[6]);
    raw_reads(&r[open], "\"limit\"");
    raw_close(&r[open]);
    WAIT(SB.opened == TR_NEARBY_CHANNELS_MAX);
    for (int i = 0; i < open; ++i) raw_close(&r[i]);
    WAIT(SB.closed == TR_NEARBY_CHANNELS_MAX);
    end_channels();
}
