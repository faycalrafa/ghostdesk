/* The cast relay against small servers on loopback: 127.0.0.2 stands for a public host,
 * 127.0.0.3 for one at home. */
#include "services/gd_cast_hls.h"
#include "services/gd_cast_http.h"
#include "test_cast_upstream.h"
#include "tr_proc.h"

#include <arpa/inet.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

typedef struct {
    gd_cast_cache_t *cache;
    gd_cast_source_t *source;
    gd_cast_http_t *http;
    char token[GD_CAST_TOKEN_LEN + 1];
} cast_t;

static char g_state[GD_CAST_STATE_MAX + 1];

static bool asset(void *u, const char *name, const void **data, size_t *len) {
    (void)u;
    *data = name;
    *len = strlen(name);
    return true;
}
static size_t clock_json(void *u, unsigned r, char *json, size_t cap) {
    (void)u, (void)r;
    return (size_t)snprintf(json, cap, "{\"pos\":1}");
}
static void on_state(void *u, unsigned r, const char *body, size_t len) {
    (void)u, (void)r;
    memcpy(g_state, body, len + 1);
}
static const gd_cast_http_ops_t OPS = {.asset = asset, .clock = clock_json, .state = on_state};

static uint32_t ip(const char *s) {
    uint32_t a = 0;
    inet_pton(AF_INET, s, &a);
    return a;
}

static gd_cast_source_t *open_what(gd_cast_cache_t *cache, const char *what, const char **reason, char *err) {
    atomic_bool stop = false;
    return gd_cast_source_open(cache, what, &stop, reason, err, 200);
}

static cast_t start(const char *what) {
    cast_t c = {.cache = gd_cast_cache_new(16)};
    const char *reason = NULL;
    char err[200] = "";
    CHECK(c.cache);
    c.source = open_what(c.cache, what, &reason, err);
    if (!c.source) fprintf(stderr, "open %s: %s %s\n", what, reason, err);
    CHECK(c.source);
    c.http = gd_cast_http_new(c.cache, c.source, &OPS);
    CHECK(c.http && gd_cast_http_port(c.http));
    CHECK(gd_cast_http_add(c.http, ip("127.0.0.1"), c.token, NULL));
    CHECK(strlen(c.token) == 64 && strspn(c.token, "0123456789abcdef") == 64);
    return c;
}

static void end(cast_t *c) {
    gd_cast_http_free(c->http);
    gd_cast_source_unref(c->source);
    gd_cast_cache_free(c->cache);
}

static answer_t get(cast_t *c, const char *what, const char *extra) {
    char path[256];
    snprintf(path, sizeof(path), "/c/%s/%s", c->token, what);
    return ask_from("127.0.0.1", gd_cast_http_port(c->http), "GET", path, extra, NULL);
}

static int status_of(cast_t *c, const char *what, const char *extra) {
    answer_t a = get(c, what, extra);
    free(a.body);
    return a.status;
}

static char *url(const char *base, const char *path) {
    static char u[4][256];
    static int i;
    i = (i + 1) % 4;
    snprintf(u[i], sizeof(u[i]), "%s%s", base, path);
    return u[i];
}

/* ---- tests -------------------------------------------------------------------------------- */

static void *reader(void *arg) {
    cast_t *c = arg;
    answer_t a = get(c, "media", NULL);
    CHECK(a.status == 200 && a.len == BIG && memcmp(a.body, g_big, BIG) == 0);
    free(a.body);
    return NULL;
}

static void test_readers_and_ranges(void) {
    cast_t c = start(url(g_public, "/moved.mp4"));
    pthread_t t[5];
    cast_t each[5];
    /* Five readers, each its own receiver: one receiver may have only four requests. */
    for (int i = 0; i < 5; ++i) {
        each[i] = c;
        if (i) CHECK(gd_cast_http_add(c.http, ip("127.0.0.1"), each[i].token, NULL));
    }
    char sixth[65];
    CHECK(!gd_cast_http_add(c.http, ip("127.0.0.1"), sixth, NULL));
    for (int i = 0; i < 5; ++i) CHECK(pthread_create(&t[i], NULL, reader, &each[i]) == 0);
    for (int i = 0; i < 5; ++i) pthread_join(t[i], NULL);
    for (int i = 0; i < 4; ++i) CHECK(atomic_load(&g_block[i]) == 1);

    answer_t a = get(&c, "media", "Range: bytes=1048570-1048589\r\n");
    CHECK(a.status == 206 && a.len == 20 && memcmp(a.body, g_big + 1048570, 20) == 0);
    CHECK(strstr(a.head, "Content-Range: bytes 1048570-1048589/3670016"));
    CHECK(strstr(a.head, "Content-Type: video/mp4") && strstr(a.head, "X-Content-Type-Options: nosniff"));
    CHECK(strstr(a.head, "Referrer-Policy: no-referrer") && strstr(a.head, "Cache-Control: no-store"));
    free(a.body);
    a = get(&c, "media", "Range: bytes=-10\r\n");
    CHECK(a.status == 206 && a.len == 10 && memcmp(a.body, g_big + BIG - 10, 10) == 0);
    free(a.body);
    static const char *const wrong[] = {"Range: bytes=3670016-\r\n", "Range: bytes=5-2\r\n",
                                        "Range: bytes=0-1,4-5\r\n", "Range: bytes=-0\r\n",
                                        "Range: chars=0-1\r\n", "Range: bytes=abc\r\n",
                                        "Range: bytes=99999999999999999999-\r\n"};
    for (size_t i = 0; i < sizeof(wrong) / sizeof(wrong[0]); ++i) CHECK(status_of(&c, "media", wrong[i]) == 416);

    /* Tokens and addresses. */
    char path[256];
    snprintf(path, sizeof(path), "/c/%s/media", c.token);
    uint16_t port = gd_cast_http_port(c.http);
    a = ask_from("127.0.0.5", port, "GET", path, NULL, NULL);
    CHECK(a.status == 403);
    free(a.body);
    char bad[256];
    snprintf(bad, sizeof(bad), "%s", path);
    bad[3] = bad[3] == '0' ? '1' : '0';
    a = ask_from("127.0.0.1", port, "GET", bad, NULL, NULL);
    CHECK(a.status == 403);
    free(a.body);
    a = ask_from("127.0.0.1", port, "GET", "/c/abc/media", NULL, NULL);
    CHECK(a.status == 403);
    free(a.body);
    a = ask_from("127.0.0.1", port, "GET", "/media", NULL, NULL);
    CHECK(a.status == 404);
    free(a.body);

    /* The other paths. */
    a = get(&c, "", NULL);
    CHECK(a.status == 200 && strstr(a.head, "text/html"));
    free(a.body);
    a = get(&c, "cast.js", NULL);
    CHECK(a.status == 200 && a.len == 7);
    free(a.body);
    CHECK(status_of(&c, "other.js", NULL) == 404 && status_of(&c, "r/1", NULL) == 404);
    a = get(&c, "clock", NULL);
    CHECK(a.status == 200 && strcmp((char *)a.body, "{\"pos\":1}") == 0);
    free(a.body);

    char origin[128], sp[256];
    snprintf(sp, sizeof(sp), "/c/%s/state", c.token);
    snprintf(origin, sizeof(origin), "Origin: http://h:%u\r\n", port);
    a = ask_from("127.0.0.1", port, "POST", sp, origin, "{\"at\":\"playing\"}");
    CHECK(a.status == 204 && strcmp(g_state, "{\"at\":\"playing\"}") == 0);
    free(a.body);
    a = ask_from("127.0.0.1", port, "POST", sp, "Origin: http://evil.example\r\n", "{}");
    CHECK(a.status == 403);
    free(a.body);
    a = ask_from("127.0.0.1", port, "POST", sp, NULL, "{}");
    CHECK(a.status == 403);
    free(a.body);
    /* too long a body */
    int fd = dial_from("127.0.0.1", port);
    char req[512], got[64] = "";
    int n = snprintf(req, sizeof(req), "POST %s HTTP/1.1\r\nHost: h:%u\r\n%sContent-Length: 100000\r\n\r\n", sp,
                     port, origin);
    CHECK(send(fd, req, (size_t)n, MSG_NOSIGNAL) == n && recv(fd, got, sizeof(got) - 1, 0) > 0);
    CHECK(strncmp(got, "HTTP/1.1 413", 12) == 0);
    close(fd);

    /* A removed receiver is out. */
    gd_cast_http_remove(c.http, 0);
    CHECK(status_of(&c, "media", NULL) == 403);
    end(&c);
}

/* Four requests at once per receiver: stalled posts hold theirs. */
static void test_busy(void) {
    cast_t c = start(url(g_public, "/big.mp4"));
    uint16_t port = gd_cast_http_port(c.http);
    char req[512];
    int held[4];
    int n = snprintf(req, sizeof(req), "POST /c/%s/state HTTP/1.1\r\nHost: h:%u\r\nOrigin: http://h:%u\r\nContent-Length: 10\r\n\r\n",
                     c.token, port, port);
    for (int i = 0; i < 4; ++i) {
        held[i] = dial_from("127.0.0.1", port);
        CHECK(send(held[i], req, (size_t)n, MSG_NOSIGNAL) == n);
    }
    usleep(200000);
    CHECK(status_of(&c, "clock", NULL) == 503);
    for (int i = 0; i < 4; ++i) close(held[i]);
    usleep(200000);
    CHECK(status_of(&c, "clock", NULL) == 200);
    end(&c);
}

static void test_no_ranges(void) {
    cast_t c = start(url(g_public, "/plain.webm"));
    CHECK(gd_cast_source_spooled(c.source));
    answer_t a = get(&c, "media", NULL);
    CHECK(a.status == 200 && a.len == 200000 && memcmp(a.body, g_big, a.len) == 0);
    CHECK(strstr(a.head, "Content-Type: video/webm"));
    free(a.body);
    a = get(&c, "media", "Range: bytes=100-199\r\n");
    CHECK(a.status == 206 && a.len == 100 && memcmp(a.body, g_big + 100, 100) == 0);
    free(a.body);
    CHECK(status_of(&c, "media", "Range: bytes=200000-\r\n") == 416);
    end(&c);
}

static void test_broken(void) {
    cast_t c = start(url(g_public, "/broken.mp4"));
    answer_t a = get(&c, "media", NULL);
    CHECK(a.status == 200 && a.len == GD_CAST_BLOCK); /* cut off */
    free(a.body);
    for (int i = 0; i < 3; ++i) status_of(&c, "media", "Range: bytes=2097152-\r\n");
    CHECK(gd_cast_http_reason(c.http) && strcmp(gd_cast_http_reason(c.http), "connection") == 0);
    int hits = atomic_load(&g_broken_hits);
    CHECK(hits == 4);
    CHECK(status_of(&c, "media", NULL) == 503);
    CHECK(atomic_load(&g_broken_hits) == hits);
    end(&c);
}

static void refused(const char *what) {
    gd_cast_cache_t *cache = gd_cast_cache_new(4);
    const char *reason = NULL;
    char err[200] = "";
    gd_cast_source_t *s = open_what(cache, what, &reason, err);
    if (s) fprintf(stderr, "opened: %s\n", what);
    CHECK(!s && reason && err[0]);
    gd_cast_cache_free(cache);
}

static void test_addresses(void) {
    static const struct {
        const char *ip;
        int cls;
    } table[] = {
        {"127.0.0.1", 2}, {"127.9.9.9", 2}, {"0.0.0.0", 2}, {"169.254.169.254", 2}, {"224.0.0.1", 2},
        {"255.255.255.255", 2}, {"::1", 2}, {"::", 2}, {"fe80::1", 2}, {"ff02::1", 2}, {"::ffff:127.0.0.1", 2},
        {"::ffff:169.254.1.1", 2}, {"64:ff9b::7f00:1", 2}, {"2002:7f00:1::", 2}, {"::7f00:1", 2},
        {"10.0.0.1", 1}, {"172.16.0.1", 1}, {"172.31.255.255", 1}, {"192.168.1.1", 1}, {"100.64.0.1", 1},
        {"100.127.0.1", 1}, {"198.18.0.1", 1}, {"fc00::1", 1}, {"fd12::1", 1}, {"fec0::1", 1},
        {"::ffff:192.168.1.1", 1}, {"64:ff9b:1::1", 2}, {"8.8.8.8", 0}, {"172.32.0.1", 0}, {"100.128.0.1", 0},
        {"2606:4700:4700::1111", 0},
    };
    for (size_t i = 0; i < sizeof(table) / sizeof(table[0]); ++i) {
        if (gd_cast_test_class(table[i].ip) != table[i].cls) fprintf(stderr, "class of %s\n", table[i].ip);
        CHECK(gd_cast_test_class(table[i].ip) == table[i].cls);
    }

    int home = atomic_load(&g_home_hits), secret = atomic_load(&g_private_hits);
    char u[128];
    snprintf(u, sizeof(u), "http://127.0.0.1:%u/big.mp4", g_public_port);
    refused(u); /* loopback, even as the owner's own link */
    refused(url(g_public, "/to-loopback"));
    refused(url(g_private, "/to-loopback"));
    refused(url(g_public, "/to-home")); /* never through a public one */
    refused(url(g_public, "/to-file"));
    refused(url(g_public, "/to-credentials"));
    refused(url(g_public, "/loop"));
    CHECK(atomic_load(&g_redirect_hops) == GD_CAST_REDIRECTS + 1);
    refused("ftp://127.0.0.2/x");
    refused("file:///etc/passwd");
    snprintf(u, sizeof(u), "http://user:pw@127.0.0.2:%u/big.mp4", g_public_port);
    refused(u);
    snprintf(u, sizeof(u), "http://127.0.0%%2E3:%u/secret", g_private_port);
    refused(u);
    CHECK(atomic_load(&g_private_hits) == secret && atomic_load(&g_home_hits) == home + 1);

    /* The owner's own link to a host at home works, its redirects at home too. */
    cast_t c = start(url(g_private, "/secret"));
    end(&c);
    c = start(url(g_private, "/to-home"));
    end(&c);
}

static void test_playlist(void) {
    cast_t c = start(url(g_public, "/dir/list.m3u8"));
    int secret = atomic_load(&g_private_hits);
    answer_t a = get(&c, "media", NULL);
    char expect[2048];
    char *t = c.token;
    snprintf(expect, sizeof(expect),
             "#EXTM3U\n#EXT-X-KEY:METHOD=AES-128,URI=\"/c/%s/r/1\"\n#EXTINF:4,\n/c/%s/r/2\n#EXTINF:4,\n/c/%s/r/3\n"
             "#EXTINF:4,\n/c/%s/r/2\n#EXTINF:4,\n/c/%s/r/4\n#EXTINF:4,\n/c/%s/r/0\n",
             t, t, t, t, t, t);
    CHECK(a.status == 200 && strstr(a.head, "application/vnd.apple.mpegurl"));
    if (strcmp((char *)a.body, expect)) fprintf(stderr, "%s\n%s\n", a.body, expect);
    CHECK(strcmp((char *)a.body, expect) == 0);
    free(a.body);

    a = get(&c, "r/1", NULL);
    CHECK(a.status == 200 && a.len == 16 && memcmp(a.body, "0123456789abcdef", 16) == 0);
    free(a.body);
    int before = atomic_load(&g_seg_hits);
    for (int i = 0; i < 3; ++i) {
        a = get(&c, "r/2", NULL);
        CHECK(a.status == 200 && a.len == 13 && memcmp(a.body, "segment-bytes", 13) == 0);
        free(a.body);
    }
    CHECK(atomic_load(&g_seg_hits) == before + 1);
    CHECK(status_of(&c, "r/4", NULL) == 503); /* a public playlist may not reach home */
    CHECK(atomic_load(&g_private_hits) == secret);
    CHECK(status_of(&c, "r/0", NULL) == 404 && status_of(&c, "r/999", NULL) == 404);
    CHECK(status_of(&c, "r/x", NULL) == 404 && status_of(&c, "r/", NULL) == 404);
    CHECK(status_of(&c, "r/2/..", NULL) == 404 && status_of(&c, "r/http://127.0.0.3/", NULL) == 404);
    end(&c);

    c = start(url(g_public, "/home.m3u8"));
    free(get(&c, "media", NULL).body);
    for (int i = 0; i < 3; ++i) CHECK(status_of(&c, "r/1", NULL) == 503);
    CHECK(atomic_load(&g_private_hits) == secret);
    CHECK(gd_cast_http_reason(c.http) && strcmp(gd_cast_http_reason(c.http), "connection") == 0);
    end(&c);

    /* A playlist at home may name a host at home. */
    c = start(url(g_private, "/home.m3u8"));
    free(get(&c, "media", NULL).body);
    CHECK(status_of(&c, "r/1", NULL) == 200);
    end(&c);

    c = start(url(g_public, "/drm.m3u8"));
    CHECK(status_of(&c, "media", NULL) == 403);
    CHECK(gd_cast_http_reason(c.http) && strcmp(gd_cast_http_reason(c.http), "drm") == 0);
    end(&c);
    CHECK(gd_cast_hls_drm("#EXTM3U\n#EXT-X-KEY:METHOD=SAMPLE-AES-CTR,KEYFORMAT=\"urn:uuid:EDEF8BA9-79D6-4ACE-A3C8-27DCD51D21ED\"\n"));
    CHECK(!gd_cast_hls_drm("#EXTM3U\n#EXT-X-KEY:METHOD=AES-128,URI=\"k\"\n"));
}

static void test_table_limit(void) {
    gd_cast_cache_t *cache = gd_cast_cache_new(2);
    gd_cast_hls_t *h = gd_cast_hls_new(cache);
    char *list = malloc(200000);
    size_t n = 0, len = 0;
    CHECK(h && list);
    for (int i = 0; i < GD_CAST_HLS_ENTRIES + 10; ++i) n += (size_t)sprintf(list + n, "s%d.ts\n", i);
    char *out = gd_cast_hls_rewrite(h, list, "http://127.0.0.2:1/a/b.m3u8", false, "r/", &len);
    CHECK(out && strstr(out, "r/4106\n"));
    bool known = true;
    atomic_bool stop = true;
    CHECK(!gd_cast_hls_part(h, 1, &stop, &known) && !known); /* the oldest left */
    free(out);
    free(list);
    gd_cast_hls_free(h);
    gd_cast_cache_free(cache);
    char to[256];
    CHECK(gd_cast_url_resolve("http://a.b/c/d?e=/f", "g", to, sizeof(to)) && !strcmp(to, "http://a.b/c/g"));
    CHECK(gd_cast_url_resolve("http://a.b", "g", to, sizeof(to)) && !strcmp(to, "http://a.b/g"));
    CHECK(gd_cast_url_resolve("https://a.b/c/d", "//x.y/z", to, sizeof(to)) && !strcmp(to, "https://x.y/z"));
    CHECK(gd_cast_url_resolve("http://a.b/c/d", "?q", to, sizeof(to)) && !strcmp(to, "http://a.b/c/d?q"));
    CHECK(!gd_cast_url_resolve("http://a.b/", "data:x", to, sizeof(to)));
}

static void test_cache_eviction(void) {
    gd_cast_cache_t *cache = gd_cast_cache_new(2);
    const char *reason = NULL;
    char err[200];
    for (int i = 0; i < 4; ++i) atomic_store(&g_block[i], 0);
    gd_cast_source_t *s = open_what(cache, url(g_public, "/big.mp4"), &reason, err);
    CHECK(s);
    unsigned char b[16];
    static const int order[] = {0, 1, 0, 2, 0, 1};
    for (size_t i = 0; i < sizeof(order) / sizeof(order[0]); ++i) {
        uint64_t at = (uint64_t)order[i] * GD_CAST_BLOCK;
        CHECK(gd_cast_cache_read(cache, s, at, b, sizeof(b), NULL) == 16 && !memcmp(b, g_big + at, 16));
    }
    /* Block 0 stayed as the one in use; block 1 left for block 2 and was read again. */
    CHECK(atomic_load(&g_block[0]) == 1 && atomic_load(&g_block[1]) == 2 && atomic_load(&g_block[2]) == 1);
    CHECK(gd_cast_cache_read(cache, s, BIG, b, sizeof(b), NULL) == 0);
    gd_cast_source_unref(s);
    gd_cast_cache_free(cache);
}

static void write_file(const char *path, const char *body, mode_t mode) {
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, mode);
    CHECK(fd >= 0 && write(fd, body, strlen(body)) == (ssize_t)strlen(body));
    close(fd);
}

static void test_files_and_pages(void) {
    char dir[] = "/tmp/test-cast-XXXXXX";
    CHECK(mkdtemp(dir));
    char file[128], link_[128], list[128], fifo[128], tool[128], args[128], script[1024];
    snprintf(file, sizeof(file), "%s/a b.mp3", dir);
    snprintf(link_, sizeof(link_), "%s/link.mp3", dir);
    snprintf(list, sizeof(list), "%s/l.m3u8", dir);
    snprintf(fifo, sizeof(fifo), "%s/fifo", dir);
    snprintf(tool, sizeof(tool), "%s/yt-dlp", dir);
    snprintf(args, sizeof(args), "%s/args", dir);
    write_file(file, "0123456789", 0600);
    write_file(list, "#EXTM3U\n", 0600);
    CHECK(symlink(file, link_) == 0 && mkfifo(fifo, 0600) == 0);
    refused(link_);
    refused(list);
    refused(fifo);
    refused(dir);
    refused("/nonexistent");

    cast_t c = start(file);
    answer_t a = get(&c, "media", "Range: bytes=2-4\r\n");
    CHECK(a.status == 206 && a.len == 3 && !memcmp(a.body, "234", 3) && strstr(a.head, "audio/mpeg"));
    free(a.body);
    end(&c);

    c = start(url(g_public, "/evil.html")); /* a type outside the table */
    a = get(&c, "media", NULL);
    CHECK(a.status == 200 && strstr(a.head, "application/octet-stream") && !strstr(a.head, "svg"));
    free(a.body);
    end(&c);

    /* Web pages: without yt-dlp, then with a stand-in for it. */
    char *old = strdup(getenv("PATH"));
    CHECK(old && setenv("PATH", dir, 1) == 0);
    gd_cast_cache_t *cache = gd_cast_cache_new(4);
    const char *reason = NULL;
    char err[200] = "";
    CHECK(!open_what(cache, url(g_public, "/page"), &reason, err));
    CHECK(!strcmp(reason, "unavailable") && !strcmp(err, GD_CAST_NOT_INSTALLED));
    snprintf(script, sizeof(script), "#!/bin/sh\necho \"$@\" > %s\necho %s/big.mp4\n", args, g_public);
    write_file(tool, script, 0700);
    gd_cast_source_t *s = open_what(cache, url(g_public, "/page"), &reason, err);
    CHECK(s && gd_cast_source_size(s) == BIG);
    gd_cast_source_unref(s);
    char got[512] = "", want[512];
    FILE *f = fopen(args, "r");
    CHECK(f && fgets(got, sizeof(got), f));
    fclose(f);
    snprintf(want, sizeof(want), "--no-playlist --no-warnings -f b[ext=mp4]/b -g -- %s/page\n", g_public);
    CHECK(!strcmp(got, want));
    /* What it names is checked like the page's own redirect. */
    int secret = atomic_load(&g_private_hits);
    snprintf(script, sizeof(script), "#!/bin/sh\necho %s/secret\n", g_private);
    write_file(tool, script, 0700);
    CHECK(!open_what(cache, url(g_public, "/page"), &reason, err) && atomic_load(&g_private_hits) == secret);
    snprintf(script, sizeof(script), "#!/bin/sh\necho http://127.0.0.1:%u/secret\n", g_public_port);
    write_file(tool, script, 0700);
    CHECK(!open_what(cache, url(g_public, "/page"), &reason, err) && atomic_load(&g_private_hits) == secret);
    setenv("PATH", old, 1);
    free(old);
    gd_cast_cache_free(cache);
    unlink(file), unlink(link_), unlink(list), unlink(fifo), unlink(tool), unlink(args), rmdir(dir);
}

int main(void) {
    alarm(120);
    gd_cast_test_address("127.0.0.2", GD_CAST_ADDR_PUBLIC);
    gd_cast_test_address("127.0.0.3", GD_CAST_ADDR_PRIVATE);
    upstream_start();

    test_addresses();
    test_readers_and_ranges();
    test_busy();
    test_no_ranges();
    test_broken();
    test_playlist();
    test_table_limit();
    test_cache_eviction();
    test_files_and_pages();

    upstream_stop();
    puts("test_cast_relay: ok");
    return 0;
}
