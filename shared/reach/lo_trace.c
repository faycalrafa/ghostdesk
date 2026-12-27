/* The routers in front of us (R2): a one-byte datagram to a documentation address with TTL 2 and 3, and the
 * address of whoever reports "time exceeded", read from the socket's error queue. */
#include "lo_reach.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#include <linux/errqueue.h>

#define TRACE_PORT 33434
#define ICMP_TIME_EXCEEDED_TYPE 11

static bool is_private(uint32_t net_order) {
  uint32_t a = ntohl(net_order);
  return (a >> 24) == 10 || (a >> 20) == 0xac1 || (a >> 16) == 0xc0a8;
}

/* The router that reported for this datagram, or 0. */
static uint32_t read_offender(int fd) {
  char data[64], control[512];
  struct iovec iov = {data, sizeof(data)};
  struct msghdr msg;
  memset(&msg, 0, sizeof(msg));
  msg.msg_iov = &iov;
  msg.msg_iovlen = 1;
  msg.msg_control = control;
  msg.msg_controllen = sizeof(control);
  if (recvmsg(fd, &msg, MSG_ERRQUEUE | MSG_DONTWAIT) < 0) return 0;
  for (struct cmsghdr *c = CMSG_FIRSTHDR(&msg); c; c = CMSG_NXTHDR(&msg, c)) {
    if (c->cmsg_level != IPPROTO_IP || c->cmsg_type != IP_RECVERR) continue;
    struct sock_extended_err *e = (struct sock_extended_err *)CMSG_DATA(c);
    if (e->ee_origin != SO_EE_ORIGIN_ICMP || e->ee_type != ICMP_TIME_EXCEEDED_TYPE) continue;
    struct sockaddr_in from;
    memcpy(&from, SO_EE_OFFENDER(e), sizeof(from));
    if (from.sin_family == AF_INET) return from.sin_addr.s_addr;
  }
  return 0;
}

/* One hop. Returns false when the sockets are refused. */
static bool probe(int ttl, int timeout_ms, uint32_t *router) {
  *router = 0;
  int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
  if (fd < 0) return false;
  int on = 1;
  if (setsockopt(fd, IPPROTO_IP, IP_TTL, &ttl, sizeof(ttl)) != 0 ||
      setsockopt(fd, IPPROTO_IP, IP_RECVERR, &on, sizeof(on)) != 0) {
    close(fd);
    return false;
  }
  struct sockaddr_in to;
  memset(&to, 0, sizeof(to));
  to.sin_family = AF_INET;
  to.sin_port = htons(TRACE_PORT);
  inet_pton(AF_INET, "192.0.2.1", &to.sin_addr);
  if (sendto(fd, "", 1, 0, (struct sockaddr *)&to, sizeof(to)) == 1) {
    struct pollfd p = {fd, 0, 0}; /* POLLERR is always reported */
    if (poll(&p, 1, timeout_ms) == 1 && (p.revents & POLLERR)) *router = read_offender(fd);
  }
  close(fd);
  return true;
}

int lo_trace_outer(uint32_t out[2], int timeout_ms) {
  if (!out) return -1;
  int count = 0;
  for (int ttl = 2; ttl <= 3; ttl++) {
    uint32_t router;
    if (!probe(ttl, timeout_ms, &router)) return -1;
    if (router && is_private(router) && !(count && out[0] == router)) out[count++] = router;
  }
  return count;
}
