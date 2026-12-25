#pragma once

#include "services/gd_cast_cache.h"

#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

/* The servers a test cast reads from: 127.0.0.2 stands for a public host, 127.0.0.3 for one at
 * home. */

#define CHECK(x)                                                        \
    do {                                                                \
        if (!(x)) {                                                     \
            fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x);        \
            exit(1);                                                    \
        }                                                               \
    } while (0)

#define BIG (3u * GD_CAST_BLOCK + 512u * 1024u)

extern unsigned char g_big[BIG];
extern atomic_int g_block[4], g_private_hits, g_home_hits, g_broken_hits, g_seg_hits, g_redirect_hops;
extern char g_public[64], g_private[64];
extern uint16_t g_public_port, g_private_port;

void upstream_start(void);
void upstream_stop(void);

/* A receiver: a socket to the cast from a chosen loopback address, and one request. */

typedef struct {
    int status;
    char head[2048];
    unsigned char *body;
    size_t len;
} answer_t;

int dial_from(const char *from, uint16_t port);
answer_t ask_from(const char *from, uint16_t port, const char *method, const char *path, const char *extra,
                  const char *body);
