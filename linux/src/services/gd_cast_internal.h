#pragma once

#include "gd_cast.h"

#include "services/gd_cast_hls.h"
#include "services/gd_cast_http.h"

#include <limits.h>
#include <pthread.h>
#include <stdatomic.h>

#define SERVICE "cast"
#define SHOWN_MAX 4    /* casts opened here at once */
#define TITLE_CAP 151  /* so that the clock stays within the server's answer */
#define ASSETS 6
#define PAGE_WAIT_MS 120000 /* for the page to appear: a person may have to open the address */
#define PAGE_GONE_MS 10000
#define PAGE_HIDDEN_MS 90000 /* browsers run a hidden tab's clock once a minute */
#define GRACE_MS 2000 /* a page is told to stop before its server goes */

typedef enum { IDLE, OPENING, CASTING, ENDED, FAILED } phase_t;
/* The file dialog. */
enum { PICK_IDLE, PICK_OPEN, PICK_DONE, PICK_UNAVAILABLE };

/* One device cast to. */
typedef struct {
    bool used, asked, closed;
    char id[TR_NEARBY_ID_LEN + 1];
    char name[64];
    char channel[17];
    tr_nearby_channel_t *ch;
    int http; /* its place in the server, -1 for none */
    char state[10], why[16];
    bool hidden; /* its page said it is in a background tab */
    int64_t until; /* when its page counts as gone, or a closed one leaves the server */
} recv_t;

/* One cast from another device. */
typedef struct {
    bool used, launched;
    char channel[17];
    char name[64];
    char title[TITLE_CAP];
    char url[128];
    tr_nearby_channel_t *ch;
} shown_t;

typedef struct {
    void *data;
    size_t len;
} asset_t;

struct gd_cast {
    gd_services_t *services;
    tr_nearby_t *n;
    tr_nearby_trust_t *trust;
    pthread_mutex_t mu; /* guards what follows */
    pthread_cond_t cond;
    pthread_t worker;
    bool stopping;
    atomic_bool abort;
    phase_t phase;
    uint32_t gen; /* of the cast: what was opened for an older one is thrown away */
    char what[GD_CAST_URL_MAX];
    int what_fd; /* a shared file still to be opened, -1 for none; `what` is its name */
    bool shared; /* the cast came from a shared folder */
    char web[PATH_MAX];
    /* made and freed by the worker, without the lock */
    gd_cast_cache_t *cache;
    gd_cast_source_t *source;
    gd_cast_http_t *http;
    asset_t asset[ASSETS];
    char title[TITLE_CAP];
    char kind[6];
    char mime[64];
    bool live;
    gd_cast_clock_t clock;
    char why[16];
    char error[200];
    int64_t free_at, told;
    recv_t recv[GD_CAST_RECEIVERS];
    shown_t shown[SHOWN_MAX];
    pthread_t picker;
    bool picking; /* there is a thread to join */
    int pick;
    unsigned pick_n;
    char picked[PATH_MAX];
    atomic_bool quitting;
};

int64_t gd_cast_now(void);
/* With the lock held. */
void gd_cast_leave(gd_cast_t *c, recv_t *r, const char *why, int64_t grace);
void gd_cast_end(gd_cast_t *c, const char *why, const char *error);
void gd_cast_tell(gd_cast_t *c); /* the clock, to every device */

/* gd_cast_link.c: the server's callbacks; `user` is the cast. */
bool gd_cast_on_asset(void *user, const char *name, const void **data, size_t *len);
size_t gd_cast_on_clock(void *user, unsigned place, char *json, size_t cap);
void gd_cast_on_state(void *user, unsigned place, const char *body, size_t len);

void gd_cast_state(void *self, tr_jb_t *jb);
int gd_cast_action(void *self, const char *action, const tr_jv_t *body, tr_jb_t *out, char *err, size_t cap);
