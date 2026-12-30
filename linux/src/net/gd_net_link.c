/* The meetings and the streams they make, and the bytes between a stream and its socket (R6). */
#define TR_NEARBY_INTERNAL
#define GD_NET_INTERNAL
#include "gd_net.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define MEETING_MS 13000
#define FLUSH_MS 5000

/* ---- links ---- */

void gd_net_link_drop(net_link_t *l) {
    if (l->stream) lo_stream_close(l->stream);
    l->stream = NULL;
    if (l->fd >= 0) close(l->fd);
    if (l->engine_fd >= 0) close(l->engine_fd);
    l->fd = l->engine_fd = -1;
    l->dead = true;
    l->used = l->meets > 0; /* a meeting still points here */
}

net_link_t *gd_net_link_new(struct gd_net *net, const uint8_t n[8], const char *id, bool knocker) {
    for (size_t i = 0; i < NET_LINKS; ++i) {
        net_link_t *l = &net->link[i];
        if (l->used) continue;
        l->net = net;
        l->used = true;
        l->knocker = knocker;
        l->handed = l->dead = l->answered = l->peer_many = l->want_way = l->way_relay = false;
        l->meets = l->ep_count = 0;
        l->has_found = false;
        memset(&l->found, 0, sizeof(l->found));
        l->stream = NULL;
        l->fd = l->engine_fd = -1;
        l->out_at = l->out_len = l->in_at = l->in_len = 0;
        l->made_ms = tr_nearby_now_ms();
        l->resend_ms = l->made_ms + NET_RESEND_MS;
        l->close_ms = l->way_ms = l->here_ms = 0;
        l->plain = false;
        memcpy(l->n, n, 8);
        snprintf(l->id, sizeof(l->id), "%s", id);
        l->name[0] = l->user[0] = '\0';
        return l;
    }
    return NULL;
}

static void stream_ended(void *user, lo_stream_t *s) {
    (void)s;
    ((net_link_t *)user)->dead = true;
}

/* A meeting ended: the first that found an address gets the stream (R6). */
static void met(void *user, const lo_addr_t *found) {
    net_link_t *l = user;
    l->meets--;
    if (l->dead) {
        l->used = l->meets > 0;
        return;
    }
    if (!found || l->stream) return;
    static const lo_stream_cb_t cb = {.ended = stream_ended};
    int pair[2];
    if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0, pair) != 0) return;
    l->stream = lo_net_stream(l->net->lo, found, l->n, &cb, l);
    if (!l->stream) {
        close(pair[0]);
        close(pair[1]);
        return;
    }
    l->fd = pair[0];
    l->engine_fd = pair[1];
    l->found = *found;
    l->has_found = true;
    l->handed = true;
    if (l->peer_many) lo_stream_ways(l->stream, l->ep, (size_t)l->ep_count);
    fprintf(stderr, "Internet: a device was met\n");
}

void gd_net_link_want_way(void *user, lo_stream_t *s) {
    struct gd_net *net = user;
    for (size_t i = 0; i < NET_LINKS; ++i) {
        net_link_t *l = &net->link[i];
        if (!l->used || l->dead || l->stream != s) continue;
        l->want_way = l->way_relay = true;
        l->way_ms = tr_nearby_now_ms() + 1000;
        gd_net_relay_other(net);
        return;
    }
}

void gd_net_link_moved(struct gd_net *net) {
    for (size_t i = 0; i < NET_LINKS; ++i) {
        const net_link_t *l = &net->link[i];
        if (l->used && l->stream && !l->dead && l->peer_many) lo_stream_ways(l->stream, NULL, 0);
    }
}

void gd_net_link_meet(struct gd_net *net, net_link_t *l, const lo_record_t *r) {
    gd_net_relay_allow_eps(net, r->ep, (size_t)r->ep_count);
    if (r->ep_count > 0) {
        l->ep_count = r->ep_count <= LO_EP_MAX ? r->ep_count : LO_EP_MAX;
        memcpy(l->ep, r->ep, (size_t)l->ep_count * sizeof(l->ep[0]));
    }
    if (l->stream && l->peer_many) lo_stream_ways(l->stream, l->ep, (size_t)l->ep_count);
    if (lo_net_meet(net->lo, l->n, r->ep, (size_t)r->ep_count, met, l)) l->meets++;
}

void gd_net_link_pump(struct gd_net *net, net_link_t *l, int64_t now) {
    (void)net;
    if (!l->used) return;
    if (!l->stream) {
        if (l->dead || (!l->meets && !l->here_ms && now - l->made_ms > MEETING_MS)) gd_net_link_drop(l);
        return;
    }
    if (l->dead || (l->close_ms && now >= l->close_ms)) {
        gd_net_link_drop(l);
        return;
    }
    bool moved = true;
    for (int round = 0; moved && round < 32; ++round) {
        moved = false;
        if (!l->out_len) {
            l->out_at = 0;
            l->out_len = lo_stream_recv(l->stream, l->out, NET_BUF);
        }
        if (l->out_len) {
            ssize_t w = send(l->fd, l->out + l->out_at, l->out_len, MSG_DONTWAIT | MSG_NOSIGNAL);
            if (w > 0) {
                l->out_at += (size_t)w;
                l->out_len -= (size_t)w;
                moved = true;
            } else if (w < 0 && errno != EAGAIN && errno != EINTR) {
                l->out_len = 0; /* nobody reads there any more */
            }
        }
        if (!l->in_len && !l->close_ms && lo_stream_want_write(l->stream)) {
            ssize_t r = recv(l->fd, l->in, NET_BUF, MSG_DONTWAIT);
            if (r > 0) {
                l->in_at = 0;
                l->in_len = (size_t)r;
            } else if (r == 0 || (errno != EAGAIN && errno != EINTR)) {
                l->close_ms = now + FLUSH_MS; /* what was taken is still to arrive */
            }
        }
        if (l->in_len) {
            size_t sent = lo_stream_send(l->stream, l->in + l->in_at, l->in_len);
            l->in_at += sent;
            l->in_len -= sent;
            moved = moved || sent > 0;
        }
    }
}

void gd_net_people_clear(struct gd_net *net) {
    for (size_t i = 0; i < NET_LINKS; ++i) {
        net->link[i].meets = 0; /* the object goes and calls nothing back */
        if (net->link[i].used) gd_net_link_drop(&net->link[i]);
    }
    for (size_t i = 0; i < NET_TARGETS; ++i) {
        net_target_t *t = &net->target[i];
        if (t->used && t->kind == NET_FIND && !t->found) t->found = -1;
        t->looking = false;
        t->lookup_ms = t->knock_ms = t->delay_ms = 0;
    }
    pthread_cond_broadcast(&net->cond);
}

bool gd_net_way(gd_net_t *net, const char *id, char addr[32], int64_t *since_ms) {
    if (!net || !id || !addr) return false;
    bool ok = false;
    pthread_mutex_lock(&net->mu);
    for (size_t i = 0; i < NET_LINKS; ++i) {
        const net_link_t *l = &net->link[i];
        if (!l->used || !l->stream || l->dead || strcmp(l->id, id) != 0) continue;
        if (l->has_found && l->found.port) {
            snprintf(addr, 32, "%u.%u.%u.%u:%u", l->found.ip[0], l->found.ip[1], l->found.ip[2], l->found.ip[3],
                     (unsigned)l->found.port);
            if (since_ms) *since_ms = l->made_ms;
            ok = true;
            break;
        }
    }
    pthread_mutex_unlock(&net->mu);
    return ok;
}

void gd_net_way_relay(gd_net_t *net, const char *id, char relay[16]) {
    if (relay) relay[0] = '\0';
    if (!net || !id || !relay) return;
    pthread_mutex_lock(&net->mu);
    for (size_t i = 0; i < NET_LINKS; ++i) {
        const net_link_t *l = &net->link[i];
        if (!l->used || !l->stream || l->dead || strcmp(l->id, id) != 0) continue;
        const char *w = gd_net_link_way(net, l);
        snprintf(relay, 16, "%s", strcmp(w, "relay443") == 0 ? "443" : strcmp(w, "relay") == 0 ? "udp" : "");
        break;
    }
    pthread_mutex_unlock(&net->mu);
}
