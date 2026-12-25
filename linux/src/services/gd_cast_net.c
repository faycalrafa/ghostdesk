#include "services/gd_cast_net.h"

#include "util/tr_curl.h"

#include <arpa/inet.h>
#include <ctype.h>
#include <ifaddrs.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <unistd.h>

enum { ADDR_PUBLIC, ADDR_PRIVATE, ADDR_REFUSED };

/* ---- addresses ---------------------------------------------------------------------------- */

#ifdef GD_CAST_TEST_HOOKS
static struct {
    char ip[64];
    int cls;
} g_test[8];
static int g_tests;

void gd_cast_test_address(const char *ip, int cls) {
    if (g_tests >= 8) return;
    snprintf(g_test[g_tests].ip, sizeof(g_test[0].ip), "%s", ip);
    g_test[g_tests++].cls = cls;
}
#endif

static int class_v4(uint32_t a) { /* host order */
    if (a >> 24 == 0 || a >> 24 == 127 || a >> 16 == 0xa9fe || a >> 28 >= 0xe) return ADDR_REFUSED;
    if (a >> 24 == 10 || a >> 20 == 0xac1 || a >> 16 == 0xc0a8 || a >> 22 == (0x6440 >> 6) || a >> 8 == 0xc00000 ||
        a >> 17 == (0xc612 >> 1))
        return ADDR_PRIVATE;
    return ADDR_PUBLIC;
}

static bool same_prefix(const unsigned char *a, const unsigned char *b, const unsigned char *mask, size_t n) {
    for (size_t i = 0; i < n; ++i)
        if ((a[i] ^ b[i]) & mask[i]) return false;
    return true;
}

/* This host's own addresses and its local networks are not public, whatever their range. */
static bool on_link(int family, const void *addr) {
    struct ifaddrs *list = NULL;
    if (getifaddrs(&list) != 0) return true;
    bool found = false;
    for (struct ifaddrs *i = list; i && !found; i = i->ifa_next) {
        if (!i->ifa_addr || !i->ifa_netmask || i->ifa_addr->sa_family != family) continue;
        const unsigned char *own, *mask;
        size_t n;
        if (family == AF_INET) {
            own = (const unsigned char *)&((struct sockaddr_in *)(void *)i->ifa_addr)->sin_addr;
            mask = (const unsigned char *)&((struct sockaddr_in *)(void *)i->ifa_netmask)->sin_addr;
            n = 4;
        } else {
            own = (const unsigned char *)&((struct sockaddr_in6 *)(void *)i->ifa_addr)->sin6_addr;
            mask = (const unsigned char *)&((struct sockaddr_in6 *)(void *)i->ifa_netmask)->sin6_addr;
            n = 16;
        }
        /* A route-wide mask (a VPN's) says nothing about what is near. */
        bool narrow = mask[0] == 0xff && (family == AF_INET || (mask[1] == 0xff && mask[2] == 0xff && mask[3] == 0xff));
        found = memcmp(own, addr, n) == 0 || (narrow && same_prefix(own, addr, mask, n));
    }
    freeifaddrs(list);
    return found;
}

static int classify(int family, const void *addr) {
    const unsigned char *b = addr;
#ifdef GD_CAST_TEST_HOOKS
    char text[64] = "";
    inet_ntop(family, addr, text, sizeof(text));
    for (int i = 0; i < g_tests; ++i)
        if (strcmp(text, g_test[i].ip) == 0) return g_test[i].cls;
#endif
    if (family == AF_INET) {
        uint32_t a;
        memcpy(&a, addr, 4);
        int cls = class_v4(ntohl(a));
        return cls == ADDR_PUBLIC && on_link(family, addr) ? ADDR_PRIVATE : cls;
    }
    if (family != AF_INET6) return ADDR_REFUSED;
    static const unsigned char mapped[12] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xff};
    static const unsigned char nat64[12] = {0, 0x64, 0xff, 0x9b};
    static const unsigned char zero[12] = {0};
    if (memcmp(b, mapped, 12) == 0 || memcmp(b, nat64, 12) == 0) return classify(AF_INET, b + 12);
    if (b[0] == 0x20 && b[1] == 0x02) return classify(AF_INET, b + 2); /* 6to4 */
    if (memcmp(b, nat64, 4) == 0 && b[4] == 0 && b[5] == 1) return ADDR_REFUSED; /* local NAT64 */
    if (memcmp(b, zero, 12) == 0) return ADDR_REFUSED; /* ::, ::1 and the old v4 form */
    if (b[0] == 0xff || (b[0] == 0xfe && (b[1] & 0xc0) == 0x80)) return ADDR_REFUSED;
    if ((b[0] & 0xfe) == 0xfc || (b[0] == 0xfe && (b[1] & 0xc0) == 0xc0)) return ADDR_PRIVATE;
    return on_link(family, addr) ? ADDR_PRIVATE : ADDR_PUBLIC;
}

#ifdef GD_CAST_TEST_HOOKS
int gd_cast_test_class(const char *ip) {
    unsigned char b[16];
    int family = strchr(ip, ':') ? AF_INET6 : AF_INET;
    return inet_pton(family, ip, b) == 1 ? classify(family, b) : -1;
}
#endif

/* http or https, a host, no name and password, nothing a parser could read two ways. */
bool gd_cast_url_ok(const char *url, char *host, size_t host_cap) {
    size_t skip = strncasecmp(url, "http://", 7) == 0 ? 7 : strncasecmp(url, "https://", 8) == 0 ? 8 : 0;
    if (!skip || strlen(url) >= GD_CAST_URL_MAX) return false;
    for (const unsigned char *p = (const unsigned char *)url; *p; ++p)
        if (*p <= 0x20 || *p == 0x7f) return false;
    const char *a = url + skip;
    size_t n = strcspn(a, "/?#");
    if (n == 0 || memchr(a, '@', n) || memchr(a, '\\', n)) return false;
    const char *end;
    if (a[0] == '[') {
        ++a;
        end = memchr(a, ']', n - 1);
        if (!end) return false;
    } else {
        end = memchr(a, ':', n);
        if (!end) end = a + n;
    }
    /* A "%" would be decoded into another name than the one looked at here. */
    if (end == a || (size_t)(end - a) >= host_cap || memchr(a, '%', (size_t)(end - a))) return false;
    memcpy(host, a, (size_t)(end - a));
    host[end - a] = '\0';
    return true;
}

/* Whether the owner's own link names a host at home. The address is checked again anyway. */
bool gd_cast_url_private(const char *url) {
    char host[256];
    unsigned char b[16];
    if (!gd_cast_url_ok(url, host, sizeof(host))) return false;
    if (inet_pton(AF_INET, host, b) == 1) return classify(AF_INET, b) == ADDR_PRIVATE;
    if (inet_pton(AF_INET6, host, b) == 1) return classify(AF_INET6, b) == ADDR_PRIVATE;
    size_t n = strlen(host);
    if (n && host[n - 1] == '.') host[--n] = '\0';
    /* Plain ASCII names only: a parser may turn anything else into another name. */
    bool letter = false;
    for (const char *p = host; *p; ++p) {
        if (!isalnum((unsigned char)*p) && *p != '-' && *p != '_' && *p != '.') return false;
        if (isalpha((unsigned char)*p)) letter = true;
    }
    if (!letter) return false;
    if (!strchr(host, '.')) return true;
    static const char *const ends[] = {".local", ".lan", ".home", ".home.arpa", ".internal", ".ts.net"};
    for (size_t i = 0; i < sizeof(ends) / sizeof(ends[0]); ++i) {
        size_t e = strlen(ends[i]);
        if (n > e && strcasecmp(host + n - e, ends[i]) == 0) return true;
    }
    return false;
}

/* ---- one request, redirects followed by hand so that each is checked --------------------- */

/* As in <curl/curl.h>, which is not needed to build. */
struct cast_sockaddr {
    int family, socktype, protocol;
    unsigned int addrlen;
    struct sockaddr addr;
};

static int open_socket(void *user, int purpose, struct cast_sockaddr *a) {
    gd_cast_get_t *g = user;
    (void)purpose;
    int cls = ADDR_REFUSED;
    if (a->family == AF_INET && a->addrlen >= sizeof(struct sockaddr_in))
        cls = classify(AF_INET, (const char *)&a->addr + offsetof(struct sockaddr_in, sin_addr));
    else if (a->family == AF_INET6 && a->addrlen >= sizeof(struct sockaddr_in6))
        cls = classify(AF_INET6, (const char *)&a->addr + offsetof(struct sockaddr_in6, sin6_addr));
    if (cls == ADDR_REFUSED || (cls == ADDR_PRIVATE && !g->allow_private)) {
        return -1;
    }
    if (cls == ADDR_PUBLIC) g->saw_public = true;
    return socket(a->family, a->socktype | SOCK_CLOEXEC, a->protocol);
}

static bool header_value(const char *line, size_t len, const char *name, char *out, size_t cap) {
    size_t n = strlen(name);
    if (len <= n || strncasecmp(line, name, n) != 0 || line[n] != ':') return false;
    const char *p = line + n + 1, *end = line + len;
    while (p < end && (*p == ' ' || *p == '\t')) ++p;
    while (end > p && (end[-1] == '\r' || end[-1] == '\n' || end[-1] == ' ')) --end;
    if ((size_t)(end - p) >= cap) return false;
    memcpy(out, p, (size_t)(end - p));
    out[end - p] = '\0';
    return true;
}

static size_t on_header(char *line, size_t size, size_t nmemb, void *user) {
    gd_cast_get_t *g = user;
    size_t len = size * nmemb;
    char value[128];
    if (len > 5 && strncmp(line, "HTTP/", 5) == 0) {
        g->type[0] = g->location[0] = '\0';
        g->length = g->range_start = g->range_total = -1;
    } else if (header_value(line, len, "Content-Type", value, sizeof(value))) {
        snprintf(g->type, sizeof(g->type), "%s", value);
    } else if (header_value(line, len, "Content-Length", value, sizeof(value))) {
        g->length = strtoll(value, NULL, 10);
        if (g->length < 0) g->length = -1;
    } else if (header_value(line, len, "Content-Range", value, sizeof(value))) {
        long long a, b, total;
        if (sscanf(value, "bytes %lld-%lld/%lld", &a, &b, &total) == 3 && a >= 0 && b >= a && total > b) {
            g->range_start = a;
            g->range_total = total;
        }
    } else {
        header_value(line, len, "Location", g->location, sizeof(g->location));
    }
    return len;
}

static bool redirect_status(long s) { return s == 301 || s == 302 || s == 303 || s == 307 || s == 308; }

static bool answer_head(gd_cast_get_t *g) {
    if (g->headed) return true;
    ((const tr_curl_api_t *)g->curl)->easy_getinfo(g->easy, TR_CURLINFO_RESPONSE_CODE, &g->status);
    if (redirect_status(g->status)) return true;
    g->headed = true;
    return !g->head || g->head(g);
}

static size_t on_body(char *data, size_t size, size_t nmemb, void *user) {
    gd_cast_get_t *g = user;
    size_t len = size * nmemb;
    if (!answer_head(g)) return 0;
    if (!g->headed || len == 0) return len;
    if (g->body && !g->body(g, data, len)) return 0;
    return len;
}

static int on_progress(void *user, long long a, long long b, long long c, long long d) {
    gd_cast_get_t *g = user;
    (void)a, (void)b, (void)c, (void)d;
    return (g->stop && atomic_load(g->stop)) || (g->stop2 && atomic_load(g->stop2));
}

/* A Location or a playlist line against where it was found. */
bool gd_cast_url_resolve(const char *base, const char *ref, char *out, size_t cap) {
    const char *colon = strchr(ref, ':');
    int n;
    if (colon && colon < ref + strcspn(ref, "/?#")) {
        n = snprintf(out, cap, "%s", ref); /* has its own scheme */
    } else {
        const char *auth = strstr(base, "://");
        if (!auth) return false;
        auth += 3;
        const char *path = auth + strcspn(auth, "/?#");
        const char *query = path + strcspn(path, "?#");
        const char *dir = query;
        while (dir > path && dir[-1] != '/') --dir;
        if (ref[0] == '/' && ref[1] == '/')
            n = snprintf(out, cap, "%.*s%s", (int)(auth - 2 - base), base, ref);
        else if (ref[0] == '/')
            n = snprintf(out, cap, "%.*s%s", (int)(path - base), base, ref);
        else if (ref[0] == '?')
            n = snprintf(out, cap, "%.*s%s", (int)(query - base), base, ref);
        else if (dir == path)
            n = snprintf(out, cap, "%.*s/%s", (int)(path - base), base, ref);
        else
            n = snprintf(out, cap, "%.*s%s", (int)(dir - base), base, ref);
    }
    char host[256];
    return n > 0 && (size_t)n < cap && gd_cast_url_ok(out, host, sizeof(host));
}


static bool get_once(gd_cast_get_t *g) {
    const tr_curl_api_t *curl = tr_curl_get();
    char host[256];
    if (!curl || !gd_cast_url_ok(g->final_url, host, sizeof(host))) return false;
    void *easy = curl->easy_init();
    if (!easy) return false;
    g->curl = curl;
    g->easy = easy;
    g->status = 0;
    g->headed = g->saw_public = false;
    /* What keeps the request where it may go: without any one of these it is not made. */
    bool safe = curl->easy_setopt(easy, TR_CURLOPT_URL, g->final_url) == 0 &&
                curl->easy_setopt(easy, TR_CURLOPT_FOLLOWLOCATION, 0L) == 0 &&
                curl->easy_setopt(easy, TR_CURLOPT_PROXY, "") == 0 &&
                curl->easy_setopt(easy, TR_CURLOPT_PROTOCOLS, (long)(TR_CURLPROTO_HTTP | TR_CURLPROTO_HTTPS)) == 0 &&
                curl->easy_setopt(easy, TR_CURLOPT_OPENSOCKETFUNCTION, open_socket) == 0 &&
                curl->easy_setopt(easy, TR_CURLOPT_OPENSOCKETDATA, g) == 0;
    int rc = -1;
    if (safe) {
        curl->easy_setopt(easy, TR_CURLOPT_NOSIGNAL, 1L);
        curl->easy_setopt(easy, TR_CURLOPT_CONNECTTIMEOUT_MS, 10000L);
        curl->easy_setopt(easy, TR_CURLOPT_LOW_SPEED_LIMIT, 1L);
        curl->easy_setopt(easy, TR_CURLOPT_LOW_SPEED_TIME, 20L);
        curl->easy_setopt(easy, TR_CURLOPT_HEADERFUNCTION, on_header);
        curl->easy_setopt(easy, TR_CURLOPT_HEADERDATA, g);
        curl->easy_setopt(easy, TR_CURLOPT_WRITEFUNCTION, on_body);
        curl->easy_setopt(easy, TR_CURLOPT_WRITEDATA, g);
        curl->easy_setopt(easy, TR_CURLOPT_NOPROGRESS, 0L);
        curl->easy_setopt(easy, TR_CURLOPT_XFERINFOFUNCTION, on_progress);
        curl->easy_setopt(easy, TR_CURLOPT_XFERINFODATA, g);
        if (g->range) curl->easy_setopt(easy, TR_CURLOPT_RANGE, g->range);
        rc = curl->easy_perform(easy);
        if (rc == 0 && !answer_head(g)) rc = -1; /* an empty body */
    }
    curl->easy_cleanup(easy);
    return rc == 0;
}

bool gd_cast_get(gd_cast_get_t *g) {
    if (strlen(g->url) >= sizeof(g->final_url)) return false;
    snprintf(g->final_url, sizeof(g->final_url), "%s", g->url);
    for (int hop = 0; hop <= GD_CAST_REDIRECTS; ++hop) {
        if ((g->stop && atomic_load(g->stop)) || (g->stop2 && atomic_load(g->stop2))) return false;
        bool ok = get_once(g);
        /* What a public server names may not be at home. */
        g->allow_private = g->allow_private && !g->saw_public;
        if (!ok) return false;
        if (!redirect_status(g->status)) return true;
        char next[GD_CAST_URL_MAX];
        if (!g->location[0] || !gd_cast_url_resolve(g->final_url, g->location, next, sizeof(next))) return false;
        snprintf(g->final_url, sizeof(g->final_url), "%s", next);
    }
    return false;
}
