#pragma once

/* The stand-ins for the rest of the panel are in test_panel_nearby.c. */

#include "panel/tr_panel_nearby.h"
#include "panel/tr_panel_pairing.h"

#undef NDEBUG
#include <assert.h>

extern int64_t g_now;
/* The host's next answer, and what the panel sent last */
extern int g_status, g_requests;
extern const char *g_answer;
extern char g_path[64], g_body[4096];

#define DEVICE(id, name) "{\"id\":\"" id "\",\"name\":\"" name "\",\"type\":\"phone\",\"code\":\"AAAA-BBBB-CCCC-DDDD\"}"

/* What the panel makes of an answer from the host */
tr_panel_state_t *parsed(const char *json);
tr_hit_t hit_at(const tr_layout_t *l, const tr_panel_state_t *st, tr_rect_t r);

/* test_panel_pairing.c */
void test_pairing(void);
void test_settings(void);
void test_typing(void);
void test_paired_unasked(void);
void test_removal_hint(void);
