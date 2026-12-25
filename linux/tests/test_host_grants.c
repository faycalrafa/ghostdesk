#include "host/tr_host_grants.h"

#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <string.h>

/* The permissions that let a nearby device in */

#define A "0000000000000000000000000000000a"
#define B "0000000000000000000000000000000b"
#define IP "192.168.1.5"

static tr_host_grants_t g;

static void test_who(void) {
    char t[65], other[65], id[33];
    assert(tr_host_grants_issue(&g, A, IP, true, 1000, t) && strlen(t) == 64);
    assert(strspn(t, "0123456789abcdef") == 64);
    assert(tr_host_grants_check(&g, t, IP, 1000, id) && strcmp(id, A) == 0);
    assert(tr_host_grants_check(&g, t, IP, 1000, NULL));
    assert(!tr_host_grants_check(&g, t, "192.168.1.6", 1000, id) && !id[0]);
    memcpy(other, t, sizeof(t));
    other[63] = other[63] == '0' ? '1' : '0';
    assert(!tr_host_grants_check(&g, other, IP, 1000, id));
    assert(!tr_host_grants_check(&g, "", IP, 1000, id) && !tr_host_grants_check(&g, "A3K9M7", IP, 1000, id));
    assert(tr_host_grants_issue(&g, A, IP, true, 1000, other) && strcmp(other, t) != 0);
    assert(!tr_host_grants_issue(&g, "", IP, true, 1000, other) && !tr_host_grants_issue(&g, A, "", true, 1000, other));
    tr_host_grants_forget_all(&g);
    assert(tr_host_grants_count(&g) == 0 && !tr_host_grants_check(&g, t, IP, 1000, id));
}

static void test_expiry(void) {
    char p[65], s[65];
    const uint64_t day = TR_HOST_GRANT_PAIRED_MS, idle = TR_HOST_GRANT_IDLE_MS;
    assert(tr_host_grants_issue(&g, A, IP, true, 1000, p) && tr_host_grants_issue(&g, B, IP, false, 1000, s));
    /* Paired: from its last use. Others: two minutes without a request. */
    assert(tr_host_grants_check(&g, s, IP, 1000 + idle - 1, NULL));
    assert(!tr_host_grants_check(&g, s, IP, 1000 + 2 * idle - 1, NULL));
    assert(tr_host_grants_check(&g, p, IP, 1000 + day - 1, NULL));
    assert(tr_host_grants_check(&g, p, IP, 1000 + 2 * day - 2, NULL));
    assert(!tr_host_grants_check(&g, p, IP, 1000 + 3 * day, NULL));
    tr_host_grants_expire(&g, 1000 + 3 * day);
    assert(tr_host_grants_count(&g) == 0);
    /* An open session keeps it, but a stranger never beyond twelve hours. */
    assert(tr_host_grants_issue(&g, B, IP, false, 0, s));
    uint64_t at = 0;
    while (at + 5000 < TR_HOST_GRANT_LIFE_MS) {
        at += 5000;
        assert(tr_host_grants_used(&g, B, at));
        tr_host_grants_expire(&g, at);
    }
    assert(tr_host_grants_count(&g) == 1);
    assert(!tr_host_grants_used(&g, B, TR_HOST_GRANT_LIFE_MS) && !tr_host_grants_check(&g, s, IP, TR_HOST_GRANT_LIFE_MS, NULL));
    tr_host_grants_expire(&g, TR_HOST_GRANT_LIFE_MS);
    assert(tr_host_grants_count(&g) == 0 && !tr_host_grants_used(&g, B, 0));
}

static void test_removal_and_places(void) {
    char t[TR_HOST_GRANTS_MAX + 1][65], id[33];
    for (int i = 0; i < TR_HOST_GRANTS_MAX; ++i) {
        assert(tr_host_grants_issue(&g, i == 1 ? B : A, IP, i != 2, 100 + (uint64_t)i, t[i]));
    }
    assert(tr_host_grants_count(&g) == TR_HOST_GRANTS_MAX);
    assert(tr_host_grants_check(&g, t[0], IP, 500, NULL)); /* now the second is unused longest */
    assert(tr_host_grants_issue(&g, A, IP, true, 501, t[TR_HOST_GRANTS_MAX]));
    assert(tr_host_grants_count(&g) == TR_HOST_GRANTS_MAX && !tr_host_grants_check(&g, t[1], IP, 501, id));
    assert(tr_host_grants_check(&g, t[0], IP, 501, id) && tr_host_grants_check(&g, t[TR_HOST_GRANTS_MAX], IP, 501, id));
    tr_host_grants_forget_stranger(&g, A);
    assert(tr_host_grants_count(&g) == TR_HOST_GRANTS_MAX - 1 && !tr_host_grants_check(&g, t[2], IP, 501, id));
    tr_host_grants_forget(&g, A);
    assert(tr_host_grants_count(&g) == 0);
}

int main(void) {
    tr_host_grants_init(&g);
    test_who();
    test_expiry();
    test_removal_and_places();
    tr_host_grants_destroy(&g);
    puts("test_host_grants: ok");
    return 0;
}
