#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Text from the keyboard as the user's layout means it, dead keys included. Needs
 * libxkbcommon, which is loaded only while something is typed. */
typedef struct tr_panel_typing tr_panel_typing_t;

/* `keymap_fd` and `size` are what the compositor gave. NULL when the library or the layout
 * cannot be used. */
tr_panel_typing_t *tr_panel_typing_open(int keymap_fd, uint32_t size);
void tr_panel_typing_close(tr_panel_typing_t *t);
void tr_panel_typing_modifiers(tr_panel_typing_t *t, uint32_t depressed, uint32_t latched, uint32_t locked,
                               uint32_t group);
/* Forgets a dead key that waits for the next one. */
void tr_panel_typing_reset(tr_panel_typing_t *t);
/* The characters a pressed key gives, as UTF-8; empty for keys that give none. The caller
 * wipes `out`. */
void tr_panel_typing_key(tr_panel_typing_t *t, uint32_t key, char out[32]);
