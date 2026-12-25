#pragma once

/* A and B, which reach each other through Tailscale. All of loopback plays the part of
 * 100.64/10: A calls from 127.0.0.1, and B is at 127.0.0.2. */

#include "test_nearby_util.h"

#include <stdatomic.h>

#define A_IP "127.0.0.1"
#define B_IP "127.0.0.2"
#define SETTLE() usleep(150000)

typedef struct {
    pthread_mutex_t mu;
    tr_nearby_tailnet_t net; /* own 0: Tailscale is off */
    atomic_int reads;
} fake_t;

extern fake_t g_a, g_b;
extern uint16_t g_port; /* where devices are asked */

void pick_port(void);
void set_own(fake_t *f, const char *ip);
void add_peer(fake_t *f, const char *ip, bool is_phone);
tr_nearby_t *begin_one(const char *key, fake_t *f, const char *own, uint16_t port);
/* Discovery would also announce these to the real network, so only the search is started. */
void search(tr_nearby_t *n);
void begin_pair(void);
size_t listed(tr_nearby_t *n, tr_nearby_device_t *first);
/* The only device, reached over Tailscale only? */
bool only(tr_nearby_t *n, const tr_nearby_t *who, bool via_tailnet);
/* Accepts connections in the kernel only, and never says a word. */
int silent_at(const char *ip, uint16_t port);
uint16_t port_of(int fd);
