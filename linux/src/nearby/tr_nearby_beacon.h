#pragma once

/* The beacon of contract R1 (icm/docs/reach.md): "here I am", to the own network. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define TR_NEARBY_BEACON_GROUP "224.0.0.169"
#define TR_NEARBY_BEACON_PORT 7445
#define TR_NEARBY_BEACON_MAX 512

#ifdef TR_NEARBY_TEST_HOOKS
/* Another port, so that tests running at once do not hear each other. Only while no instance runs. */
void tr_nearby_test_beacon_port(uint16_t port);
#endif

/* A socket joined and pinned to the interface that holds `addr` (network byte order); -1 when
 * that interface cannot be used. */
int tr_nearby_beacon_open(uint32_t addr);
void tr_nearby_beacon_close(int fd);
/* This device and its TCP port, to everybody on that network. */
void tr_nearby_beacon_send(int fd, const char *id, uint16_t port);
/* The next datagram: false when none waits. `port` is 0 when it was not a valid beacon. */
bool tr_nearby_beacon_read(int fd, char id[33], uint16_t *port, uint32_t *from);
/* Pure. False for anything that is not a beacon of this version. */
bool tr_nearby_beacon_parse(const char *json, size_t len, char id[33], uint16_t *port);
