#include "test_cast_upstream.h"

#include "tailhttp/tailhttp.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

/* ---- the server the cast reads from ------------------------------------------------------ */

unsigned char g_big[BIG];
atomic_int g_block[4], g_private_hits, g_home_hits, g_broken_hits, g_seg_hits, g_redirect_hops;
char g_public[64], g_private[64];
uint16_t g_public_port, g_private_port;
static tailhttp_server_t *g_servers[2];

static void reply(tailhttp_conn_t *c, int status, const char *type, const void *body, size_t len,
                  const char *extra) {
    tailhttp_send_bytes(c, status, type, body, len, extra);
}

static void text(tailhttp_conn_t *c, const char *type, const char *body) {
    reply(c, 200, type, body, strlen(body), NULL);
}

static void redirect(tailhttp_conn_t *c, const char *to) {
    char h[512];
    snprintf(h, sizeof(h), "Location: %s\r\n", to);
    reply(c, 302, "text/plain", "moved", 5, h);
}

static void ranged(tailhttp_conn_t *c, const tailhttp_req_t *r, const unsigned char *data, size_t size,
                   const char *type, atomic_int *blocks) {
    const char *range = tailhttp_header(r, "Range");
    unsigned long long a = 0, b = size - 1;
    if (!range) {
        reply(c, 200, type, data, size, NULL);
        return;
    }
    CHECK(sscanf(range, "bytes=%llu-%llu", &a, &b) == 2);
    if (b >= size) b = size - 1;
    if (blocks) atomic_fetch_add(&blocks[a / GD_CAST_BLOCK], 1);
    char h[128];
    snprintf(h, sizeof(h), "Content-Range: bytes %llu-%llu/%zu\r\n", a, b, size);
    usleep(30000); /* so that readers meet */
    reply(c, 206, type, data + a, (size_t)(b - a + 1), h);
}

static void serve(tailhttp_conn_t *c, const tailhttp_req_t *r, void *user) {
    bool home = user != NULL;
    const char *p = r->path;
    char out[4096];
    if (home) atomic_fetch_add(&g_home_hits, 1);
    if (strcmp(p, "/big.mp4") == 0) {
        ranged(c, r, g_big, BIG, "video/mp4", g_block);
    } else if (strcmp(p, "/plain.webm") == 0) { /* knows no ranges */
        reply(c, 200, "video/webm", g_big, 200000, NULL);
    } else if (strcmp(p, "/broken.mp4") == 0) { /* one block, then nothing */
        if (atomic_fetch_add(&g_broken_hits, 1) == 0) ranged(c, r, g_big, BIG, "video/mp4", NULL);
        else reply(c, 500, "text/plain", "no", 2, NULL);
    } else if (strcmp(p, "/secret") == 0) {
        atomic_fetch_add(&g_private_hits, 1);
        text(c, "video/mp4", "secret");
    } else if (strcmp(p, "/to-loopback") == 0) {
        snprintf(out, sizeof(out), "http://127.0.0.1:%u/secret", home ? g_private_port : g_public_port);
        redirect(c, out);
    } else if (strcmp(p, "/to-home") == 0) {
        snprintf(out, sizeof(out), "%s/secret", g_private);
        redirect(c, out);
    } else if (strcmp(p, "/to-file") == 0) {
        redirect(c, "file:///etc/passwd");
    } else if (strcmp(p, "/to-credentials") == 0) {
        snprintf(out, sizeof(out), "http://a:b@127.0.0.2:%u/big.mp4", g_public_port);
        redirect(c, out);
    } else if (strcmp(p, "/loop") == 0) {
        atomic_fetch_add(&g_redirect_hops, 1);
        redirect(c, "/loop");
    } else if (strcmp(p, "/moved.mp4") == 0) {
        redirect(c, "big.mp4");
    } else if (strcmp(p, "/page") == 0) {
        text(c, "text/html; charset=utf-8", "<html>a page</html>");
    } else if (strcmp(p, "/evil.html") == 0) {
        text(c, "image/svg+xml", "<svg onload=alert(1)>");
    } else if (strcmp(p, "/dir/list.m3u8") == 0) {
        snprintf(out, sizeof(out),
                 "#EXTM3U\r\n#EXT-X-KEY:METHOD=AES-128,URI=\"key.bin\"\r\n#EXTINF:4,\r\nseg1.ts\r\n"
                 "#EXTINF:4,\r\n/dir/seg2.ts\r\n#EXTINF:4,\r\n%s/dir/seg1.ts\r\n"
                 "#EXTINF:4,\r\n%s/secret\r\n#EXTINF:4,\r\nfile:///etc/passwd\r\n"
                 "#EXT-X-DATERANGE:ID=\"x\",X-ASSET-URI=\"%s/secret\"\r\n",
                 g_public, g_private, g_private);
        text(c, "application/x-mpegurl", out);
    } else if (strcmp(p, "/drm.m3u8") == 0) {
        text(c, "application/vnd.apple.mpegurl",
             "#EXTM3U\n#EXT-X-KEY:METHOD=SAMPLE-AES,URI=\"skd://k\"\n#EXTINF:4,\nseg1.ts\n");
    } else if (strcmp(p, "/home.m3u8") == 0) {
        snprintf(out, sizeof(out), "#EXTM3U\n#EXTINF:4,\n%s/secret\n", g_private);
        text(c, "application/vnd.apple.mpegurl", out);
    } else if (strcmp(p, "/dir/seg1.ts") == 0 || strcmp(p, "/dir/seg2.ts") == 0) {
        atomic_fetch_add(&g_seg_hits, 1);
        ranged(c, r, (const unsigned char *)"segment-bytes", 13, "video/mp2t", NULL);
    } else if (strcmp(p, "/dir/key.bin") == 0) {
        reply(c, 200, "application/octet-stream", "0123456789abcdef", 16, NULL);
    }
}

static tailhttp_server_t *server(const char *addr, void *user, char *base, uint16_t *port) {
    tailhttp_config_t cfg = {.bind_addr = addr, .on_request = serve, .userdata = user};
    tailhttp_server_t *s = tailhttp_create(&cfg);
    CHECK(s && tailhttp_start(s) == 0);
    *port = tailhttp_port(s);
    snprintf(base, 64, "http://%s:%u", addr, *port);
    return s;
}

void upstream_start(void) {
    static int home;
    for (size_t i = 0; i < BIG; ++i) g_big[i] = (unsigned char)(i * 7 + (i >> 11));
    g_servers[0] = server("127.0.0.2", NULL, g_public, &g_public_port);
    g_servers[1] = server("127.0.0.3", &home, g_private, &g_private_port);
}

void upstream_stop(void) {
    tailhttp_destroy(g_servers[0]);
    tailhttp_destroy(g_servers[1]);
}

int dial_from(const char *from, uint16_t port) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in a = {.sin_family = AF_INET};
    inet_pton(AF_INET, from, &a.sin_addr);
    CHECK(fd >= 0 && bind(fd, (struct sockaddr *)&a, sizeof(a)) == 0);
    inet_pton(AF_INET, "127.0.0.1", &a.sin_addr);
    a.sin_port = htons(port);
    CHECK(connect(fd, (struct sockaddr *)&a, sizeof(a)) == 0);
    return fd;
}

answer_t ask_from(const char *from, uint16_t port, const char *method, const char *path,
                         const char *extra, const char *body) {
    int fd = dial_from(from, port);
    char req[1024];
    int n = snprintf(req, sizeof(req), "%s %s HTTP/1.1\r\nHost: h:%u\r\nConnection: close\r\n%sContent-Length: %zu\r\n\r\n%s",
                     method, path, port, extra ? extra : "", body ? strlen(body) : 0, body ? body : "");
    CHECK(send(fd, req, (size_t)n, MSG_NOSIGNAL) == n);
    size_t cap = BIG + 8192, len = 0;
    unsigned char *all = malloc(cap + 1);
    CHECK(all);
    ssize_t r;
    while (len < cap && (r = recv(fd, all + len, cap - len, 0)) > 0) len += (size_t)r;
    close(fd);
    all[len] = 0;
    answer_t a = {0};
    char *end = strstr((char *)all, "\r\n\r\n");
    if (end) {
        size_t h = (size_t)(end - (char *)all) + 4;
        snprintf(a.head, sizeof(a.head), "%.*s", (int)h, (char *)all);
        sscanf(a.head, "HTTP/1.1 %d", &a.status);
        a.len = len - h;
        a.body = malloc(a.len + 1);
        CHECK(a.body);
        memcpy(a.body, all + h, a.len);
        a.body[a.len] = 0;
    }
    free(all);
    return a;
}
