#include "test_nearby_util.h"

#include <arpa/inet.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>

void raw_identity(raw_t *r, const char *key) {
    memset(r, 0, sizeof(*r));
    assert(tr_nearby_identity_load(in_root(key), &r->identity));
    assert((r->ctx = tr_nearby_tls_context(&r->identity)));
    r->t.fd = r->t.stop_fd[0] = r->t.stop_fd[1] = -1;
}

int64_t soon(void) { return tr_nearby_now_ms() + 20000; }

int connect_from(int host) {
    struct sockaddr_in from = {.sin_family = AF_INET}, to = from;
    from.sin_addr.s_addr = htonl(INADDR_LOOPBACK - 1 + (uint32_t)host);
    to.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    to.sin_port = htons(tr_nearby_port(B));
    int fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    assert(fd >= 0 && bind(fd, (const struct sockaddr *)&from, sizeof(from)) == 0 &&
           connect(fd, (const struct sockaddr *)&to, sizeof(to)) == 0 &&
           fcntl(fd, F_SETFL, O_NONBLOCK) == 0);
    return fd;
}

void raw_offer_from(raw_t *r, int host, const char *key, const char *files) {
    raw_identity(r, key);
    r->t.fd = connect_from(host);
    OK(tr_nearby_tls_handshake(&r->t, r->ctx, false, soon()));
    if (files) raw_ask(r, files);
}

void raw_ask(raw_t *r, const char *files) {
    char json[2048];
    snprintf(json, sizeof(json),
             "{\"v\":1,\"type\":\"offer\",\"name\":\"raw\",\"device\":\"phone\",\"files\":%s}", files);
    OK(tr_nearby_frame_write(&r->t, strdup(json), 5000));
}

void raw_offer(raw_t *r, const char *key, const char *files) { raw_offer_from(r, 1, key, files); }

void raw_bytes(raw_t *r, const char *bytes, size_t len) {
    OK(tr_nearby_tls_write(&r->t, bytes, len, 5000));
}

void raw_expect(raw_t *r, const char *type, const char *reason) {
    char *json = NULL;
    size_t len = 0;
    tr_nearby_reply_t reply;
    OK(tr_nearby_frame_read(&r->t, &json, &len, soon()));
    assert(tr_nearby_reply_parse(json, len, &reply));
    free(json);
    assert(strcmp(reply.type, type) == 0 && strcmp(reply.reason, reason) == 0);
}

void raw_close(raw_t *r) {
    tr_nearby_tls_close(&r->t, false);
    SSL_CTX_free(r->ctx);
    tr_nearby_identity_free(&r->identity);
}

/* An offer that is turned away without asking anyone. */
static void raw_refused(const char *key, const char *files, const char *reason) {
    raw_t r;
    raw_offer(&r, key, files);
    if (!files) raw_bytes(&r, "\xFF\xFF\xFF\xFF", 4);
    raw_expect(&r, "refuse", reason);
    raw_close(&r);
}

void raw_accepted(raw_t *r, const char *files) {
    raw_offer(r, "raw", files);
    WAIT(waiting() > 0);
    assert(tr_nearby_answer(B, g_in, true));
    raw_expect(r, "accept", "");
}

/* ---- cases ---- */

void test_wrong_size(void) {
    begin(0);
    raw_t r;
    const char *three = "[{\"name\":\"one\",\"size\":3}]";
    /* Too few bytes; the complete first file stays. */
    raw_accepted(&r, "[{\"name\":\"one\",\"size\":3},{\"name\":\"two\",\"size\":9}]");
    raw_bytes(&r, "abcdefg", 7);
    raw_close(&r);
    ends(B, TR_NEARBY_FAILED, "size");
    assert(clean_downloads() == 1);
    raw_accepted(&r, three); /* too many */
    raw_bytes(&r, "abcd", 4);
    raw_expect(&r, "error", "size");
    raw_close(&r);
    ends(B, TR_NEARBY_FAILED, "size");
    raw_accepted(&r, three); /* connection reset */
    raw_bytes(&r, "ab", 2);
    struct linger reset = {.l_onoff = 1};
    assert(setsockopt(r.t.fd, SOL_SOCKET, SO_LINGER, &reset, sizeof(reset)) == 0);
    r.t.broken = true;
    raw_close(&r);
    ends(B, TR_NEARBY_FAILED, "connection");
    raw_offer(&r, "raw", three); /* bytes before the answer */
    WAIT(waiting() > 0);
    raw_bytes(&r, "abc", 3);
    raw_expect(&r, "refuse", "invalid");
    raw_close(&r);
    ends(B, TR_NEARBY_FAILED, "invalid");
    /* A file that shrinks, and one that is replaced, after being offered */
    for (int replaced = 0; replaced < 2; ++replaced) {
        const char *path = make_file("shrinks", 5000);
        ask(&path, 1);
        assert((replaced ? rename(make_file("other", 5000), path) : truncate(path, 100)) == 0);
        assert(tr_nearby_answer(B, g_in, true));
        ends(A, TR_NEARBY_FAILED, "size");
        ends(B, TR_NEARBY_FAILED, "size");
    }
    end(0);
}

void test_bad_requests(void) {
    begin(0);
    raw_refused("raw", "[{\"name\":\"x\",\"size\":9007199254740991}]", "space");
    raw_refused("raw", "[]", "invalid");
    raw_refused("raw", NULL, "invalid"); /* a frame of 4 GiB */
    assert(waiting() == 0);
    /* Unsafe names stay inside the folder. */
    raw_t r;
    raw_accepted(&r, "[{\"name\":\"../../evil\",\"size\":1},{\"name\":\"..%2F..%2Fevil\",\"size\":1},"
                     "{\"name\":\"..\",\"size\":1},{\"name\":\"/etc/evil\",\"size\":0}]");
    raw_bytes(&r, "abc", 3);
    raw_expect(&r, "done", "");
    raw_close(&r);
    const char *kept[] = {"down/evil", "down/evil (2)", "down/..%2F..%2Fevil"};
    for (size_t i = 0; i < 3; ++i) assert(access(in_root(kept[i]), F_OK) == 0);
    end(4);
}

/* A receiver that accepts and then reads nothing. */
void test_stuck_receiver(void) {
    begin(0);
    raw_t r;
    raw_identity(&r, "raw");
    uint16_t port = 0;
    int lfd = tr_nearby_open_listener(0, &port);
    tr_nearby_test_add_device(A, r.identity.id, "stuck", "127.0.0.1", port);
    const char *path = make_file("huge", 0);
    assert(lfd >= 0 && truncate(path, (off_t)1 << 30) == 0);
    assert(send_to(r.identity.id, &path, 1));
    WAIT((r.t.fd = accept4(lfd, NULL, NULL, SOCK_NONBLOCK | SOCK_CLOEXEC)) >= 0);
    char *json = NULL;
    size_t len = 0;
    OK(tr_nearby_tls_handshake(&r.t, r.ctx, true, soon()));
    OK(tr_nearby_frame_read(&r.t, &json, &len, soon()));
    free(json);
    OK(tr_nearby_frame_write(&r.t, tr_nearby_reply_build("accept", NULL, 0), 5000));
    WAIT(get(A, g_out).done > 0);
    usleep(200000);
    int64_t before = tr_nearby_now_ms();
    assert(tr_nearby_cancel(A, g_out));
    ends(A, TR_NEARBY_CANCELLED, "");
    assert(tr_nearby_now_ms() - before < 2000);
    raw_close(&r);
    close(lfd);
    unlink(path);
    end(0);
}
