#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    GD_UNLOCK_OK = 0,
    GD_UNLOCK_BAD_PASSWORD = 1,
    GD_UNLOCK_RATE_LIMITED = 2,
    GD_UNLOCK_UNAVAILABLE = 3,
    GD_UNLOCK_ERROR = 4,
} gd_unlock_result_t;

/* Pure rate limiter helper (testable independently of PAM/D-Bus). */
typedef struct {
    int attempts;
    uint64_t window_start_ms;
    uint64_t cooldown_until_ms;
} gd_unlock_limiter_t;

/* Return retry-after seconds (>0) if locked out, 0 if allowed. */
int gd_unlock_limiter_check(gd_unlock_limiter_t *lim, uint64_t now_ms);

/* Record a failed attempt and update exponential cooldown. */
void gd_unlock_limiter_fail(gd_unlock_limiter_t *lim, uint64_t now_ms);

/* Reset limiter after a successful unlock. */
void gd_unlock_limiter_reset(gd_unlock_limiter_t *lim);

/* Detect whether the current desktop session screen is locked (Win+L / kscreenlocker). */
bool gd_session_is_locked(void);

/*
 * Verify the current Linux user's password via dynamically loaded libpam.so.0
 * and unlock the active user logind session. Always scrubs password buffers.
 */
gd_unlock_result_t gd_session_unlock_with_password(const char *password,
                                                   int *out_retry_after_sec,
                                                   char *err_out,
                                                   size_t err_cap);

/* Securely zero memory (portable fallback if explicit_bzero unavailable). */
void gd_secure_zero(void *ptr, size_t len);

#ifdef __cplusplus
}
#endif
