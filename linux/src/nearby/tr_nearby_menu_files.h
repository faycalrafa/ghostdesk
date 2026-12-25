#pragma once

#include <dirent.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* The files of the file manager menu, among those of the user, of other programs, and of
 * other hosts of the same user. Used by tr_nearby_menu.c only. `dir` is an open folder. */

/* Each file has this mark in its first line, or after that of a shell script, then the port of
 * the host that wrote it, a full stop and the end of the line. */
#define TR_MENU_SHELL "#!/bin/sh\n"
#define TR_MENU_MARK "# Made by GhostDesk, which also removes it. Port "

/* -1 when it cannot be opened. */
int tr_menu_open_dir(const char *path, bool create);
/* The caller closes it. */
DIR *tr_menu_list(int dir);

/* Written by the host at `own_port`, or by one that is gone */
bool tr_menu_is_ours(int dir, const char *name, uint16_t own_port);
/* Written by another host that still runs and keeps it up to date */
bool tr_menu_is_anothers(int dir, const char *name, uint16_t own_port);

/* Writes an executable file in one step, unless it is already so. A file that is not ours
 * keeps its place. */
void tr_menu_replace(int dir, const char *name, const char *text, size_t len, uint16_t own_port);
