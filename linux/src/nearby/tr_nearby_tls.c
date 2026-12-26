#include "tr_nearby_tls.h"

#include "tr_nearby_wire.h"

#include <arpa/inet.h>
#include <errno.h>
#include <limits.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include <openssl/err.h>
#include <openssl/sslerr.h>

#define LINGER_MS 2000
#define BARREN_MAX 100

int64_t tr_nearby_now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* Any certificate will do: TLS still proves that the peer holds its key, and the
 * id derived from the certificate is what gets compared and shown. */
static int accept_any(X509_STORE_CTX *store, void *arg) {
    (void)arg;
    X509_STORE_CTX_set_error(store, X509_V_OK);
    return 1;
}

SSL_CTX *tr_nearby_tls_context(const tr_nearby_identity_t *identity) {
    SSL_CTX *ctx = SSL_CTX_new(TLS_method());
    if (!ctx) return NULL;
    SSL_CTX_set_verify(ctx, SSL_VERIFY_PEER | SSL_VERIFY_FAIL_IF_NO_PEER_CERT, NULL);
    SSL_CTX_set_cert_verify_callback(ctx, accept_any, NULL);
    SSL_CTX_set_session_cache_mode(ctx, SSL_SESS_CACHE_OFF);
    SSL_CTX_set_options(ctx, SSL_OP_NO_TICKET | SSL_OP_NO_RENEGOTIATION);
    SSL_CTX_set_mode(ctx, SSL_MODE_ENABLE_PARTIAL_WRITE | SSL_MODE_ACCEPT_MOVING_WRITE_BUFFER);
    /* Otherwise one read would go on for as long as records without data arrive. */
    SSL_CTX_clear_mode(ctx, SSL_MODE_AUTO_RETRY);
    if (SSL_CTX_set_min_proto_version(ctx, TLS1_2_VERSION) != 1 ||
        SSL_CTX_set_num_tickets(ctx, 0) != 1 ||
        SSL_CTX_use_certificate(ctx, identity->cert) != 1 ||
        SSL_CTX_use_PrivateKey(ctx, identity->key) != 1) {
        SSL_CTX_free(ctx);
        ERR_clear_error();
        return NULL;
    }
    return ctx;
}

tr_nearby_io_t tr_nearby_tls_wait(tr_nearby_tls_t *t, short events, int extra_fd,
                                  int64_t deadline) {
    struct pollfd p[4] = {
        {.fd = t->stop_fd[0], .events = POLLIN},
        {.fd = t->stop_fd[1], .events = POLLIN},
        {.fd = extra_fd, .events = POLLIN},
        {.fd = t->fd, .events = events},
    };
    for (;;) {
        int64_t left = deadline - tr_nearby_now_ms();
        if (left < 0) left = 0;
        int rc = poll(p, 4, left > INT_MAX ? INT_MAX : (int)left);
        if (rc < 0 && errno != EINTR) return TR_NEARBY_IO_LOST;
        if (rc < 0) continue;
        if (p[0].revents || p[1].revents) return TR_NEARBY_IO_STOPPED;
        if (p[2].revents) return TR_NEARBY_IO_WOKEN;
        /* Checked even when data is ready, so a trickle cannot outlive the deadline. */
        if (left == 0) return TR_NEARBY_IO_TIMEOUT;
        if (p[3].revents) return TR_NEARBY_IO_OK;
    }
}

static bool stopped(const tr_nearby_tls_t *t) {
    struct pollfd p[2] = {{.fd = t->stop_fd[0], .events = POLLIN},
                          {.fd = t->stop_fd[1], .events = POLLIN}};
    return poll(p, 2, 0) > 0;
}

tr_nearby_io_t tr_nearby_tcp_connect(tr_nearby_tls_t *out, const char *ip, uint16_t port,
                                     int64_t deadline) {
    out->fd = -1;
    out->ssl = NULL;
    out->broken = false;
    struct sockaddr_in sa = {.sin_family = AF_INET, .sin_port = htons(port)};
    if (!ip || port == 0 || inet_pton(AF_INET, ip, &sa.sin_addr) != 1) return TR_NEARBY_IO_LOST;
    out->fd = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (out->fd < 0) return TR_NEARBY_IO_LOST;

    tr_nearby_io_t io = TR_NEARBY_IO_OK;
    if (connect(out->fd, (const struct sockaddr *)&sa, sizeof(sa)) != 0) {
        io = (errno == EINPROGRESS || errno == EINTR)
                 ? tr_nearby_tls_wait(out, POLLOUT, -1, deadline)
                 : TR_NEARBY_IO_LOST;
        int err = 0;
        socklen_t len = sizeof(err);
        if (io == TR_NEARBY_IO_OK &&
            (getsockopt(out->fd, SOL_SOCKET, SO_ERROR, &err, &len) != 0 || err != 0)) {
            io = TR_NEARBY_IO_LOST;
        }
    }
    if (io != TR_NEARBY_IO_OK) {
        close(out->fd);
        out->fd = -1;
    }
    return io;
}

#ifndef TR_NEARBY_TLS_NO_WEAK_BLE
__attribute__((weak)) tr_nearby_io_t tr_ble_connect(tr_nearby_tls_t *out,
                                                    const tr_nearby_bt_addr_t *bt,
                                                    int64_t deadline) {
    (void)bt;
    (void)deadline;
    if (out) {
        out->fd = -1;
        out->ssl = NULL;
        out->broken = false;
    }
    return TR_NEARBY_IO_LOST;
}
#endif

tr_nearby_io_t tr_nearby_dial(tr_nearby_tls_t *out, int kind, const tr_nearby_route_t *route,
                              int64_t deadline) {
    if (!out || !route) return TR_NEARBY_IO_LOST;
    if (kind == TR_NEARBY_BLUETOOTH) return tr_ble_connect(out, &route->bt, deadline);
    if (kind == TR_NEARBY_LAN || kind == TR_NEARBY_DIRECT || kind == TR_NEARBY_TAILNET) {
        return tr_nearby_tcp_connect(out, route->ip, route->port, deadline);
    }
    return TR_NEARBY_IO_LOST;
}

/* What an unsuccessful OpenSSL call means when it does not ask to wait. */
static tr_nearby_io_t ended(tr_nearby_tls_t *t, int err) {
    if (err == SSL_ERROR_ZERO_RETURN) return TR_NEARBY_IO_CLOSED;
    t->broken = true;
    return ERR_GET_REASON(ERR_peek_error()) == SSL_R_UNEXPECTED_EOF_WHILE_READING
               ? TR_NEARBY_IO_CUT
               : TR_NEARBY_IO_LOST;
}

/* Counts reads that took something from the peer and gave nothing. A peer that
 * waits sends nothing at all, so many in a row are an attempt to keep us busy.
 * A read that has to write first also counts: only such a peer makes it do so. */
static bool too_barren(tr_nearby_tls_t *t, int rc, uint64_t taken_before) {
    if (rc == 1) {
        t->barren = 0;
        return false;
    }
    if (BIO_number_read(SSL_get_rbio(t->ssl)) != taken_before ||
        SSL_get_error(t->ssl, rc) == SSL_ERROR_WANT_WRITE) {
        t->barren++;
    }
    if (t->barren < BARREN_MAX) return false;
    t->broken = true; /* closes without waiting for the rest */
    return true;
}

/* After an unsuccessful OpenSSL call: OK means "call it again now". */
static tr_nearby_io_t settle(tr_nearby_tls_t *t, int rc, int64_t deadline) {
    int err = SSL_get_error(t->ssl, rc);
    switch (err) {
    case SSL_ERROR_WANT_READ:
        return tr_nearby_tls_wait(t, POLLIN, -1, deadline);
    case SSL_ERROR_WANT_WRITE:
        return tr_nearby_tls_wait(t, POLLOUT, -1, deadline);
    default:
        return ended(t, err);
    }
}

tr_nearby_io_t tr_nearby_tls_handshake(tr_nearby_tls_t *t, SSL_CTX *ctx, bool server,
                                       int64_t deadline) {
    int one = 1;
    (void)setsockopt(t->fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
    t->broken = false;
    t->barren = 0;
    t->ssl = SSL_new(ctx);
    if (!t->ssl || SSL_set_fd(t->ssl, t->fd) != 1) return TR_NEARBY_IO_LOST;
    if (server) {
        SSL_set_accept_state(t->ssl);
    } else {
        SSL_set_connect_state(t->ssl);
    }
    for (;;) {
        ERR_clear_error();
        int rc = SSL_do_handshake(t->ssl);
        if (rc == 1) return TR_NEARBY_IO_OK;
        tr_nearby_io_t io = settle(t, rc, deadline);
        if (io != TR_NEARBY_IO_OK) return io;
    }
}

bool tr_nearby_tls_peer_id(const tr_nearby_tls_t *t, char out[TR_NEARBY_ID_LEN + 1]) {
    X509 *cert = SSL_get1_peer_certificate(t->ssl);
    bool ok = tr_nearby_id_from_cert(cert, out);
    X509_free(cert);
    return ok;
}

tr_nearby_io_t tr_nearby_tls_read(tr_nearby_tls_t *t, void *buf, size_t cap, size_t *got,
                                  int64_t deadline) {
    *got = 0;
    if (t->broken) return TR_NEARBY_IO_LOST;
    for (;;) {
        /* A fast peer never makes us wait, so stops are checked here too. */
        if (stopped(t)) return TR_NEARBY_IO_STOPPED;
        ERR_clear_error();
        uint64_t taken = BIO_number_read(SSL_get_rbio(t->ssl));
        int rc = SSL_read_ex(t->ssl, buf, cap, got);
        if (too_barren(t, rc, taken)) return TR_NEARBY_IO_LOST;
        if (rc == 1) return TR_NEARBY_IO_OK;
        tr_nearby_io_t io = settle(t, rc, deadline);
        if (io != TR_NEARBY_IO_OK) return io;
    }
}

tr_nearby_io_t tr_nearby_tls_write(tr_nearby_tls_t *t, const void *buf, size_t len, int idle_ms) {
    if (t->broken) return TR_NEARBY_IO_LOST;
    const unsigned char *p = buf;
    int64_t deadline = tr_nearby_now_ms() + idle_ms;
    while (len > 0) {
        if (stopped(t)) return TR_NEARBY_IO_STOPPED;
        ERR_clear_error();
        size_t n = 0;
        int rc = SSL_write_ex(t->ssl, p, len, &n);
        if (rc == 1) {
            p += n;
            len -= n;
            deadline = tr_nearby_now_ms() + idle_ms;
            continue;
        }
        tr_nearby_io_t io = settle(t, rc, deadline);
        if (io != TR_NEARBY_IO_OK) return io;
    }
    return TR_NEARBY_IO_OK;
}

tr_nearby_io_t tr_nearby_tls_peek(tr_nearby_tls_t *t) {
    if (t->broken) return TR_NEARBY_IO_LOST;
    ERR_clear_error();
    char byte;
    size_t n = 0;
    uint64_t taken = BIO_number_read(SSL_get_rbio(t->ssl));
    int rc = SSL_peek_ex(t->ssl, &byte, 1, &n);
    if (too_barren(t, rc, taken)) return TR_NEARBY_IO_LOST;
    if (rc == 1) return TR_NEARBY_IO_OK;
    int err = SSL_get_error(t->ssl, rc);
    if (err == SSL_ERROR_WANT_READ || err == SSL_ERROR_WANT_WRITE) return TR_NEARBY_IO_TIMEOUT;
    return ended(t, err);
}

static tr_nearby_io_t read_exact(tr_nearby_tls_t *t, void *buf, size_t len, int64_t deadline) {
    size_t have = 0;
    while (have < len) {
        size_t n = 0;
        tr_nearby_io_t io = tr_nearby_tls_read(t, (char *)buf + have, len - have, &n, deadline);
        if (io != TR_NEARBY_IO_OK) return io;
        have += n;
        if (tr_nearby_now_ms() > deadline) return TR_NEARBY_IO_TIMEOUT;
    }
    return TR_NEARBY_IO_OK;
}

tr_nearby_io_t tr_nearby_frame_read(tr_nearby_tls_t *t, char **out, size_t *len,
                                    int64_t deadline) {
    *out = NULL;
    *len = 0;
    uint32_t be = 0;
    tr_nearby_io_t io = read_exact(t, &be, sizeof(be), deadline);
    if (io != TR_NEARBY_IO_OK) return io;
    uint32_t n = ntohl(be);
    if (n == 0 || n > TR_NEARBY_FRAME_MAX) return TR_NEARBY_IO_BAD;
    char *json = malloc((size_t)n + 1);
    if (!json) return TR_NEARBY_IO_LOST;
    io = read_exact(t, json, n, deadline);
    if (io != TR_NEARBY_IO_OK) {
        free(json);
        return io;
    }
    json[n] = '\0';
    *out = json;
    *len = n;
    return TR_NEARBY_IO_OK;
}

tr_nearby_io_t tr_nearby_frame_write(tr_nearby_tls_t *t, char *json, int idle_ms) {
    size_t n = json ? strlen(json) : 0;
    char *frame = (n > 0 && n <= TR_NEARBY_FRAME_MAX) ? malloc(n + 4) : NULL;
    tr_nearby_io_t io = TR_NEARBY_IO_LOST;
    if (frame) {
        uint32_t be = htonl((uint32_t)n);
        memcpy(frame, &be, 4);
        memcpy(frame + 4, json, n);
        io = tr_nearby_tls_write(t, frame, n + 4, idle_ms);
    }
    free(frame);
    free(json);
    return io;
}

void tr_nearby_tls_close(tr_nearby_tls_t *t, bool linger) {
    if (t->ssl) {
        if (!t->broken && SSL_is_init_finished(t->ssl)) (void)SSL_shutdown(t->ssl);
        SSL_free(t->ssl);
        t->ssl = NULL;
        ERR_clear_error();
    }
    if (t->fd < 0) return;
    if (linger && !t->broken && shutdown(t->fd, SHUT_WR) == 0) {
        int64_t deadline = tr_nearby_now_ms() + LINGER_MS;
        char sink[16384];
        while (tr_nearby_tls_wait(t, POLLIN, -1, deadline) == TR_NEARBY_IO_OK) {
            ssize_t n = recv(t->fd, sink, sizeof(sink), 0);
            if (n == 0 || (n < 0 && errno != EAGAIN && errno != EINTR)) break;
        }
    }
    close(t->fd);
    t->fd = -1;
}
