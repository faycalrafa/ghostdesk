#include "session/tr_session_env.h"
#include "tr_proc.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

static const char *const k_names[GD_SESSION_ENV_VARS] = {
    "WAYLAND_DISPLAY", "DISPLAY", "XDG_CURRENT_DESKTOP", "XDG_SESSION_DESKTOP",
    "XDG_SESSION_TYPE", "HYPRLAND_INSTANCE_SIGNATURE", "SWAYSOCK"};

bool gd_session_env_parse(const char *text, gd_session_env_t *out) {
    memset(out, 0, sizeof(*out));
    while (text && *text) {
        size_t len = strcspn(text, "\n");
        for (size_t i = 0; i < GD_SESSION_ENV_VARS; ++i) {
            size_t name = strlen(k_names[i]);
            if (len <= name || strncmp(text, k_names[i], name) != 0 || text[name] != '=') continue;
            const char *value = text + name + 1;
            size_t value_len = len - name - 1;
            /* systemd writes $'…' around anything unusual; none of these need it. */
            if (value_len >= GD_SESSION_ENV_VALUE || value[0] == '$') continue;
            memcpy(out->value[i], value, value_len);
            out->value[i][value_len] = '\0';
        }
        text += len + (text[len] == '\n');
    }
    return out->value[0][0] && !strstr(out->value[0], "ghostdesk-iso-");
}

static bool socket_path(const char *display, char *out, size_t cap) {
    const char *dir = getenv("XDG_RUNTIME_DIR");
    int n = display[0] == '/' ? snprintf(out, cap, "%s", display)
                              : snprintf(out, cap, "%s/%s", dir ? dir : "", display);
    return n > 0 && (size_t)n < cap && out[0] == '/';
}

static bool is_socket(const char *display) {
    char path[sizeof(((struct sockaddr_un *)0)->sun_path)];
    struct stat st;
    return socket_path(display, path, sizeof(path)) && stat(path, &st) == 0 && S_ISSOCK(st.st_mode);
}

/* A socket left by a desktop that ended refuses. */
static bool answers(const char *display) {
    struct sockaddr_un a = {.sun_family = AF_UNIX};
    if (!socket_path(display, a.sun_path, sizeof(a.sun_path))) return false;
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (fd < 0) return false;
    bool ok = connect(fd, (const struct sockaddr *)&a, sizeof(a)) == 0;
    close(fd);
    return ok;
}

static bool any_wayland_socket(void) {
    const char *dir = getenv("XDG_RUNTIME_DIR");
    DIR *d = dir ? opendir(dir) : NULL;
    bool found = false;
    for (struct dirent *e; d && !found && (e = readdir(d));) {
        found = strncmp(e->d_name, "wayland-", 8) == 0 && is_socket(e->d_name);
    }
    if (d) closedir(d);
    return found;
}

bool gd_session_env_find(gd_session_env_t *out) {
    const char *now = getenv("WAYLAND_DISPLAY");
    if (now && now[0] && is_socket(now)) return false;
    if (!any_wayland_socket()) return false;
    const char *const argv[] = {"systemctl", "--user", "show-environment", NULL};
    char *text = NULL;
    int code = -1;
    bool ok = tr_proc_capture(argv, 1500, 65536, false, &text, NULL, &code) == 0 && code == 0 &&
              gd_session_env_parse(text, out) && answers(out->value[0]);
    free(text);
    return ok;
}

void gd_session_env_apply(const gd_session_env_t *env) {
    for (size_t i = 0; i < GD_SESSION_ENV_VARS; ++i) {
        if (env->value[i][0]) (void)setenv(k_names[i], env->value[i], 1);
    }
}
