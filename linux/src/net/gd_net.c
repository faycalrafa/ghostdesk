/* The one thread with the UDP socket and the relays: on and off, its clock, and the hand-overs to the
 * engine and the chat. Off: no socket, no name lookup, no packet. */

#define TR_NEARBY_INTERNAL
#define GD_NET_INTERNAL
#include "gd_dir.h"
#include "gd_net.h"

#include "nearby/tr_reach.h"
#include "tr_settings.h"

#include <arpa/inet.h>
#include <errno.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <openssl/rand.h>
#include <openssl/x509.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#define UDP_PORT 7445
#define STUN_EVERY_MS 25000 /* also keeps the router's mapping */
#define PUBLISH_EVERY_MS (45 * 60 * 1000)
#define PUBLISH_AFTER_MS 5000
#define NODES_SAVE_MS (5 * 60 * 1000)
#define KNOCK_ITEM_MS 60000
#define OFFLINE_MS 15000
#define NAME_WAIT_MS 6000

static const char k_servers[] = "dht=router.bittorrent.com:6881,dht.transmissionbt.com:6881,"
                                "dht.libtorrent.org:25401;stun=stun.cloudflare.com:3478,stun.l.google.com:19302";

/* Only a test build reads other servers, and then never the real relays. */
const char *gd_net_test_servers(void) {
#if defined(GHOSTDESK_TEST_HOOKS) || defined(TR_NEARBY_TEST_HOOKS)
    return getenv("GHOSTDESK_TEST_NET");
#else
    return NULL;
#endif
}

void gd_net_wake(struct gd_net *net) { (void)eventfd_write(net->wake_fd, 1); }

/* ---- the socket and the object ---- */

static void op_send(void *user, const lo_addr_t *to, const uint8_t *data, size_t len) {
    struct gd_net *net = user;
    if (to->via == 0) gd_net_relay_udp_out(net, to);
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(to->port)};
    memcpy(&a.sin_addr, to->ip, 4);
    if (net->udp >= 0) (void)sendto(net->udp, data, len, MSG_DONTWAIT | MSG_NOSIGNAL, (struct sockaddr *)&a, sizeof(a));
}

void gd_net_random(void *user, uint8_t *out, size_t n) {
    (void)user;
    if (RAND_bytes(out, (int)n) != 1) memset(out, 0, n);
}

static int64_t op_time(void *user) {
    (void)user;
    return (int64_t)time(NULL);
}

static void op_outside(void *user, const lo_addr_t *addr) {
    struct gd_net *net = user;
    (void)addr;
    net->publish_ms = tr_nearby_now_ms() + PUBLISH_AFTER_MS;
    net->news = true;
    gd_net_link_moved(net);
    for (size_t i = 0; i < net->ws_count; ++i) gd_net_ws_check(net->ws[i]); /* a router that starts anew forgets them */
}

static bool open_udp(struct gd_net *net) {
    net->udp = socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (net->udp < 0) return false;
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(UDP_PORT)};
    if (bind(net->udp, (struct sockaddr *)&a, sizeof(a)) != 0) {
        a.sin_port = 0;
        (void)bind(net->udp, (struct sockaddr *)&a, sizeof(a));
    }
    socklen_t size = sizeof(a);
    net->port = getsockname(net->udp, (struct sockaddr *)&a, &size) == 0 ? ntohs(a.sin_port) : 0;
    return net->port != 0;
}

/* "dht=host:port,...;stun=host:port,..." */
static void start_servers(struct gd_net *net, const char *text) {
    char copy[1024], *rest = NULL;
    size_t at = 0;
    snprintf(copy, sizeof(copy), "%s", text);
    for (char *group = strtok_r(copy, ";", &rest); group; group = strtok_r(NULL, ";", &rest)) {
        bool stun = strncmp(group, "stun=", 5) == 0;
        char *inner = NULL, *list = strchr(group, '=');
        for (char *one = list ? strtok_r(list + 1, ",", &inner) : NULL; one && at < NET_SERVERS;
             one = strtok_r(NULL, ",", &inner)) {
            char *colon = strrchr(one, ':');
            if (!colon) continue;
            *colon = '\0';
            net->server[at].stun = stun;
            net->server[at++].name = gd_net_name_start(one, (uint16_t)atoi(colon + 1));
        }
    }
}

/* ---- on and off ---- */

void gd_net_deactivate(struct gd_net *net) {
    if (!net->active) return;
    gd_net_save_nodes(net);
    gd_net_people_clear(net);
    gd_net_relay_stop(net);
    for (size_t i = 0; i < net->ws_count; ++i) gd_net_ws_free(net->ws[i]);
    net->ws_count = 0;
    for (size_t i = 0; i < NET_SERVERS; ++i) {
        gd_net_name_drop(net->server[i].name);
        net->server[i].name = NULL;
    }
    lo_net_free(net->lo);
    net->lo = NULL;
    if (net->udp >= 0) close(net->udp);
    net->udp = -1;
    for (size_t i = 0; i < NET_QUEUE; ++i) {
        free(net->outbox[i].data);
        net->outbox[i] = (net_item_t){0};
    }
    net->active = false;
    net->news = true;
    fprintf(stderr, "Internet: off\n");
}

static void activate(struct gd_net *net) {
    const char *test = gd_net_test_servers();
    const lo_net_ops_t ops = {.send = op_send, .random = gd_net_random, .unix_time = op_time, .outside = op_outside,
                              .user = net, .local_ok = test != NULL, .relay = gd_net_relay_event,
                              .tunnel = gd_net_relay_tunnel_out, .want_way = gd_net_link_want_way};
    if (!open_udp(net) || !(net->lo = lo_net_new(&ops))) {
        if (net->udp >= 0) close(net->udp);
        net->udp = -1;
        return;
    }
    int64_t now = tr_nearby_now_ms();
    net->since_ms = now;
    net->stun_ms = net->net_ms = net->people_ms = net->sources_ms = 0;
    net->knock_item_ms = now + 5000;
    net->publish_ms = now + PUBLISH_AFTER_MS;
    net->nodes_ms = now + NODES_SAVE_MS;
    net->local_count = 0;
    start_servers(net, test ? test : k_servers);
    gd_net_load_nodes(net);
    size_t count = gd_net_relay_count(net);
    for (size_t i = 0; i < count && net->ws_count < NET_RELAYS; ++i) {
        gd_net_ws_t *w = gd_net_ws_new(gd_net_relay(net, i), gd_net_relay_message, net);
        if (w) net->ws[net->ws_count++] = w;
    }
    net->active = true;
    net->news = true;
    fprintf(stderr, "Internet: on\n");
}

/* Follows the switch and the account: a new username starts over. */
static void settle(struct gd_net *net) {
    char user[TR_NEARBY_USER_CAP] = "";
    if (net->on) tr_nearby_trust_user(net->trust, user);
    if (strcmp(user, net->own_user) != 0) {
        gd_net_deactivate(net);
        lo_wipe(&net->own, sizeof(net->own));
        snprintf(net->own_user, sizeof(net->own_user), "%s", user);
        if (user[0] && !gd_net_keys(user, net->n->identity.id, &net->own)) net->own_user[0] = '\0';
    }
    if (!net->on || !net->own_user[0]) gd_net_deactivate(net);
    else if (!net->active) activate(net);
}

/* ---- the clock ---- */

static void addresses(struct gd_net *net) {
    uint32_t found[4];
    size_t count = 0;
    struct ifaddrs *list = NULL;
    if (getifaddrs(&list) != 0) return;
    for (const struct ifaddrs *i = list; i && count < 4; i = i->ifa_next) {
        if (!i->ifa_addr || i->ifa_addr->sa_family != AF_INET || !(i->ifa_flags & IFF_UP) ||
            (i->ifa_flags & IFF_LOOPBACK)) {
            continue;
        }
        found[count++] = ((const struct sockaddr_in *)(const void *)i->ifa_addr)->sin_addr.s_addr;
    }
    freeifaddrs(list);
    if (count == net->local_count && memcmp(found, net->local, count * sizeof(found[0])) == 0) return;
    bool first = !net->local_count;
    net->local_count = count;
    memcpy(net->local, found, count * sizeof(found[0]));
    if (first) return;
    net->stun_ms = 0; /* another network */
    net->publish_ms = tr_nearby_now_ms() + PUBLISH_AFTER_MS;
    for (size_t i = 0; i < NET_TARGETS; ++i) net->target[i].lookup_ms = net->target[i].knock_ms = 0;
    for (size_t i = 0; i < net->ws_count; ++i) gd_net_ws_again(net->ws[i]);
    gd_net_relay_net_changed(net);
    gd_dir_network_changed(net->dir);
}

static void take_servers(struct gd_net *net) {
    for (size_t i = 0; i < NET_SERVERS; ++i) {
        struct sockaddr_in a;
        if (!net->server[i].name) continue;
        int got = gd_net_name_get(net->server[i].name, &a);
        if (!got) continue;
        if (got > 0) {
            lo_addr_t addr = {.port = ntohs(a.sin_port)};
            memcpy(addr.ip, &a.sin_addr, 4);
            if (net->server[i].stun) {
                lo_net_stun_server(net->lo, &addr);
                net->stun_ms = 0;
            } else {
                lo_net_dht_add(net->lo, &addr);
                lo_net_dht_ping(net->lo, &addr);
            }
        }
        gd_net_name_drop(net->server[i].name);
        net->server[i].name = NULL;
    }
}

int gd_net_state_of(struct gd_net *net, int64_t now) {
    if (!net->on) return 0;
    if (!net->active) return 3;
    lo_addr_t a;
    bool there = lo_net_outside(net->lo, &a) || lo_net_dht_good(net->lo, &a, 1);
    for (size_t i = 0; i < net->ws_count; ++i) there = there || gd_net_ws_open(net->ws[i]);
    return there ? 2 : now - net->since_ms < OFFLINE_MS ? 1 : 3;
}

static void tick(struct gd_net *net, int64_t now) {
    if (now >= net->net_ms) {
        net->net_ms = now + 3000;
        addresses(net);
    }
    take_servers(net);
    if (now >= net->stun_ms) {
        net->stun_ms = now + STUN_EVERY_MS;
        lo_net_stun_ask(net->lo);
    }
    gd_net_people_tick(net, now);
    if (now >= net->publish_ms) {
        net->publish_ms = now + PUBLISH_EVERY_MS;
        gd_net_publish(net);
    }
    if (now >= net->knock_item_ms) {
        net->knock_item_ms = now + KNOCK_ITEM_MS;
        (void)lo_net_dht_get(net->lo, net->own.sign_public, "knock", gd_net_knock_item, net);
    }
    if (now >= net->nodes_ms) {
        net->nodes_ms = now + NODES_SAVE_MS;
        gd_net_save_nodes(net);
    }
    gd_net_send_outbox(net, now);
    gd_net_relay_tick(net, now);
}

/* ---- what leaves the lock ---- */

static void say_done(struct gd_net *net, const char (*writers)[TR_NEARBY_ID_LEN + 1], size_t count, const char *done) {
    tr_nearby_device_t list[TR_NEARBY_DEVICES_MAX];
    size_t listed = tr_nearby_devices(net->n, list, TR_NEARBY_DEVICES_MAX);
    for (size_t i = 0; i < count; ++i) { /* a channel tells it itself */
        for (size_t k = 0; k < listed; ++k) {
            if (strcmp(list[k].id, writers[i]) == 0) return;
        }
    }
    size_t len = strlen(done);
    uint8_t *plain = malloc(len + 1);
    if (!plain) return;
    plain[0] = 'D';
    memcpy(plain + 1, done, len);
    (void)gd_net_post_devices(net, writers, count, plain, len + 1);
    free(plain);
}

/* The hand-overs to the engine and the chat, and the word that the state changed. */
static void deferred(struct gd_net *net) {
    struct {
        net_link_t *l;
        int fd;
        bool knocker;
        char id[TR_NEARBY_ID_LEN + 1], name[64], user[TR_NEARBY_USER_CAP];
    } hand[NET_LINKS];
    size_t hands = 0;
    net_item_t in[NET_QUEUE];
    size_t ins = 0;
    pthread_mutex_lock(&net->mu);
    for (size_t i = 0; i < NET_LINKS; ++i) {
        net_link_t *l = &net->link[i];
        if (!l->used || l->engine_fd < 0) continue;
        /* The answer names it: a knocker waits a little for it before the device is listed. */
        if (l->knocker && !l->answered && tr_nearby_now_ms() - l->made_ms < NAME_WAIT_MS) continue;
        hand[hands].l = l;
        hand[hands].fd = l->engine_fd;
        hand[hands].knocker = l->knocker;
        memcpy(hand[hands].id, l->id, sizeof(l->id));
        snprintf(hand[hands].name, sizeof(hand[hands].name), "%.63s", l->name[0] ? l->name : l->user);
        memcpy(hand[hands++].user, l->user, sizeof(l->user));
        l->engine_fd = -1;
    }
    for (size_t i = 0; i < NET_QUEUE; ++i) {
        if (!net->inbox[i].kind) continue;
        in[ins++] = net->inbox[i];
        net->inbox[i] = (net_item_t){0};
    }
    bool news = net->news;
    net->news = false;
    gd_net_mail_fn mail = net->mail;
    gd_net_done_fn done = net->done;
    void *user = net->hook_user;
    pthread_mutex_unlock(&net->mu);
    for (size_t i = 0; i < hands; ++i) {
        if (hand[i].knocker) {
            tr_reach_peer_t peer = {0};
            memcpy(peer.id, hand[i].id, sizeof(peer.id));
            snprintf(peer.name, sizeof(peer.name), "%s", hand[i].name);
            snprintf(peer.user, sizeof(peer.user), "%s", hand[i].user);
            snprintf(peer.type, sizeof(peer.type), "desktop");
            (void)tr_reach_link(net->n, &peer, hand[i].fd); /* closes it when it cannot */
        } else if (!tr_nearby_accept_conn(net->n, hand[i].fd, tr_nearby_reach_key(hand[i].id))) {
            close(hand[i].fd);
        }
        news = true;
    }
    for (size_t i = 0; i < ins; ++i) {
        if (in[i].kind == 'J' && mail) {
            char writers[GD_NET_WRITERS_MAX][TR_NEARBY_ID_LEN + 1];
            size_t count = 0;
            tr_jb_t jb;
            tr_jb_init(&jb, 512);
            bool taken = mail(user, in[i].job, in[i].data, in[i].len, writers, &count, &jb);
            char *json = tr_jb_take(&jb, NULL);
            if (taken && json && count) say_done(net, (const char (*)[TR_NEARBY_ID_LEN + 1])writers, count, json);
            free(json);
        } else if (in[i].kind == 'D' && done) {
            tr_jv_t *v = tr_json_parse((const char *)in[i].data, in[i].len);
            if (v) done(user, v);
            tr_json_free(v);
        }
        free(in[i].data);
    }
    if (news && net->changed) net->changed(net->user);
}

/* ---- the thread ---- */

void *gd_net_main(void *arg) {
    struct gd_net *net = arg;
    tr_nearby_t *engine = net->n;
    uint8_t *packet = malloc(2048);
    while (packet) {
        struct pollfd p[4 + NET_RELAYS + NET_LINKS] = {{.fd = engine->stop_fd, .events = POLLIN},
                                                        {.fd = net->wake_fd, .events = POLLIN}};
        int timeout = -1; /* off: only the switch wakes it */
        pthread_mutex_lock(&net->mu);
        settle(net);
        int64_t now = tr_nearby_now_ms();
        if (net->active) {
            tick(net, now);
            for (size_t i = 0; i < NET_LINKS; ++i) gd_net_link_pump(net, &net->link[i], now);
            int64_t next = lo_net_tick(net->lo, now);
            timeout = gd_net_relay_pending(net) ? 0 : next - now > 200 ? 200 : (int)(next - now);
        } else if (net->on) {
            timeout = 2000; /* waits for an account */
        }
        p[2] = (struct pollfd){.fd = net->udp, .events = POLLIN};
        gd_net_relay_poll(net, &p[3]);
        for (size_t i = 0; i < NET_RELAYS; ++i) {
            if (i < net->ws_count) gd_net_ws_poll(net->ws[i], &p[4 + i]);
            else p[4 + i].fd = -1;
        }
        for (size_t i = 0; i < NET_LINKS; ++i) {
            const net_link_t *l = &net->link[i];
            struct pollfd *q = &p[4 + NET_RELAYS + i];
            *q = (struct pollfd){.fd = l->used && l->stream && !l->close_ms ? l->fd : -1};
            if (q->fd < 0) continue;
            if (!l->in_len && lo_stream_want_write(l->stream)) q->events |= POLLIN;
            if (l->out_len) q->events |= POLLOUT;
            if (!q->events) q->fd = -1;
        }
        int state = gd_net_state_of(net, now);
        net->news = net->news || state != net->state;
        net->state = state;
        pthread_mutex_unlock(&net->mu);
        deferred(net);
        (void)poll(p, 4 + NET_RELAYS + NET_LINKS, timeout);
        if (p[0].revents) break;
        if (p[1].revents) {
            eventfd_t drained;
            (void)eventfd_read(net->wake_fd, &drained);
        }
        pthread_mutex_lock(&net->mu);
        now = tr_nearby_now_ms();
        for (int i = 0; net->active && i < 256; ++i) {
            struct sockaddr_in a;
            socklen_t size = sizeof(a);
            ssize_t n = recvfrom(net->udp, packet, 2048, MSG_DONTWAIT, (struct sockaddr *)&a, &size);
            if (n <= 0) break;
            lo_addr_t from = {.port = ntohs(a.sin_port)};
            memcpy(from.ip, &a.sin_addr, 4);
            gd_net_relay_udp_in(net, &from);
            lo_net_input(net->lo, packet, (size_t)n, &from, now);
        }
        if (net->active && net->on) gd_net_relay_step(net, p[3].revents, now);
        for (size_t i = 0; net->active && net->on && i < net->ws_count; ++i) {
            gd_net_ws_step(net->ws[i], p[4 + i].revents, now);
        }
        pthread_mutex_unlock(&net->mu);
    }
    free(packet);
    pthread_mutex_lock(&net->mu);
    gd_net_deactivate(net);
    pthread_cond_broadcast(&net->cond);
    pthread_mutex_unlock(&net->mu);
    tr_nearby_worker_done(engine);
    return NULL;
}
