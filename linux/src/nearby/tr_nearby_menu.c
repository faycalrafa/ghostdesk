#include "tr_nearby_menu.h"

#include "tr_nearby_identity.h"
#include "tr_nearby_menu_files.h"
#include "tr_nearby_text.h"

#include <errno.h>
#include <limits.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define TITLE "Send to Lightsout"
/* The folder keeps the old name: one under a new name would leave the old one behind, with its entries. */
#define SCRIPT_FOLDER "Send to GhostDesk"
#define NOBODY "No devices found"
#define KDE_DIR "kio/servicemenus"
#define KDE_FILE "ghostdesk-send.desktop"
#define LABEL_CAP (TR_NEARBY_DISPLAY_CAP + 64)
#define NAME_BYTES 200
/* Between two writings, and while the list keeps changing: every one makes the desktop read
 * all its menus again, and anybody nearby can change a name all the time. */
#define PAUSE_S 1
#define BUSY_PAUSE_S 10

typedef struct {
    char label[LABEL_CAP];
    char code[TR_NEARBY_CODE_LEN + 1]; /* empty: the entry that opens the panel */
} entry_t;

struct tr_nearby_menu {
    char command[PATH_MAX];
    uint16_t port; /* of this host */
    char kde_dir[PATH_MAX];
    char script_dirs[2][PATH_MAX]; /* GNOME Files, Nemo; empty when not installed */
    pthread_t worker;
    pthread_mutex_t mu; /* guards what follows */
    pthread_cond_t cond;
    bool stop;
    bool dirty;
    tr_nearby_device_t devices[TR_NEARBY_DEVICES_MAX];
    size_t count;
};

/* ---- labels ---- */

/* The label as a file name. Labels hold no control characters. */
static void file_name(const char *label, char out[LABEL_CAP]) {
    snprintf(out, LABEL_CAP, "%s", label);
    if (out[0] == '.') out[0] = '_';
    for (char *p = out; *p; ++p) {
        if (*p == '/' || (unsigned char)*p < 0x20 || *p == 0x7F) *p = '_';
    }
}

/* Always with the whole code: a name proves nothing, and whoever takes the name of a device
 * that is away would otherwise get its files. It also keeps any two entries apart. */
static size_t make_entries(const tr_nearby_device_t *devices, size_t count, entry_t *out) {
    size_t n = 0;
    for (size_t i = 0; i < 2 * count; ++i) { /* paired ones first */
        const tr_nearby_device_t *d = &devices[i % count];
        entry_t *e = &out[n];
        if (d->paired != (i < count) || !tr_nearby_code(d->id, e->code)) continue;
        char name[TR_NEARBY_PERSON_CAP];
        tr_nearby_person(d->paired ? "" : d->user, d->name, name);
        /* The label is also a file name, which the username must not make too long. */
        if (strlen(name) > NAME_BYTES) tr_nearby_person("", d->name, name);
        snprintf(e->label, sizeof(e->label), "%.*s · %s%s%s", TR_NEARBY_DISPLAY_CAP - 1, name, e->code,
                 d->paired ? " · Paired" : "", d->via_tailnet ? " · Tailscale" : "");
        n++;
    }
    if (n > 0) return n;
    out[0] = (entry_t){.label = NOBODY};
    return 1;
}

/* ---- contents ---- */

/* `files` stands for the chosen files. */
static void put_command(FILE *f, const tr_nearby_menu_t *m, const entry_t *e, char quote, const char *files) {
    char port[16] = "";
    if (m->port != 7442) snprintf(port, sizeof(port), " --port %u", (unsigned)m->port);
    if (e->code[0]) {
        fprintf(f, "%c%s%c send --notify%s --to %s -- %s\n", quote, m->command, quote, port, e->code, files);
    } else {
        fprintf(f, "%c%s%c panel%s\n", quote, m->command, quote, port);
    }
}

/* Dolphin takes application/octet-stream for every file, but for no folder. */
static char *kde_text(const tr_nearby_menu_t *m, const entry_t *entries, size_t count, size_t *len) {
    char *text = NULL;
    FILE *f = open_memstream(&text, len);
    if (!f) return NULL;
    fprintf(f, TR_MENU_MARK "%u.\n", (unsigned)m->port);
    fputs("[Desktop Entry]\nType=Service\nX-KDE-ServiceTypes=KonqPopupMenu/Plugin\n"
          "MimeType=application/octet-stream;\nX-KDE-Protocols=file\nX-KDE-Priority=TopLevel\n"
          "X-KDE-Submenu=" TITLE "\nActions=", f);
    for (size_t i = 0; i < count; ++i) fprintf(f, "device%zu;", i + 1);
    fputc('\n', f);
    for (size_t i = 0; i < count; ++i) {
        fprintf(f, "\n[Desktop Action device%zu]\nName=", i + 1);
        for (const char *p = entries[i].label; *p; ++p) {
            if (*p == '\\') fputc('\\', f);
            fputc(*p, f);
        }
        fputs("\nIcon=ghostdesk\nExec=", f);
        put_command(f, m, &entries[i], '"', "%F");
    }
    if (fclose(f) == 0) return text;
    free(text);
    return NULL;
}

/* ---- the menu ---- */

static bool has_anothers(const tr_nearby_menu_t *m, int dir) {
    DIR *d = tr_menu_list(dir);
    bool found = false;
    for (const struct dirent *f; d && !found && (f = readdir(d));) found = tr_menu_is_anothers(dir, f->d_name, m->port);
    if (d) closedir(d);
    return found;
}

/* Removes our scripts for which there is no entry. */
static void remove_scripts(const tr_nearby_menu_t *m, int dir, const entry_t *entries, size_t count) {
    DIR *d = tr_menu_list(dir);
    if (!d) return;
    for (const struct dirent *f; (f = readdir(d));) {
        bool wanted = false;
        for (size_t i = 0; i < count && !wanted; ++i) {
            char name[LABEL_CAP];
            file_name(entries[i].label, name);
            wanted = strcmp(name, f->d_name) == 0;
        }
        if (!wanted && tr_menu_is_ours(dir, f->d_name, m->port)) (void)unlinkat(dir, f->d_name, 0);
    }
    closedir(d);
}

/* False when the folder is another host's. */
static bool write_scripts(const tr_nearby_menu_t *m, const char *path, const entry_t *entries, size_t count) {
    int dir = tr_menu_open_dir(path, true);
    if (dir < 0) return true;
    bool free_to_use = !has_anothers(m, dir);
    if (free_to_use) remove_scripts(m, dir, entries, count);
    for (size_t i = 0; free_to_use && i < count; ++i) {
        char name[LABEL_CAP], *text = NULL;
        size_t len = 0;
        file_name(entries[i].label, name);
        FILE *f = open_memstream(&text, &len);
        if (!f) continue;
        fprintf(f, TR_MENU_SHELL TR_MENU_MARK "%u.\nexec ", (unsigned)m->port);
        put_command(f, m, &entries[i], '\'', "\"$@\"");
        if (fclose(f) == 0) tr_menu_replace(dir, name, text, len, m->port);
        free(text);
    }
    close(dir);
    return free_to_use;
}

/* False when some of it is another host's, which may end later. */
static bool write_menu(const tr_nearby_menu_t *m, const tr_nearby_device_t *devices, size_t count) {
    entry_t *entries = calloc(TR_NEARBY_DEVICES_MAX, sizeof(*entries));
    if (!entries) return true;
    count = make_entries(devices, count, entries);
    bool all = true;
    size_t len = 0;
    char *text = kde_text(m, entries, count, &len);
    int dir = text ? tr_menu_open_dir(m->kde_dir, true) : -1;
    if (dir >= 0) {
        all = !tr_menu_is_anothers(dir, KDE_FILE, m->port);
        if (all) tr_menu_replace(dir, KDE_FILE, text, len, m->port);
        close(dir);
    }
    free(text);
    for (size_t i = 0; i < 2; ++i) {
        if (m->script_dirs[i][0]) all = write_scripts(m, m->script_dirs[i], entries, count) && all;
    }
    free(entries);
    return all;
}

static void remove_menu(const tr_nearby_menu_t *m) {
    int dir = tr_menu_open_dir(m->kde_dir, false);
    if (dir >= 0) {
        if (tr_menu_is_ours(dir, KDE_FILE, m->port)) (void)unlinkat(dir, KDE_FILE, 0);
        close(dir);
    }
    for (size_t i = 0; i < 2; ++i) {
        dir = m->script_dirs[i][0] ? tr_menu_open_dir(m->script_dirs[i], false) : -1;
        if (dir < 0) continue;
        remove_scripts(m, dir, NULL, 0);
        close(dir);
        (void)rmdir(m->script_dirs[i]); /* stays when others keep files there */
    }
}

/* ---- where ---- */

static bool find_program(const char *name, char out[PATH_MAX]) {
    const char *path = getenv("PATH");
    for (const char *p = path ? path : ""; *p;) {
        size_t len = strcspn(p, ":");
        int n = snprintf(out, PATH_MAX, "%.*s/%s", (int)len, p, name);
        if (p[0] == '/' && n < PATH_MAX && access(out, X_OK) == 0) return true;
        p += len + (p[len] == ':');
    }
    return false;
}

/* The command that stays when updates come and go. `installed` is false for a program that
 * merely was built. */
static bool find_command(const char *self, const char *ota_dir, char out[PATH_MAX], bool *installed) {
    static const char gone[] = " (deleted)"; /* an update replaced the file */
    char ota[PATH_MAX];
    snprintf(out, PATH_MAX, "%s", self);
    size_t len = strlen(out);
    if (len > strlen(gone) && strcmp(out + len - strlen(gone), gone) == 0) out[len - strlen(gone)] = '\0';

    size_t ota_len = ota_dir[0] && realpath(ota_dir, ota) ? strlen(ota) : 0;
    if (ota_len > 0 && strncmp(out, ota, ota_len) == 0 && out[ota_len] == '/') {
        /* Its folder has the version in its name; the installed command starts the newest. */
        *installed = true;
        if (find_program("ghostdesk", out) || find_program("ghostdesk-cli", out)) return true;
        snprintf(out, PATH_MAX, "/usr/bin/ghostdesk");
        return access(out, X_OK) == 0;
    }
    const char *slash = strrchr(out, '/');
    *installed = slash && slash - out >= 4 && strncmp(slash - 4, "/bin", 4) == 0;
    return out[0] == '/';
}

/* Such a path would need escaping, differently in each kind of file. */
static bool is_plain(const char *path) {
    for (const char *p = path; *p; ++p) {
        if ((unsigned char)*p < 0x20 || *p == 0x7F || strchr("\"'`$\\%", *p)) return false;
    }
    return true;
}

static bool find_folders(tr_nearby_menu_t *m, bool installed) {
    static const char *const managers[2] = {"nautilus", "nemo"};
    const char *data = getenv("XDG_DATA_HOME"), *home = getenv("HOME");
    char base[PATH_MAX], unused[PATH_MAX];
    int n = 0;
    if (data && data[0] == '/') {
        n = snprintf(base, sizeof(base), "%s", data);
    } else if (installed && home && home[0] == '/') {
        n = snprintf(base, sizeof(base), "%s/.local/share", home);
    }
    if (n <= 0 || n > PATH_MAX - 64) return false;
    snprintf(m->kde_dir, sizeof(m->kde_dir), "%s/" KDE_DIR, base);
    for (size_t i = 0; i < 2; ++i) {
        if (!find_program(managers[i], unused)) continue;
        snprintf(m->script_dirs[i], sizeof(m->script_dirs[i]), "%s/%s/scripts/" SCRIPT_FOLDER, base, managers[i]);
    }
    return true;
}

/* ---- thread ---- */

static void *worker_main(void *arg) {
    tr_nearby_menu_t *m = arg;
    tr_nearby_device_t devices[TR_NEARBY_DEVICES_MAX];
    struct timespec last = {0}; /* writing */
    pthread_mutex_lock(&m->mu);
    for (;;) {
        while (!m->stop && !m->dirty) pthread_cond_wait(&m->cond, &m->mu);
        if (m->stop) break;
        size_t count = m->count;
        memcpy(devices, m->devices, count * sizeof(devices[0]));
        m->dirty = false;
        pthread_mutex_unlock(&m->mu);
        bool all = write_menu(m, devices, count);
        struct timespec now;
        clock_gettime(CLOCK_MONOTONIC, &now);
        bool busy = last.tv_sec != 0 && now.tv_sec - last.tv_sec < 2 * BUSY_PAUSE_S;
        last = now;
        struct timespec until = now;
        until.tv_sec += busy || !all ? BUSY_PAUSE_S : PAUSE_S;
        pthread_mutex_lock(&m->mu);
        while (!m->stop && pthread_cond_timedwait(&m->cond, &m->mu, &until) != ETIMEDOUT) {
        }
        if (!all) m->dirty = true; /* the other host may be gone by now */
    }
    pthread_mutex_unlock(&m->mu);
    return NULL;
}

static void destroy(tr_nearby_menu_t *m) {
    pthread_cond_destroy(&m->cond);
    pthread_mutex_destroy(&m->mu);
    free(m);
}

tr_nearby_menu_t *tr_nearby_menu_start(const char *self, const char *ota_dir, uint16_t port) {
    bool installed;
    tr_nearby_menu_t *m = calloc(1, sizeof(*m));
    if (!m) return NULL;
    if (!find_command(self, ota_dir, m->command, &installed) || !is_plain(m->command) ||
        !find_folders(m, installed)) {
        free(m);
        return NULL;
    }
    m->port = port;
    pthread_mutex_init(&m->mu, NULL);
    pthread_condattr_t attr;
    pthread_condattr_init(&attr);
    pthread_condattr_setclock(&attr, CLOCK_MONOTONIC);
    pthread_cond_init(&m->cond, &attr);
    pthread_condattr_destroy(&attr);
    if (pthread_create(&m->worker, NULL, worker_main, m) == 0) return m;
    destroy(m);
    return NULL;
}

void tr_nearby_menu_stop(tr_nearby_menu_t *m) {
    if (!m) return;
    pthread_mutex_lock(&m->mu);
    m->stop = true;
    pthread_cond_broadcast(&m->cond);
    pthread_mutex_unlock(&m->mu);
    pthread_join(m->worker, NULL);
    remove_menu(m);
    destroy(m);
}

void tr_nearby_menu_update(tr_nearby_menu_t *m, const tr_nearby_device_t *devices, size_t count) {
    if (!m) return;
    if (count > TR_NEARBY_DEVICES_MAX) count = TR_NEARBY_DEVICES_MAX;
    pthread_mutex_lock(&m->mu);
    memcpy(m->devices, devices, count * sizeof(devices[0]));
    m->count = count;
    m->dirty = true;
    pthread_cond_broadcast(&m->cond);
    pthread_mutex_unlock(&m->mu);
}
