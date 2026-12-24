#pragma once

#include <stdbool.h>
#include <stddef.h>

/* The host can start before the desktop does, as at login or on a machine where
 * nobody is logged in yet. It then lacks the variables that lead to the desktop, and
 * a running program cannot safely take on new ones: it starts itself again with them. */

enum { GD_SESSION_ENV_VARS = 7, GD_SESSION_ENV_VALUE = 256 };

typedef struct {
    char value[GD_SESSION_ENV_VARS][GD_SESSION_ENV_VALUE]; /* empty when unknown */
} gd_session_env_t;

/* Reads the output of `systemctl --user show-environment`. False without a Wayland
 * display, or when it is the one of a separate session that GhostDesk itself started. */
bool gd_session_env_parse(const char *text, gd_session_env_t *out);
/* True when this process has no working desktop but one is running. Cheap to call often. */
bool gd_session_env_find(gd_session_env_t *out);
/* Only while no other thread runs. */
void gd_session_env_apply(const gd_session_env_t *env);
