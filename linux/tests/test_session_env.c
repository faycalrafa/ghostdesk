#include "session/tr_session_env.h"

#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

static void test_parse(void) {
    gd_session_env_t e;
    assert(gd_session_env_parse("A=1\nDEBUG=$'https://x '\nDISPLAY=:0\nWAYLAND_DISPLAY=wayland-1\nXDG_CURRENT_DESKTOP=KDE\n"
                                "XWAYLAND_DISPLAY=no\n", &e));
    assert(strcmp(e.value[0], "wayland-1") == 0 && strcmp(e.value[1], ":0") == 0 && strcmp(e.value[2], "KDE") == 0);
    assert(!e.value[6][0]);
    assert(!gd_session_env_parse("", &e) && !gd_session_env_parse(NULL, &e));
    assert(!gd_session_env_parse("DISPLAY=:0\nWAYLAND_DISPLAY=\n", &e));
    assert(!gd_session_env_parse("WAYLAND_DISPLAY=$'way land'\n", &e));
    assert(!gd_session_env_parse("WAYLAND_DISPLAY=ghostdesk-iso-12\n", &e));
}

static int listen_at(const char *dir, const char *name) {
    struct sockaddr_un a = {.sun_family = AF_UNIX};
    snprintf(a.sun_path, sizeof(a.sun_path), "%s/%s", dir, name);
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    assert(fd >= 0 && bind(fd, (const struct sockaddr *)&a, sizeof(a)) == 0 && listen(fd, 8) == 0);
    return fd;
}

/* A stand-in for systemctl says which desktop is running. */
static void test_find(void) {
    char dir[] = "/tmp/gd-session-env-XXXXXX", path[256], tool[256], display[256];
    assert(mkdtemp(dir));
    snprintf(tool, sizeof(tool), "%s/systemctl", dir);
    FILE *f = fopen(tool, "w");
    assert(f && fputs("#!/bin/sh\necho WAYLAND_DISPLAY=wayland-1\necho XDG_CURRENT_DESKTOP=KDE\n", f) >= 0 && fclose(f) == 0);
    assert(chmod(tool, 0700) == 0);
    snprintf(path, sizeof(path), "%s:/usr/bin:/bin", dir);
    assert(setenv("PATH", path, 1) == 0 && setenv("XDG_RUNTIME_DIR", dir, 1) == 0);
    unsetenv("WAYLAND_DISPLAY");

    gd_session_env_t e;
    assert(!gd_session_env_find(&e)); /* nobody logged in */
    int fd = listen_at(dir, "wayland-1");
    assert(gd_session_env_find(&e)); /* the desktop came up after us */
    gd_session_env_apply(&e);
    assert(strcmp(getenv("WAYLAND_DISPLAY"), "wayland-1") == 0 && strcmp(getenv("XDG_CURRENT_DESKTOP"), "KDE") == 0);
    assert(!gd_session_env_find(&e)); /* and never again */

    assert(setenv("WAYLAND_DISPLAY", "wayland-0", 1) == 0);
    assert(gd_session_env_find(&e)); /* ours is gone, another one runs */
    unsetenv("WAYLAND_DISPLAY");
    close(fd);
    assert(!gd_session_env_find(&e)); /* only its socket is left */

    snprintf(display, sizeof(display), "%s/wayland-1", dir);
    assert(unlink(display) == 0 && unlink(tool) == 0 && rmdir(dir) == 0);
}

int main(void) {
    test_parse();
    test_find();
    puts("ok");
    return 0;
}
