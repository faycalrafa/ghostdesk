#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "tr_session_lock.h"
#include "tr_proc.h"

#include <dlfcn.h>
#include <pthread.h>
#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#ifdef TAILREMOTE_HAS_SDBUS
#include <systemd/sd-bus.h>
#endif

#define GD_UNLOCK_MAX_ATTEMPTS 5
#define GD_UNLOCK_WINDOW_MS    60000ULL

/* Minimal PAM ABI definitions to avoid hard compile-time libpam0g-dev dependency. */
typedef struct gd_pam_handle gd_pam_handle_t;
struct gd_pam_message {
    int msg_style;
    const char *msg;
};
struct gd_pam_response {
    char *resp;
    int resp_retcode;
};
struct gd_pam_conv {
    int (*conv)(int num_msg, const struct gd_pam_message **msg,
                struct gd_pam_response **resp, void *appdata_ptr);
    void *appdata_ptr;
};

#define GD_PAM_PROMPT_ECHO_OFF 1
#define GD_PAM_PROMPT_ECHO_ON  2
#define GD_PAM_SUCCESS         0
#define GD_PAM_AUTH_ERR        7
#define GD_PAM_CONV_ERR        19

typedef int (*pfn_pam_start)(const char *, const char *, const struct gd_pam_conv *, gd_pam_handle_t **);
typedef int (*pfn_pam_authenticate)(gd_pam_handle_t *, int);
typedef int (*pfn_pam_end)(gd_pam_handle_t *, int);

static pthread_mutex_t g_lim_mu = PTHREAD_MUTEX_INITIALIZER;
static gd_unlock_limiter_t g_lim = {0};

static uint64_t mono_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)(ts.tv_nsec / 1000000ULL);
}

void gd_secure_zero(void *ptr, size_t len) {
    if (!ptr || len == 0) return;
#if defined(__GLIBC__) && defined(_GNU_SOURCE)
    explicit_bzero(ptr, len);
#else
    volatile unsigned char *p = (volatile unsigned char *)ptr;
    while (len--) *p++ = 0;
#endif
}

int gd_unlock_limiter_check(gd_unlock_limiter_t *lim, uint64_t now_ms) {
    if (!lim) return 0;
    if (lim->cooldown_until_ms > now_ms) {
        uint64_t rem = lim->cooldown_until_ms - now_ms;
        return (int)((rem + 999ULL) / 1000ULL);
    }
    if (lim->window_start_ms > 0 && now_ms - lim->window_start_ms >= GD_UNLOCK_WINDOW_MS) {
        lim->attempts = 0;
        lim->window_start_ms = 0;
        lim->cooldown_until_ms = 0;
    }
    return 0;
}

void gd_unlock_limiter_fail(gd_unlock_limiter_t *lim, uint64_t now_ms) {
    if (!lim) return;
    if (lim->window_start_ms == 0 || now_ms - lim->window_start_ms >= GD_UNLOCK_WINDOW_MS) {
        lim->window_start_ms = now_ms;
        lim->attempts = 1;
    } else {
        lim->attempts++;
    }
    if (lim->attempts >= GD_UNLOCK_MAX_ATTEMPTS) {
        int over = lim->attempts - GD_UNLOCK_MAX_ATTEMPTS;
        uint64_t mult = (over >= 4) ? 16ULL : (1ULL << over);
        lim->cooldown_until_ms = now_ms + GD_UNLOCK_WINDOW_MS * mult;
    }
}

void gd_unlock_limiter_reset(gd_unlock_limiter_t *lim) {
    if (!lim) return;
    memset(lim, 0, sizeof(*lim));
}

bool gd_session_is_locked(void) {
#ifdef TAILREMOTE_HAS_SDBUS
    sd_bus *bus = NULL;
    if (sd_bus_open_user(&bus) < 0 || !bus) return false;
    (void)sd_bus_set_method_call_timeout(bus, 400000ULL);

    bool locked = false;
    sd_bus_error err = SD_BUS_ERROR_NULL;
    sd_bus_message *reply = NULL;
    if (sd_bus_call_method(bus,
                           "org.freedesktop.ScreenSaver",
                           "/org/freedesktop/ScreenSaver",
                           "org.freedesktop.ScreenSaver",
                           "GetActive",
                           &err, &reply, "") >= 0 && reply) {
        int active = 0;
        if (sd_bus_message_read_basic(reply, 'b', &active) >= 0) {
            locked = (active != 0);
        }
    }
    sd_bus_error_free(&err);
    if (reply) sd_bus_message_unref(reply);
    sd_bus_unref(bus);
    return locked;
#else
    return false;
#endif
}

static int pam_conv_cb(int num_msg, const struct gd_pam_message **msg,
                       struct gd_pam_response **resp, void *appdata_ptr) {
    const char *password = (const char *)appdata_ptr;
    if (num_msg <= 0 || num_msg > 8 || !msg || !resp || !password) {
        return GD_PAM_CONV_ERR;
    }
    struct gd_pam_response *r = (struct gd_pam_response *)calloc((size_t)num_msg, sizeof(*r));
    if (!r) return GD_PAM_CONV_ERR;
    for (int i = 0; i < num_msg; ++i) {
        if (!msg[i]) {
            free(r);
            return GD_PAM_CONV_ERR;
        }
        if (msg[i]->msg_style == GD_PAM_PROMPT_ECHO_OFF ||
            msg[i]->msg_style == GD_PAM_PROMPT_ECHO_ON) {
            r[i].resp = strdup(password);
            if (!r[i].resp) {
                for (int j = 0; j < i; ++j) {
                    if (r[j].resp) {
                        gd_secure_zero(r[j].resp, strlen(r[j].resp));
                        free(r[j].resp);
                    }
                }
                free(r);
                return GD_PAM_CONV_ERR;
            }
        }
    }
    *resp = r;
    return GD_PAM_SUCCESS;
}

static bool unlock_logind_session(void) {
    const char *sid = getenv("XDG_SESSION_ID");
    if (sid && sid[0] && tr_proc_find_in_path("loginctl")) {
        const char *argv[] = {"loginctl", "unlock-session", sid, NULL};
        char *out = NULL;
        size_t len = 0;
        int ec = -1;
        int rc = tr_proc_capture(argv, 2000, 4096, true, &out, &len, &ec);
        free(out);
        if (rc == 0 && ec == 0) return true;
    }
    if (tr_proc_find_in_path("loginctl")) {
        const char *argv[] = {"loginctl", "unlock-sessions", NULL};
        char *out = NULL;
        size_t len = 0;
        int ec = -1;
        int rc = tr_proc_capture(argv, 2000, 4096, true, &out, &len, &ec);
        free(out);
        if (rc == 0 && ec == 0) return true;
    }
    return false;
}

gd_unlock_result_t gd_session_unlock_with_password(const char *password,
                                                   int *out_retry_after_sec,
                                                   char *err_out,
                                                   size_t err_cap) {
    if (out_retry_after_sec) *out_retry_after_sec = 0;
    if (err_out && err_cap > 0) err_out[0] = '\0';

    if (!password || !password[0] || strlen(password) > 256) {
        if (err_out && err_cap > 0) snprintf(err_out, err_cap, "Password is required.");
        return GD_UNLOCK_BAD_PASSWORD;
    }

    uint64_t now = mono_ms();
    pthread_mutex_lock(&g_lim_mu);
    int retry = gd_unlock_limiter_check(&g_lim, now);
    pthread_mutex_unlock(&g_lim_mu);
    if (retry > 0) {
        if (out_retry_after_sec) *out_retry_after_sec = retry;
        if (err_out && err_cap > 0) snprintf(err_out, err_cap, "Too many unlock attempts.");
        return GD_UNLOCK_RATE_LIMITED;
    }

    char pw_copy[257];
    size_t pw_len = strlen(password);
    memcpy(pw_copy, password, pw_len);
    pw_copy[pw_len] = '\0';

    struct passwd *pw = getpwuid(getuid());
    if (!pw || !pw->pw_name || !pw->pw_name[0]) {
        gd_secure_zero(pw_copy, sizeof(pw_copy));
        if (err_out && err_cap > 0) snprintf(err_out, err_cap, "Could not resolve local user.");
        return GD_UNLOCK_UNAVAILABLE;
    }

    void *so = dlopen("libpam.so.0", RTLD_LAZY | RTLD_LOCAL);
    if (!so) {
        gd_secure_zero(pw_copy, sizeof(pw_copy));
        if (err_out && err_cap > 0) snprintf(err_out, err_cap, "PAM library unavailable.");
        return GD_UNLOCK_UNAVAILABLE;
    }

    pfn_pam_start fn_start = (pfn_pam_start)dlsym(so, "pam_start");
    pfn_pam_authenticate fn_auth = (pfn_pam_authenticate)dlsym(so, "pam_authenticate");
    pfn_pam_end fn_end = (pfn_pam_end)dlsym(so, "pam_end");
    if (!fn_start || !fn_auth || !fn_end) {
        dlclose(so);
        gd_secure_zero(pw_copy, sizeof(pw_copy));
        if (err_out && err_cap > 0) snprintf(err_out, err_cap, "PAM symbols unavailable.");
        return GD_UNLOCK_UNAVAILABLE;
    }

    struct gd_pam_conv conv = { .conv = pam_conv_cb, .appdata_ptr = pw_copy };
    gd_pam_handle_t *pamh = NULL;
    int st = fn_start("login", pw->pw_name, &conv, &pamh);
    if (st != GD_PAM_SUCCESS || !pamh) {
        dlclose(so);
        gd_secure_zero(pw_copy, sizeof(pw_copy));
        if (err_out && err_cap > 0) snprintf(err_out, err_cap, "PAM initialization failed.");
        return GD_UNLOCK_ERROR;
    }

    int auth_rc = fn_auth(pamh, 0);
    fn_end(pamh, auth_rc);
    dlclose(so);
    gd_secure_zero(pw_copy, sizeof(pw_copy));

    if (auth_rc != GD_PAM_SUCCESS) {
        pthread_mutex_lock(&g_lim_mu);
        gd_unlock_limiter_fail(&g_lim, mono_ms());
        int next_retry = gd_unlock_limiter_check(&g_lim, mono_ms());
        pthread_mutex_unlock(&g_lim_mu);
        if (out_retry_after_sec) *out_retry_after_sec = next_retry;
        if (err_out && err_cap > 0) snprintf(err_out, err_cap, "Incorrect password.");
        return (next_retry > 0) ? GD_UNLOCK_RATE_LIMITED : GD_UNLOCK_BAD_PASSWORD;
    }

    pthread_mutex_lock(&g_lim_mu);
    gd_unlock_limiter_reset(&g_lim);
    pthread_mutex_unlock(&g_lim_mu);

    if (!unlock_logind_session()) {
        if (err_out && err_cap > 0) snprintf(err_out, err_cap, "Password verified, but unlock command failed.");
        return GD_UNLOCK_ERROR;
    }
    return GD_UNLOCK_OK;
}
