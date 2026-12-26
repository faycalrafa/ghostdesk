#include "cli_desktop.h"

#undef NDEBUG
#include <assert.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

/* `ghostdesk panel` and the desktop app: when it takes over, and when the panel stays. */

#define STAYED 42

static char g_dir[64];

static const char *in_dir(const char *name) {
    static char path[128];
    snprintf(path, sizeof(path), "%s/%s", g_dir, name);
    return path;
}

static void put(const char *name, const char *text, mode_t mode) {
    FILE *f = fopen(in_dir(name), "w");
    assert(f && fputs(text, f) >= 0 && fclose(f) == 0);
    assert(chmod(in_dir(name), mode) == 0);
}

/* The status of a process that tries to open `name`: 7 from the app, STAYED from the panel. */
static int opened(const char *name, const char *wayland, const char *x11) {
    fflush(NULL);
    const pid_t pid = fork();
    assert(pid >= 0);
    if (pid == 0) {
        setenv("WAYLAND_DISPLAY", wayland, 1);
        if (x11) setenv("DISPLAY", x11, 1);
        else unsetenv("DISPLAY");
        setenv("ELECTRON_RUN_AS_NODE", "1", 1);
        const int null = open("/dev/null", O_WRONLY | O_CLOEXEC);
        if (null >= 0) (void)dup2(null, STDERR_FILENO);
        gd_desktop_open(in_dir(name));
        _exit(STAYED);
    }
    int status = 0;
    assert(waitpid(pid, &status, 0) == pid && WIFEXITED(status));
    return WEXITSTATUS(status);
}

int main(void) {
    snprintf(g_dir, sizeof(g_dir), "/tmp/gd-desktop-XXXXXX");
    assert(mkdtemp(g_dir));
    put("app", "#!/bin/sh\n[ $# -eq 0 ] && [ -z \"$ELECTRON_RUN_AS_NODE\" ] && exit 7\nexit 8\n", 0755);
    put("plain", "#!/bin/sh\nexit 7\n", 0644);
    put("broken", "#!/nonexistent/interpreter\n", 0755);

    const int app = geteuid() == 0 ? STAYED : 7; /* root has no sandbox, so it keeps the panel */
    assert(opened("app", "wayland-0", NULL) == app);
    assert(opened("app", "", ":0") == app);
    assert(opened("app", "", NULL) == STAYED);
    assert(opened("app", "", "") == STAYED);
    assert(opened("absent", "wayland-0", ":0") == STAYED);
    assert(opened("plain", "wayland-0", ":0") == STAYED);
    assert(opened("broken", "wayland-0", ":0") == STAYED);
    assert(strcmp(GD_DESKTOP_PROGRAM, "/usr/bin/ghostdesk-desktop") == 0); /* where the package puts it */

    unlink(in_dir("app"));
    unlink(in_dir("plain"));
    unlink(in_dir("broken"));
    rmdir(g_dir);
    puts("test_cli_desktop: OK");
    return 0;
}
