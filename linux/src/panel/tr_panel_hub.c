#include "tr_panel_hub.h"
#include "tr_panel_nearby.h"
#include "tr_panel_peer_actions.h"
#include "tr_json.h"

#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

struct tr_panel_hub_job {
    pthread_t thread;
    atomic_bool done;
    uint16_t port;
    int wake_fd;
    char device[33];
    char url[160]; /* empty when no ticket came; carries the permission */
};

static void *worker(void *arg) {
    struct tr_panel_hub_job *job = arg;
    char resp[1024];
    const char *body = NULL;
    size_t len = 0;
    int status = 0;
    if (job->port && tr_panel_local_http_request(job->port, "POST", "/api/hub/ticket", "{}", 1500, resp, sizeof(resp),
                                                 &body, &len, &status) && status == 200) {
        tr_jv_t *root = tr_json_parse(body, len);
        const char *ticket = tr_jv_str(tr_jv_get(root, "ticket"), "");
        if (strlen(ticket) == 64 && strspn(ticket, "0123456789abcdef") == 64) {
            snprintf(job->url, sizeof(job->url), "http://127.0.0.1:%u/hub/enter/%s#device=%s", (unsigned)job->port,
                     ticket, job->device);
        }
        tr_json_free(root);
    }
    explicit_bzero(resp, sizeof(resp));
    int wake_fd = job->wake_fd;
    atomic_store(&job->done, true);
    uint64_t one = 1;
    if (wake_fd >= 0 && write(wake_fd, &one, sizeof(one)) < 0) { /* the panel looks again on its own */ }
    return NULL;
}

void tr_panel_hub_open(tr_wl_panel_t *p, const char *device_id) {
    if (p->hub_job) return;
    struct tr_panel_hub_job *job = calloc(1, sizeof(*job));
    if (job) {
        job->port = p->state.host_running ? p->state.host_port : 0;
        job->wake_fd = p->wake_evfd;
        snprintf(job->device, sizeof(job->device), "%s", device_id);
        if (pthread_create(&job->thread, NULL, worker, job) == 0) {
            p->hub_job = job;
            return;
        }
        free(job);
    }
    tr_panel_show_toast(p, "The page could not be opened.", 4000);
}

static void end(tr_wl_panel_t *p, bool open) {
    struct tr_panel_hub_job *job = p->hub_job;
    pthread_join(job->thread, NULL);
    p->hub_job = NULL;
    if (open && job->url[0]) {
        launch_peer_url(job->url);
    } else if (open) {
        tr_panel_show_toast(p, "The page could not be opened.", 4000);
    }
    explicit_bzero(job, sizeof(*job));
    free(job);
}

void tr_panel_hub_poll(tr_wl_panel_t *p) {
    if (p->hub_job && atomic_load(&p->hub_job->done)) end(p, true);
}

void tr_panel_hub_stop(tr_wl_panel_t *p) {
    if (p->hub_job) end(p, false);
}
