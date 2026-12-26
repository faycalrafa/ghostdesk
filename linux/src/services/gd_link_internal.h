#pragma once

/* Shared by gd_link.c (the session, the worker and the registry) and gd_link_peer.c (the service
 * and what the other device says). */

#include "gd_link.h"

#include "nearby/tr_nearby_direct.h"
#include "util/gd_hotspot.h"

#include <pthread.h>
#include <stdatomic.h>

#define SERVICE "link"

typedef enum { LINK_OFF, LINK_ASKING, LINK_STARTING, LINK_UP, LINK_ENDING } link_state_t;
typedef enum { JOB_NONE, JOB_OPEN, JOB_JOIN, JOB_VERIFY, JOB_ADD } link_job_t;

struct gd_link {
    gd_services_t *services;
    tr_nearby_t *n;
    tr_nearby_trust_t *trust;
    pthread_mutex_t mu; /* guards what follows */
    pthread_cond_t cond;
    bool running; /* the worker is there */
    link_state_t state;
    uint64_t gen; /* counts the sessions */
    uint64_t up_gen; /* the last one that came up */
    char device[TR_NEARBY_ID_LEN + 1], name[64], type[8], channel[17];
    tr_nearby_channel_t *ch;
    bool asker, hosting;
    link_job_t job;
    char ssid[GD_HOTSPOT_SSID_CAP], pass[GD_HOTSPOT_PASS_CAP], ip[46];
    uint16_t port;
    int64_t deadline_ms, used_ms;
    char why[16];
    atomic_bool cancel; /* ends a running nmcli */
    bool (*screen)(void *);
    void *screen_user;
};

extern int gd_link_setup_ms;

int64_t gd_link_now_ms(void);
/* The session; all with the lock held. `fail` tells the other side why, then ends. */
void gd_link_end_locked(gd_link_t *l, const char *why);
void gd_link_fail_locked(gd_link_t *l, const char *why);
bool gd_link_begin_locked(gd_link_t *l, const char *device, const char *name, const char *type, bool asker);
void gd_link_up_locked(gd_link_t *l);
/* `len` random characters and the end of the string. */
bool gd_link_random_word(char *out, size_t len);

tr_nearby_verdict_t gd_link_judge(void *user, const tr_nearby_service_ask_t *ask, const char **reason,
                                  char **answer_args);
void gd_link_on_open(void *user, tr_nearby_channel_t *ch, const tr_nearby_service_ask_t *ask,
                     const tr_jv_t *answer_args);
void gd_link_on_packet(void *user, tr_nearby_channel_t *ch, uint8_t kind, const uint8_t *data, size_t len);
void gd_link_on_close(void *user, tr_nearby_channel_t *ch, const char *reason);
