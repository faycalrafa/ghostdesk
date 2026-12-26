#include "host/tr_host_route.h"

#include <arpa/inet.h>
#include <stdio.h>
#include <string.h>

#define CHECK(cond)                                                             \
    do {                                                                        \
        if (!(cond)) {                                                          \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);     \
            return 1;                                                           \
        }                                                                       \
    } while (0)

static gd_route_t route(const char *ip, const char *mask, int prio) {
    gd_route_t r = { .prio = prio };
    struct in_addr in;
    snprintf(r.ip, sizeof(r.ip), "%s", ip);
    r.mask = inet_pton(AF_INET, mask, &in) == 1 ? in.s_addr : 0;
    return r;
}

int main(void) {
    const gd_route_t l[] = {
        route("172.17.0.1", "255.255.0.0", 3),
        route("100.101.102.103", "255.255.255.255", 0),
        route("192.168.0.174", "255.255.255.0", 2),
    };
    const char *ts = "100.101.102.103";
    char out[8][64];
    char ip[16];
    bool lan = false;

    size_t n = gd_route_pick("192.168.0.165", ts, "", l, 3, out, &lan);
    CHECK(n == 2 && lan && strcmp(out[0], "192.168.0.174") == 0 && strcmp(out[1], ts) == 0);

    n = gd_route_pick("100.96.202.23", ts, "192.168.0.165:38881", l, 3, out, &lan);
    CHECK(n == 2 && lan && strcmp(out[0], "192.168.0.174") == 0 && strcmp(out[1], ts) == 0);

    n = gd_route_pick("100.96.202.23", ts, "203.0.113.5:41641", l, 3, out, &lan);
    CHECK(n == 1 && !lan && strcmp(out[0], ts) == 0);

    n = gd_route_pick("100.96.202.23", ts, "", l, 3, out, &lan);
    CHECK(n == 1 && !lan && strcmp(out[0], ts) == 0);

    CHECK(!gd_route_lan_of("172.17.0.2", l, 3, ip));
    CHECK(!gd_route_lan_of("[fd7a::1]:41641", l, 3, ip));
    CHECK(!gd_route_lan_of("192.168.0.165:", l, 3, ip));
    CHECK(!gd_route_lan_of("192.168.0.165x", l, 3, ip));

    /* Without Tailscale an unknown caller gets every real address, bridges stay out. */
    n = gd_route_pick("203.0.113.5", "", "", l, 3, out, &lan);
    CHECK(n == 2 && !lan && strcmp(out[0], ts) == 0 && strcmp(out[1], "192.168.0.174") == 0);

    n = gd_route_pick("203.0.113.5", "", "", l, 1, out, &lan);
    CHECK(n == 1 && strcmp(out[0], "172.17.0.1") == 0);
    n = gd_route_pick("203.0.113.5", "", "", l, 0, out, &lan);
    CHECK(n == 1 && !lan && strcmp(out[0], "127.0.0.1") == 0);

    puts("test_host_route: ok");
    return 0;
}
