#include "mdns/tr_mdns_browse.h"
#include "mdns/tr_mdns.h"

#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#define MDNS_ADDR "224.0.0.251"
#define MDNS_PORT 5353
#define INSTANCES_MAX 32
#define ID_LEN (sizeof(((tr_mdns_found_t *)0)->id) - 1)

enum { TYPE_PTR = 12, TYPE_TXT = 16, TYPE_SRV = 33, CLASS_IN = 1 };

/* What one packet says about one instance, joined by its full name. */
typedef struct {
    char owner[256];
    tr_mdns_found_t found;
    bool has_srv, has_txt, version_ok;
} instance_t;

typedef struct {
    char owner[256];
    uint16_t type;
    uint32_t ttl;
    size_t data; /* offset of the record data, checked to lie inside the packet */
    size_t len;
} record_t;

static uint16_t rd_u16(const uint8_t *p) {
    return (uint16_t)((p[0] << 8) | p[1]);
}

/* Class other than IN gives type 0, which no caller handles. */
static bool read_record(const uint8_t *pkt, size_t len, size_t *off, record_t *r) {
    if (!tr_mdns_read_name(pkt, len, off, r->owner, sizeof(r->owner))) return false;
    if (len - *off < 10) return false;
    const uint8_t *p = pkt + *off;
    r->type = (rd_u16(p + 2) & 0x7FFFu) == CLASS_IN ? rd_u16(p) : 0;
    r->ttl = ((uint32_t)rd_u16(p + 4) << 16) | rd_u16(p + 6);
    r->len = rd_u16(p + 8);
    r->data = *off + 10;
    if (len - r->data < r->len) return false;
    *off = r->data + r->len;
    return true;
}

/* A name inside record data must end exactly where the data does. */
static bool read_data_name(const uint8_t *pkt, size_t len, const record_t *r, size_t skip,
                           char *out, size_t cap) {
    size_t off = r->data + skip;
    return r->len > skip && tr_mdns_read_name(pkt, len, &off, out, cap) &&
           off == r->data + r->len;
}

/* Finds or adds `owner`; NULL when it is not an instance of `service` or the
 * table is full. */
static instance_t *instance_for(instance_t *list, size_t *count, const char *owner,
                                const char *service) {
    size_t olen = strlen(owner), slen = strlen(service);
    if (olen < slen + 2 || owner[olen - slen - 1] != '.') return NULL;
    if (strcasecmp(owner + olen - slen, service) != 0) return NULL;
    for (size_t i = 0; i < *count; ++i) {
        if (strcmp(list[i].owner, owner) == 0) return &list[i];
    }
    if (*count == INSTANCES_MAX) return NULL;
    instance_t *in = &list[(*count)++];
    memset(in, 0, sizeof(*in));
    memcpy(in->owner, owner, olen + 1);
    memcpy(in->found.type, "desktop", 8);
    return in;
}

/* Copies exactly 32 hex digits in lowercase; `out` is empty on failure. */
static void copy_id(const char *src, char out[ID_LEN + 1]) {
    for (size_t i = 0; i < ID_LEN; ++i) {
        out[i] = (char)tolower((unsigned char)src[i]);
        if (!isxdigit((unsigned char)src[i])) {
            out[0] = '\0';
            return;
        }
    }
    out[ID_LEN] = '\0';
}

/* Leaves `out` empty unless `s` is 1 to 63 bytes of valid UTF-8. Control
 * characters become '_'. */
static void copy_name(const uint8_t *s, size_t len, char out[64]) {
    static const uint32_t lowest[] = {0, 0, 0x80, 0x800, 0x10000};
    char buf[64];
    size_t o = 0;
    if (len == 0 || len >= sizeof(buf)) return;
    for (size_t i = 0; i < len;) {
        size_t n = s[i] < 0x80 ? 1 : s[i] >= 0xF0 ? 4 : s[i] >= 0xE0 ? 3 : 2;
        if (n > len - i || (n > 1 && (s[i] < 0xC2 || s[i] > 0xF4))) return;
        uint32_t cp = n == 1 ? s[i] : s[i] & (0x7Fu >> n);
        for (size_t k = 1; k < n; ++k) {
            if ((s[i + k] & 0xC0u) != 0x80u) return;
            cp = (cp << 6) | (s[i + k] & 0x3Fu);
        }
        if (cp < lowest[n] || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) return;
        if (cp < 0x20 || (cp >= 0x7F && cp < 0xA0)) {
            buf[o++] = '_';
            i += n;
        } else {
            while (n--) buf[o++] = (char)s[i++];
        }
    }
    buf[o] = '\0';
    memcpy(out, buf, o + 1);
}

/* Finds the first entry for `key`, which ends in '=' (RFC 6763: later ones are
 * ignored). The caller has checked the entry lengths. */
static bool txt_value(const uint8_t *data, size_t len, const char *key,
                      const uint8_t **value, size_t *value_len) {
    size_t klen = strlen(key);
    for (size_t pos = 0; pos < len; pos += 1u + data[pos]) {
        if (data[pos] >= klen && strncasecmp((const char *)data + pos + 1, key, klen) == 0) {
            *value = data + pos + 1 + klen;
            *value_len = data[pos] - klen;
            return true;
        }
    }
    return false;
}

static bool read_txt(const uint8_t *data, size_t len, instance_t *in) {
    for (size_t pos = 0; pos < len; pos += 1u + data[pos]) {
        if (data[pos] >= len - pos) return false;
    }
    const uint8_t *v;
    size_t n;
    in->version_ok = txt_value(data, len, "v=", &v, &n) && n == 1 && v[0] == '1';
    if (txt_value(data, len, "id=", &v, &n) && n == ID_LEN) copy_id((const char *)v, in->found.id);
    if (txt_value(data, len, "name=", &v, &n)) copy_name(v, n, in->found.name);
    if (txt_value(data, len, "user=", &v, &n)) {
        copy_name(v, n, in->found.user);
        /* A name with characters that had to be replaced is no username. */
        if (strlen(in->found.user) != n || memcmp(in->found.user, v, n) != 0) in->found.user[0] = '\0';
    }
    if (txt_value(data, len, "type=", &v, &n) && n == 5 && memcmp(v, "phone", 5) == 0) {
        memcpy(in->found.type, "phone", 6);
    }
    if (txt_value(data, len, "form=", &v, &n) && n == 2 && memcmp(v, "tv", 2) == 0) {
        memcpy(in->found.form, "tv", 3);
    }
    return true;
}

static bool read_service_record(const uint8_t *pkt, size_t len, const char *service,
                                const record_t *r, instance_t *list, size_t *count) {
    const bool ptr = r->type == TYPE_PTR && strcasecmp(r->owner, service) == 0;
    const bool srv = r->type == TYPE_SRV;
    char target[256];
    if (!ptr && !srv && r->type != TYPE_TXT) return true;
    if ((ptr || srv) && !read_data_name(pkt, len, r, srv ? 6 : 0, target, sizeof(target))) {
        return false;
    }
    instance_t *in = instance_for(list, count, ptr ? target : r->owner, service);
    if (!in) return true;
    if (r->type == TYPE_TXT) {
        if (in->has_txt) return true;
        in->has_txt = true;
        return read_txt(pkt + r->data, r->len, in);
    }
    if (r->ttl == 0) in->found.gone = true;
    if (srv && !in->has_srv) {
        in->has_srv = true;
        in->found.port = rd_u16(pkt + r->data + 4);
    }
    return true;
}

/* A goodbye may hold only the PTR record. The instance name, "GhostDesk <id>",
 * then tells which device left; another device's responder may add " (2)". */
static bool usable(instance_t *in) {
    static const char prefix[] = "ghostdesk ";
    if (in->has_txt && (!in->version_ok || !in->found.id[0])) return false;
    if (in->has_srv && in->found.port == 0) return false;
    if (in->has_txt) return in->has_srv || in->found.gone;
    if (!in->found.gone || strncmp(in->owner, prefix, sizeof(prefix) - 1) != 0) return false;
    const char *id = in->owner + sizeof(prefix) - 1;
    copy_id(id, in->found.id);
    return in->found.id[0] && (id[ID_LEN] == '.' || id[ID_LEN] == ' ');
}

size_t tr_mdns_parse_response(const uint8_t *pkt, size_t len, const char *service,
                              const char *src_ip, tr_mdns_found_t *out, size_t cap) {
    if (!pkt || len < 12 || !service || !service[0] || !src_ip || !out) return 0;
    if ((rd_u16(pkt + 2) & 0xF800u) != 0x8000u) return 0; /* responses, opcode 0 */

    size_t off = 12;
    record_t r;
    for (uint32_t i = rd_u16(pkt + 4); i > 0; --i) {
        if (!tr_mdns_read_name(pkt, len, &off, r.owner, sizeof(r.owner)) || len - off < 4) return 0;
        off += 4;
    }

    const uint32_t total = (uint32_t)rd_u16(pkt + 6) + rd_u16(pkt + 8) + rd_u16(pkt + 10);
    instance_t list[INSTANCES_MAX];
    size_t count = 0;
    for (uint32_t i = 0; i < total; ++i) {
        if (!read_record(pkt, len, &off, &r) ||
            !read_service_record(pkt, len, service, &r, list, &count)) {
            return 0;
        }
    }

    size_t n = 0;
    for (size_t k = 0; k < count && n < cap; ++k) {
        tr_mdns_found_t *f = &list[k].found;
        if (!usable(&list[k])) continue;
        if (!f->name[0]) memcpy(f->name, f->id, sizeof(f->id));
        snprintf(f->ip, sizeof(f->ip), "%s", src_ip);
        out[n++] = *f;
    }
    return n;
}

struct tr_mdns_browse {
    char service[64];
    uint8_t query[96]; /* service + 18 bytes at most */
    void (*on_found)(void *, const tr_mdns_found_t *);
    void *user;
    size_t query_len;
    int sock_fd;
    int wake[2];
    pthread_t thread;
};

/* PTR question for `service`; 0 when it is not a valid name. `out` is zeroed. */
static size_t build_query(const char *service, uint8_t *out) {
    size_t pos = 12;
    out[5] = 1;
    for (const char *p = service;; ++p) {
        size_t n = strcspn(p, ".");
        if (n == 0 || n > 63) return 0;
        out[pos++] = (uint8_t)n;
        memcpy(out + pos, p, n);
        pos += n;
        if (!*(p += n)) break;
    }
    out[pos + 2] = TYPE_PTR; /* after the root label */
    out[pos + 4] = CLASS_IN;
    return pos + 5;
}

static int64_t now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void receive_one(tr_mdns_browse_t *b) {
    uint8_t rx[9000]; /* the largest mDNS packet */
    struct sockaddr_in src = {0};
    socklen_t srclen = sizeof(src);
    ssize_t n = recvfrom(b->sock_fd, rx, sizeof(rx), 0, (struct sockaddr *)&src, &srclen);
    /* mDNS answers always come from port 5353 (RFC 6762, section 6). */
    if (n <= 0 || src.sin_port != htons(MDNS_PORT)) return;
    char ip[INET_ADDRSTRLEN];
    inet_ntop(AF_INET, &src.sin_addr, ip, sizeof(ip));
    tr_mdns_found_t found[INSTANCES_MAX];
    size_t count = tr_mdns_parse_response(rx, (size_t)n, b->service, ip, found, INSTANCES_MAX);
    for (size_t i = 0; i < count; ++i) b->on_found(b->user, &found[i]);
}

static void *browse_main(void *arg) {
    tr_mdns_browse_t *b = arg;
    struct sockaddr_in dst = {.sin_family = AF_INET, .sin_port = htons(MDNS_PORT)};
    inet_pton(AF_INET, MDNS_ADDR, &dst.sin_addr);
    static const int first_gaps_ms[] = {1000, 2000};
    size_t sent = 0;
    int64_t next = now_ms();
    for (;;) {
        int64_t now = now_ms();
        if (now >= next) {
            (void)sendto(b->sock_fd, b->query, b->query_len, 0,
                         (const struct sockaddr *)&dst, sizeof(dst));
            next = now + (sent < 2 ? first_gaps_ms[sent++] : 20000);
        }
        struct pollfd fds[2] = {{.fd = b->sock_fd, .events = POLLIN},
                                {.fd = b->wake[0], .events = POLLIN}};
        int rc = poll(fds, 2, (int)(next - now));
        if (rc < 0 && errno != EINTR) break;
        if (rc <= 0) continue;
        if (fds[1].revents || (fds[0].revents & POLLNVAL)) break;
        /* Also on POLLERR: reading is what clears the error. */
        if (fds[0].revents) receive_one(b);
    }
    return NULL;
}

static void browse_free(tr_mdns_browse_t *b) {
    if (b->sock_fd >= 0) close(b->sock_fd);
    if (b->wake[0] >= 0) close(b->wake[0]);
    if (b->wake[1] >= 0) close(b->wake[1]);
    free(b);
}

tr_mdns_browse_t *tr_mdns_browse_start(const char *service, const char *if_ip,
                                       void (*on_found)(void *, const tr_mdns_found_t *),
                                       void *user) {
    if (!service || !on_found) return NULL;
    tr_mdns_browse_t *b = calloc(1, sizeof(*b));
    if (!b) return NULL;
    b->wake[0] = b->wake[1] = b->sock_fd = -1;
    b->on_found = on_found;
    b->user = user;
    int n = snprintf(b->service, sizeof(b->service), "%s", service);
    if (n >= (int)sizeof(b->service) || (b->query_len = build_query(service, b->query)) == 0 ||
        (b->sock_fd = tr_mdns_open_socket(if_ip)) < 0 ||
        pipe2(b->wake, O_NONBLOCK | O_CLOEXEC) != 0 ||
        pthread_create(&b->thread, NULL, browse_main, b) != 0) {
        browse_free(b);
        return NULL;
    }
    return b;
}

void tr_mdns_browse_stop(tr_mdns_browse_t *browse) {
    if (!browse) return;
    ssize_t ignored = write(browse->wake[1], "x", 1);
    (void)ignored;
    pthread_join(browse->thread, NULL);
    browse_free(browse);
}
