#pragma once

#include "tr_panel_internal.h"
#include "tr_json.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>


/* Opens an address in a window of its own; anything that is not a plain web address is ignored. */
void launch_peer_url(const char *url);
void tr_panel_action_peer_click(tr_wl_panel_t *p, int idx);
