#pragma once

/* Managed child process for `lightsout-relay` in MODE=edge (contract R18). */

#include "tr_json.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

typedef struct gd_edge gd_edge_t;

typedef struct {
    const char *program; /* NULL: resolve via gd_edge_program() */
    char secret[65];     /* 64 lower-case hex; sent only in the `start` line */
    char ip[64];         /* public IPv4 address */
    uint16_t port;
    uint16_t min_port;
    uint16_t max_port;
    int mbit;
    int month_gb;
    uint64_t used;
} gd_edge_conf_t;

typedef void (*gd_edge_fn)(void *user, const char *type, const tr_jv_t *msg);

/* Returns the path to an executable lightsout-relay binary, or NULL. */
const char *gd_edge_program(void);

/* Spawns the child with only MODE=edge in its environment and writes the `start` line. */
gd_edge_t *gd_edge_start(const gd_edge_conf_t *conf, gd_edge_fn fn, void *user);

/* Writes one JSON line to the child's stdin. */
bool gd_edge_say(gd_edge_t *e, const char *json, size_t len);

/* Child process id, or -1. */
pid_t gd_edge_pid(const gd_edge_t *e);

/* Closes stdin, waits up to 2 s, sends SIGKILL if still running, reaps, and frees. */
void gd_edge_stop(gd_edge_t *e);
