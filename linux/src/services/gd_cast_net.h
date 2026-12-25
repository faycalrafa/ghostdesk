#pragma once

#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>

/* Where a cast may fetch from, and the one request that keeps to it: loopback and link-local
 * never, a private address only for a private link of the owner. Redirects are followed by
 * hand, so that each is checked. */

#define GD_CAST_URL_MAX 4096
#define GD_CAST_REDIRECTS 5

typedef struct gd_cast_get gd_cast_get_t;
struct gd_cast_get {
    const char *url;
    bool allow_private; /* in: for this link; out: for what it names */
    const char *range;  /* "a-b" or NULL */
    const atomic_bool *stop, *stop2;
    bool (*head)(gd_cast_get_t *g); /* false ends the request */
    bool (*body)(gd_cast_get_t *g, const void *data, size_t len);
    void *user;
    /* the answer */
    long status;
    long long length, range_start, range_total; /* -1 when not said */
    char type[128];
    char final_url[GD_CAST_URL_MAX];
    char location[GD_CAST_URL_MAX];
    /* inside */
    const void *curl;
    void *easy;
    bool saw_public, headed;
};

/* False when refused, unreachable or cut off. */
bool gd_cast_get(gd_cast_get_t *g);
/* http or https with a host (copied to `host`), no name and password, nothing a parser could
 * read two ways. */
bool gd_cast_url_ok(const char *url, char *host, size_t host_cap);
/* Whether the owner's own link names a host at home. */
bool gd_cast_url_private(const char *url);
/* A Location or a playlist line against where it was found; http and https only. */
bool gd_cast_url_resolve(const char *base, const char *ref, char *out, size_t cap);

#ifdef GD_CAST_TEST_HOOKS
enum { GD_CAST_ADDR_PUBLIC, GD_CAST_ADDR_PRIVATE, GD_CAST_ADDR_REFUSED };
/* Makes one address count as `cls`, so that a test server on loopback can stand for a host. */
void gd_cast_test_address(const char *ip, int cls);
int gd_cast_test_class(const char *ip);
#endif
