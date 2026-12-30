#include "tr_transfer_internal.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

void tr_transfer_keep_upload(tr_upload_handle_t *h) {
    if (!h) return;
    if (h->fd >= 0) {
        close(h->fd);
        h->fd = -1;
    }
}

bool tr_transfer_reopen_upload(tr_transfer_t *t, const char *temp_path, const char *leaf, uint64_t at,
                               tr_upload_handle_t *out) {
    (void)t;
    if (!temp_path || !temp_path[0] || !leaf || !leaf[0] || !out) return false;
    char dir[PATH_MAX], dir_real[PATH_MAX];
    tr_transfer_resolve_user_dir("XDG_DOWNLOAD_DIR", "Downloads", dir, sizeof(dir));
    if (!realpath(dir, dir_real)) return false;

    const char *slash = strrchr(temp_path, '/');
    if (!slash) return false;
    const char *base = slash + 1;
    if (strncmp(base, ".ghostdesk.part.", 16) != 0) return false;

    size_t pdir_len = (size_t)(slash - temp_path);
    if (pdir_len >= PATH_MAX) return false;
    char pdir[PATH_MAX], pdir_real[PATH_MAX];
    memcpy(pdir, temp_path, pdir_len);
    pdir[pdir_len] = '\0';
    if (!realpath(pdir, pdir_real) || strcmp(pdir_real, dir_real) != 0) return false;

    int fd = open(temp_path, O_RDWR | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) return false;
    struct stat st;
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size < 0 || (uint64_t)st.st_size < at) {
        close(fd);
        return false;
    }
    if (ftruncate(fd, (off_t)at) != 0 || lseek(fd, (off_t)at, SEEK_SET) != (off_t)at) {
        close(fd);
        return false;
    }
    if (strlen(temp_path) >= sizeof(out->temp_path) || strlen(dir_real) >= sizeof(out->target_dir)) {
        close(fd);
        return false;
    }
    memset(out, 0, sizeof(*out));
    out->fd = fd;
    snprintf(out->temp_path, sizeof(out->temp_path), "%s", temp_path);
    snprintf(out->target_dir, sizeof(out->target_dir), "%s", dir_real);
    snprintf(out->requested_leaf, sizeof(out->requested_leaf), "%s", leaf);
    return true;
}
