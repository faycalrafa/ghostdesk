#include "tr_nearby_beacon.h"

#include "tr_json.h"
#include "tr_nearby_identity.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#ifdef TR_NEARBY_TEST_HOOKS
static uint16_t g_port = TR_NEARBY_BEACON_PORT;

void tr_nearby_test_beacon_port(uint16_t port) { g_port = port; }
#else
static const uint16_t g_port = TR_NEARBY_BEACON_PORT;
#endif

static struct sockaddr_in group(void) {
    struct sockaddr_in sa = {.sin_family = AF_INET, .sin_port = htons(g_port)};
    inet_pton(AF_INET, TR_NEARBY_BEACON_GROUP, &sa.sin_addr);
    return sa;
}

int tr_nearby_beacon_open(uint32_t addr) {
    int fd = socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0) return -1;
    int one = 1, zero = 0;
    (void)setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    (void)setsockopt(fd, SOL_SOCKET, SO_REUSEPORT, &one, sizeof(one));
    /* Else a socket also hears what arrives on the interfaces of the others. */
    (void)setsockopt(fd, IPPROTO_IP, IP_MULTICAST_ALL, &zero, sizeof(zero));
    (void)setsockopt(fd, IPPROTO_IP, IP_MULTICAST_TTL, &one, sizeof(one));
    (void)setsockopt(fd, IPPROTO_IP, IP_MULTICAST_LOOP, &one, sizeof(one));
    struct sockaddr_in sa = group(); /* nothing sent to us alone is read */
    struct ip_mreq join = {.imr_multiaddr = sa.sin_addr, .imr_interface = {.s_addr = addr}};
    if (bind(fd, (const struct sockaddr *)&sa, sizeof(sa)) != 0 ||
        setsockopt(fd, IPPROTO_IP, IP_ADD_MEMBERSHIP, &join, sizeof(join)) != 0 ||
        setsockopt(fd, IPPROTO_IP, IP_MULTICAST_IF, &join.imr_interface, sizeof(join.imr_interface)) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

void tr_nearby_beacon_close(int fd) {
    if (fd >= 0) close(fd);
}

void tr_nearby_beacon_send(int fd, const char *id, uint16_t port) {
    char json[128];
    int len = snprintf(json, sizeof(json), "{\"v\":1,\"t\":\"here\",\"id\":\"%s\",\"port\":%u}", id, port);
    struct sockaddr_in to = group();
    if (fd >= 0 && len > 0 && len < (int)sizeof(json)) {
        (void)sendto(fd, json, (size_t)len, 0, (const struct sockaddr *)&to, sizeof(to));
    }
}

bool tr_nearby_beacon_parse(const char *json, size_t len, char id[33], uint16_t *port) {
    char code[TR_NEARBY_CODE_LEN + 1];
    if (!json || len == 0 || len > TR_NEARBY_BEACON_MAX) return false;
    tr_jv_t *root = tr_json_parse(json, len);
    const char *who = tr_jv_str(tr_jv_get(root, "id"), "");
    int64_t at = tr_jv_i64(tr_jv_get(root, "port"), 0);
    bool ok = tr_jv_i64(tr_jv_get(root, "v"), 0) == 1 && strcmp(tr_jv_str(tr_jv_get(root, "t"), ""), "here") == 0 &&
              tr_nearby_code(who, code) && at >= 1 && at <= 65535;
    if (ok) {
        snprintf(id, 33, "%s", who);
        *port = (uint16_t)at;
    }
    tr_json_free(root);
    return ok;
}

bool tr_nearby_beacon_read(int fd, char id[33], uint16_t *port, uint32_t *from) {
    char json[TR_NEARBY_BEACON_MAX + 1]; /* one more, to see what is too long */
    struct sockaddr_in sa = {0};
    socklen_t salen = sizeof(sa);
    ssize_t n = recvfrom(fd, json, sizeof(json), 0, (struct sockaddr *)&sa, &salen);
    if (n < 0) return false;
    *from = sa.sin_addr.s_addr;
    if (!tr_nearby_beacon_parse(json, (size_t)n, id, port)) *port = 0;
    return true;
}
