#pragma once

/* Part of tr_nearby.h, in builds with TR_NEARBY_TEST_HOOKS only. */

void tr_nearby_test_add_device(tr_nearby_t *n, const char *id, const char *name, const char *ip,
                               uint16_t port);
/* The device with this id says goodbye from `ip`. */
void tr_nearby_test_goodbye(tr_nearby_t *n, const char *id, const char *ip);
/* Checks devices that another address said something about. */
void tr_nearby_test_check(tr_nearby_t *n);
/* Treats every device as unseen for a minute and checks them all. */
void tr_nearby_test_expire(tr_nearby_t *n);
/* Milliseconds in which a sender must bring 1 KiB, and its first message. */
void tr_nearby_test_idle(tr_nearby_t *n, int ms), tr_nearby_test_offer_wait(tr_nearby_t *n, int ms);
/* The port asked on Tailscale. Only while no instance runs. */
void tr_nearby_test_ask_port(uint16_t port);
/* Moves the clock of the Tailscale search and of the pauses in pairing forward. */
void tr_nearby_test_advance(tr_nearby_t *n, int64_t ms);
