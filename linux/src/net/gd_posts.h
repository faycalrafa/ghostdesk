#pragma once

/* Up to 2 further servers beside the directory source: login, `listen`, `post` and `posted` (R23). */

#include "gd_masters.h"
#include "gd_servers.h"
#include "nearby/tr_nearby_identity.h"

#include <poll.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define GD_POSTS_MAX 2

typedef void (*gd_posts_data_fn)(void *user, const uint8_t *data, size_t len);
typedef bool (*gd_posts_key_fn)(void *user, uint8_t out[32]);

typedef struct gd_posts gd_posts_t;

gd_posts_t *gd_posts_new(gd_servers_t *servers, const tr_nearby_identity_t *ident,
                         gd_posts_data_fn on_posted, gd_posts_key_fn own_key, void *user);
void gd_posts_free(gd_posts_t *p);
void gd_posts_drop_all(gd_posts_t *p);

void gd_posts_poll(const gd_posts_t *p, struct pollfd out[GD_POSTS_MAX]);
void gd_posts_tick(gd_posts_t *p, const gd_masters_t *ordered, const char *source_url,
                   const short revents[GD_POSTS_MAX], int64_t now_ms);

bool gd_posts_send(gd_posts_t *p, const uint8_t to[32], const uint8_t *data, size_t len);
bool gd_posts_send_to(gd_posts_t *p, const char *signal_url, const char *json, size_t len);
bool gd_posts_any_open(const gd_posts_t *p);

#ifdef TR_NEARBY_TEST_HOOKS
void gd_posts_test_enable(gd_posts_t *p);
void gd_posts_test_feed(gd_posts_t *p, size_t slot, const char *json, size_t len);
size_t gd_posts_test_sent(gd_posts_t *p, size_t slot, char *out, size_t cap);
#endif
