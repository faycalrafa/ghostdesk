/* The codes of a shown QR picture: the store, the message `join` and `friend` with a token. */

#include "test_nearby_util.h"
#include "nearby/tr_person.h"

#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>

#define WRONG "00000000000000000000000000000000"

static void test_store(void) {
    tr_nearby_qr_t q = {0};
    char token[TR_NEARBY_QR_TOKEN_LEN + 1], other[TR_NEARBY_QR_TOKEN_LEN + 1];
    assert(!tr_nearby_qr_take(&q, TR_NEARBY_QR_FRIEND, "", 0));
    assert(tr_nearby_qr_show(&q, TR_NEARBY_QR_FRIEND, 1000, token) && strlen(token) == 32);
    assert(!tr_nearby_qr_take(&q, TR_NEARBY_QR_DEVICE, token, 1000)); /* of the other kind */
    assert(!tr_nearby_qr_take(&q, TR_NEARBY_QR_FRIEND, WRONG, 1000));
    assert(tr_nearby_qr_take(&q, TR_NEARBY_QR_FRIEND, token, 1000));
    assert(!tr_nearby_qr_take(&q, TR_NEARBY_QR_FRIEND, token, 1000)); /* once */

    /* It ends after 5 min. */
    assert(tr_nearby_qr_show(&q, TR_NEARBY_QR_FRIEND, 1000, token));
    assert(!tr_nearby_qr_take(&q, TR_NEARBY_QR_FRIEND, token, 1000 + TR_NEARBY_QR_LIFE_MS));
    assert(tr_nearby_qr_show(&q, TR_NEARBY_QR_FRIEND, 1000, token));
    assert(tr_nearby_qr_take(&q, TR_NEARBY_QR_FRIEND, token, 999 + TR_NEARBY_QR_LIFE_MS));
    assert(tr_nearby_qr_show(&q, TR_NEARBY_QR_FRIEND, 1000, token));
    tr_nearby_qr_hide(&q, TR_NEARBY_QR_FRIEND);
    assert(!tr_nearby_qr_take(&q, TR_NEARBY_QR_FRIEND, token, 1000));

    /* Five wrong ones within 10 min end every code; spread out, they do not. */
    q = (tr_nearby_qr_t){0};
    for (int i = 0; i < 12; ++i) {
        assert(!tr_nearby_qr_take(&q, TR_NEARBY_QR_FRIEND, WRONG, i * (TR_NEARBY_QR_WRONG_MS / 4)));
    }
    assert(tr_nearby_qr_show(&q, TR_NEARBY_QR_FRIEND, 0, token));
    q.wrong = 0;
    assert(tr_nearby_qr_show(&q, TR_NEARBY_QR_DEVICE, 0, other));
    for (int i = 0; i < TR_NEARBY_QR_WRONG_MAX; ++i) assert(!tr_nearby_qr_take(&q, TR_NEARBY_QR_FRIEND, WRONG, i));
    assert(!tr_nearby_qr_take(&q, TR_NEARBY_QR_FRIEND, token, 9));
    assert(!tr_nearby_qr_take(&q, TR_NEARBY_QR_DEVICE, other, 9));
}

/* The names of the parameters of a text, in their order: "v,k,id,". */
static void keys(const char *text, char out[64]) {
    size_t o = 0;
    const char *at = strchr(text, '?');
    while (at && *at != '"') {
        for (++at; *at && *at != '=' && o < 62; ++at) out[o++] = *at;
        out[o++] = ',';
        at = strpbrk(at, "&\"");
    }
    out[o] = '\0';
}

static tr_nearby_trust_t *g_ta, *g_tb;
static tr_person_t *g_pa, *g_pb;

static tr_nearby_t *start_with(const char *key, const char *dir, tr_nearby_trust_t *trust, tr_person_t **person) {
    tr_nearby_config_t cfg = {.identity_path = in_root(key), .display_name = key, .transfer = g_transfer,
                              .trust = trust, .friends_dir = dir};
    tr_nearby_t *n = tr_nearby_start(&cfg);
    assert(n);
    assert((*person = tr_person_open(dir, tr_nearby_id(n))));
    (void)tr_person_refresh(*person, key, NULL, 0);
    tr_nearby_set_person(n, *person);
    return n;
}

static void begin_qr(void) {
    char a[96], b[96];
    snprintf(a, sizeof(a), "%s", in_root("a"));
    snprintf(b, sizeof(b), "%s", in_root("b"));
    assert(mkdir(a, 0700) == 0 && mkdir(b, 0700) == 0);
    g_ta = tr_nearby_trust_open(a);
    g_tb = tr_nearby_trust_open(b);
    A = start_with("ka", a, g_ta, &g_pa);
    B = start_with("kb", b, g_tb, &g_pb);
    introduce(A, B);
    introduce(B, A);
}

static void end_qr(void) {
    end(0);
    tr_person_close(g_pa);
    tr_person_close(g_pb);
    tr_nearby_trust_close(g_ta);
    tr_nearby_trust_close(g_tb);
    char cmd[256];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s' '%s'", in_root("a"), in_root("b"));
    assert(system(cmd) == 0);
}

/* The token of a text that `n` shows. */
static void shown(tr_nearby_t *n, tr_nearby_qr_kind_t kind, char token[33]) {
    char text[TR_NEARBY_QR_TEXT_MAX + 1], head[96];
    assert(!tr_nearby_qr_new(n, kind, text));
    snprintf(head, sizeof(head), "lightsout://add?v=1&k=%c&id=%s&u=", kind == TR_NEARBY_QR_DEVICE ? 'd' : 'f',
             tr_nearby_id(n));
    assert(strncmp(text, head, strlen(head)) == 0 && strstr(text, "&a="));
    const char *t = strstr(text, "&t=");
    assert(t);
    memcpy(token, t + 3, 32);
    token[32] = '\0';

    /* The same form as the text that the Android app reads and writes. */
    static char fixture[4096];
    FILE *file = fopen(FIXTURES "/qr-add.json", "r");
    assert(file);
    fixture[fread(fixture, 1, sizeof(fixture) - 1, file)] = '\0';
    fclose(file);
    const char *example = strstr(fixture, "lightsout://add?");
    assert(example);
    char mine[64], theirs[64];
    keys(text, mine);
    keys(example, theirs);
    assert(strcmp(mine, theirs) == 0);
}

static bool is_friend(const char *dir, const char *id) {
    tr_nearby_friends_t *f = tr_nearby_friends_open(in_root(dir));
    bool found = tr_nearby_friends_find(f, id, NULL);
    tr_nearby_friends_close(f);
    return found;
}

static void ask_with(const char *token) {
    tr_card_t card;
    tr_person_card(g_pa, &card);
    tr_jb_t jb;
    tr_jb_init(&jb, 4096);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_str(&jb, "op", "ask");
    tr_jb_kv_int(&jb, "v", 2);
    tr_jb_key(&jb, "person");
    tr_card_json(&jb, &card);
    tr_jb_kv_str(&jb, "token", token);
    tr_jb_obj_end(&jb);
    char *args = tr_jb_take(&jb, NULL);
    char id[17];
    assert(tr_nearby_channel_open(A, tr_nearby_id(B), "friend", args, NULL, id, g_err, sizeof(g_err)));
    free(args);
}

static void test_friend(void) {
    begin_qr();
    char token[33];
    shown(B, TR_NEARBY_QR_FRIEND, token);
    ask_with(WRONG); /* an ordinary request: it waits */
    WAIT(tr_nearby_friends_request_find(B->friends, TR_NEARBY_ASKED, tr_nearby_id(A), NULL));
    assert(!is_friend("b", tr_nearby_id(A)));
    ask_with(token);
    WAIT(is_friend("a", tr_nearby_id(B)) && is_friend("b", tr_nearby_id(A)));
    assert(!tr_nearby_qr_take(&B->qr, TR_NEARBY_QR_FRIEND, token, tr_nearby_now_ms()));
    end_qr();
}

/* Sends `join` over `r`, whose connection is open, and returns the answer. */
static char *join(raw_t *r, const char *token) {
    char message[160];
    snprintf(message, sizeof(message),
             "{\"v\":1,\"type\":\"join\",\"token\":\"%s\",\"name\":\"Phone\",\"device\":\"phone\"}", token);
    OK(tr_nearby_tls_handshake(&r->t, r->ctx, false, soon()));
    OK(tr_nearby_frame_write(&r->t, strdup(message), 5000));
    char *json = NULL;
    size_t len = 0;
    OK(tr_nearby_frame_read(&r->t, &json, &len, soon()));
    return json;
}

static char *join_from(const char *token) {
    raw_t r;
    raw_identity(&r, "raw");
    r.t.fd = connect_from(2);
    char *json = join(&r, token);
    raw_close(&r);
    return json;
}

static void refused(char *json) {
    tr_nearby_reply_t reply;
    assert(tr_nearby_reply_parse(json, strlen(json), &reply));
    assert(strcmp(reply.type, "refuse") == 0 && strcmp(reply.reason, "invalid") == 0);
    free(json);
}

static void test_join(void) {
    begin_qr();
    char token[33], text[TR_NEARBY_QR_TEXT_MAX + 1];
    assert(tr_nearby_qr_new(B, TR_NEARBY_QR_DEVICE, text)); /* nothing to show without an account */
    shown(B, TR_NEARBY_QR_FRIEND, token);
    refused(join_from(token)); /* no account here */

    tr_nearby_account_t account;
    assert(tr_nearby_account_make("Karim", "correct horse", &account));
    assert(tr_nearby_trust_set_account(g_tb, &account));
    refused(join_from(token)); /* the token of another kind */
    shown(B, TR_NEARBY_QR_DEVICE, token);

    /* Never over Bluetooth, and the code stays. */
    int sv[2];
    assert(socketpair(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0, sv) == 0);
    const uint8_t bd[6] = {0xAA, 0x11, 0x22, 0x33, 0x44, 0x55};
    assert(tr_nearby_accept_conn(B, sv[1], tr_nearby_bt_key(bd)));
    raw_t r;
    raw_identity(&r, "bt");
    r.t.fd = sv[0];
    refused(join(&r, token));
    raw_close(&r);

    refused(join_from(WRONG));
    assert(tr_nearby_set_who(B, TR_NEARBY_WHO_PAIRED)); /* showing a code is leave enough */
    char *json = join_from(token);
    tr_jv_t *root = tr_json_parse(json, strlen(json));
    assert(root && strcmp(tr_jv_str(tr_jv_get(root, "type"), ""), "account") == 0);
    assert(strcmp(tr_jv_str(tr_jv_get(root, "user"), ""), "Karim") == 0);
    assert(strcmp(tr_jv_str(tr_jv_get(root, "secret"), ""), account.secret) == 0);
    tr_json_free(root);
    free(json);
    refused(join_from(token)); /* once */
    end_qr();
}

int main(void) {
    signal(SIGPIPE, SIG_IGN);
    snprintf(g_root, sizeof(g_root), "/tmp/tr-nearby-XXXXXX");
    assert(mkdtemp(g_root));
    snprintf(g_down, sizeof(g_down), "%s/down", g_root);
    assert(mkdir(g_down, 0700) == 0 && setenv("XDG_DOWNLOAD_DIR", g_down, 1) == 0);
    assert((g_transfer = tr_transfer_create()));
    test_store();
    test_friend();
    test_join();
    tr_transfer_destroy(g_transfer);
    char cmd[128];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", g_root);
    assert(system(cmd) == 0);
    puts("test_nearby_qr: ok");
    return 0;
}
