#include "nearby/tr_nearby_guard.h"

#undef NDEBUG
#include <arpa/inet.h>
#include <assert.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

/* A neighbour on Wi-Fi sends to our Tailscale address: it is known by the interface. Runs in
 * networks of its own, made by `unshare`; skipped where that is not allowed. */

#define OWN "100.101.1.2"
#define PORT 7445

/* This computer has `tailscale0` with OWN and `wifi`; the neighbour, reached through both, has
 * 100.70.0.9 and 100.70.0.8. */
static const char k_setup[] =
    "set -e; exec 2>/dev/null; ip link set lo up\n"
    "unshare -n sleep 60 & P=$!; trap 'kill $P' EXIT; sleep 0.5\n"
    "ip link add tailscale0 type veth peer name t2 netns $P\n"
    "ip link add wifi type veth peer name w2 netns $P\n"
    "ip addr add " OWN "/32 dev tailscale0; ip link set tailscale0 up; ip route add 100.70.0.9 dev tailscale0 src " OWN "\n"
    "ip addr add 192.168.1.2/24 dev wifi; ip link set wifi up; ip route add 100.70.0.8 dev wifi\n"
    "nsenter -t $P -n sh -ec 'ip link set lo up; ip link set t2 up; ip link set w2 up\n"
    "  ip addr add 100.70.0.9/32 dev t2; ip addr add 192.168.1.1/24 dev w2; ip addr add 100.70.0.8/32 dev w2\n"
    "  ip route add " OWN " dev t2 src 100.70.0.9\n"
    "  ip route add " OWN " via 192.168.1.2 dev w2 src 100.70.0.8 metric 9'\n"
    "echo ready > \"$1\"\n"
    "NEIGHBOUR=$P \"$0\" inside >&3 2>&3\n";

static int call(const char *from, const char *device) {
    int fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_addr.s_addr = inet_addr(from)};
    struct sockaddr_in to = {.sin_family = AF_INET, .sin_port = htons(PORT), .sin_addr.s_addr = inet_addr(OWN)};
    assert(fd >= 0 && setsockopt(fd, SOL_SOCKET, SO_BINDTODEVICE, device, (socklen_t)strlen(device)) == 0);
    assert(bind(fd, (const struct sockaddr *)&a, sizeof(a)) == 0);
    return connect(fd, (const struct sockaddr *)&to, sizeof(to));
}

/* Did a call by the neighbour from `ip` through its `device` arrive where OWN is? */
static bool arrives(int listener, const char *ip, const char *device) {
    char command[256];
    snprintf(command, sizeof(command), "nsenter -t $NEIGHBOUR -n /proc/%d/exe call %s %s", (int)getpid(), ip, device);
    assert(system(command) == 0);
    struct sockaddr_in peer, here;
    socklen_t len = sizeof(peer), here_len = sizeof(here);
    struct pollfd p = {.fd = listener, .events = POLLIN};
    assert(poll(&p, 1, 5000) == 1);
    int fd = accept(listener, (struct sockaddr *)&peer, &len);
    assert(fd >= 0 && getsockname(fd, (struct sockaddr *)&here, &here_len) == 0);
    /* The addresses look the same in both cases. */
    assert(peer.sin_addr.s_addr == inet_addr(ip));
    assert(tr_nearby_is_tailnet(peer.sin_addr.s_addr, here.sin_addr.s_addr, inet_addr(OWN)));
    bool result = tr_nearby_arrived_where(fd, inet_addr(OWN));
    close(fd);
    return result;
}

static int inside(void) {
    struct sockaddr_in sa = {.sin_family = AF_INET, .sin_port = htons(PORT)};
    int fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    assert(fd >= 0 && bind(fd, (const struct sockaddr *)&sa, sizeof(sa)) == 0 && listen(fd, 4) == 0);
    assert(arrives(fd, "100.70.0.9", "t2"));
    assert(!arrives(fd, "100.70.0.8", "w2"));
    assert(arrives(fd, "100.70.0.9", "t2"));
    puts("test_nearby_arrival: ok");
    return 0;
}

int main(int argc, char **argv) {
    if (argc == 2 && strcmp(argv[1], "inside") == 0) return inside();
    if (argc == 4 && strcmp(argv[1], "call") == 0) return call(argv[2], argv[3]) == 0 ? 0 : 1;
    char self[4096], ready[] = "/tmp/ghostdesk-arrival-XXXXXX", command[9000];
    ssize_t len = readlink("/proc/self/exe", self, sizeof(self) - 1);
    int fd = mkstemp(ready);
    assert(len > 0 && fd >= 0);
    self[len] = '\0';
    assert(setenv("SETUP", k_setup, 1) == 0);
    fflush(stdout);
    snprintf(command, sizeof(command), "PATH=\"$PATH:/usr/sbin:/sbin\"; exec 3>&1; unshare -rn --kill-child sh -c \"$SETUP\" '%s' %s 2>/dev/null",
             self, ready);
    int result = system(command);
    char byte;
    bool was_ready = read(fd, &byte, 1) == 1;
    close(fd);
    unlink(ready);
    if (!was_ready) {
        puts("test_nearby_arrival: skipped, no network of its own");
        return 0;
    }
    assert(result == 0);
    return 0;
}
