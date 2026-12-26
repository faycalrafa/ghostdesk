#include "cli_desktop.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

static bool has(const char *name) {
    const char *v = getenv(name);
    return v && v[0] != '\0';
}

void gd_desktop_open(const char *program) {
    if (geteuid() == 0 || !(has("WAYLAND_DISPLAY") || has("DISPLAY"))) return;
    if (access(program, X_OK) != 0) return;
    unsetenv("ELECTRON_RUN_AS_NODE"); /* a terminal inside an Electron editor may have it */
    char *const argv[] = {(char *)program, NULL};
    execv(program, argv);
    perror("Could not open the GhostDesk app");
}
