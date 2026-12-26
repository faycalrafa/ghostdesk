#include "nearby/tr_nearby_identity.h"
#include "nearby/tr_nearby_wire.h"

#undef NDEBUG
#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <openssl/pem.h>

#define FILE_A "{\"name\":\"a\",\"size\":1}"

static bool parses(const char *json) {
    tr_nearby_offer_t o;
    bool ok = tr_nearby_offer_parse(json, strlen(json), &o);
    if (!ok) assert(!o.files && o.count == 0 && o.total == 0);
    tr_nearby_offer_free(&o);
    return ok;
}

static bool files_ok(const char *files) {
    char json[1024];
    int n = snprintf(json, sizeof(json),
                     "{\"v\":1,\"type\":\"offer\",\"name\":\"n\",\"device\":\"phone\",\"files\":%s}", files);
    assert(n > 0 && (size_t)n < sizeof(json));
    return parses(json);
}

static void test_fixture(void) {
    char buf[1024];
    FILE *f = fopen(FIXTURES "/nearby-offer.json", "rb");
    assert(f);
    size_t n = fread(buf, 1, sizeof(buf), f);
    fclose(f);
    tr_nearby_offer_t o;
    assert(tr_nearby_offer_parse(buf, n, &o));
    assert(strcmp(o.name, "Zoé's phone") == 0 && strcmp(o.device, "phone") == 0);
    assert(o.count == 2 && o.total == 5);
    assert(strcmp(o.files[0].name, "photo 1.jpg") == 0 && o.files[0].size == 5);
    assert(strcmp(o.files[1].name, "vide.txt") == 0 && o.files[1].size == 0);
    tr_nearby_offer_free(&o);
}

static void test_bad_offers(void) {
    assert(files_ok("[" FILE_A "]"));
    assert(!files_ok("[]"));
    assert(!files_ok("{}"));
    assert(!files_ok("[1]"));
    assert(!files_ok("[{\"name\":\"a\"}]"));
    assert(!files_ok("[{\"size\":1}]"));
    assert(!files_ok("[{\"name\":\"\",\"size\":1}]"));
    assert(!files_ok("[{\"name\":\"a\",\"size\":-1}]"));
    assert(!files_ok("[{\"name\":\"a\",\"size\":1.5}]"));
    assert(!files_ok("[{\"name\":\"a\",\"size\":\"1\"}]"));
    assert(files_ok("[{\"name\":\"a\",\"size\":9007199254740991}]"));
    assert(!files_ok("[{\"name\":\"a\",\"size\":9007199254740992}]"));
    assert(!files_ok("[{\"name\":\"a\",\"size\":99999999999999999999}]"));
    assert(files_ok("[{\"name\":\"a\",\"size\":9007199254740990}," FILE_A "]"));
    assert(!files_ok("[{\"name\":\"a\",\"size\":9007199254740991}," FILE_A "]"));
    assert(!files_ok("[{\"name\":\"\\udc00\",\"size\":1}]"));  /* lone surrogate */
    assert(!files_ok("[{\"name\":\"a\xff\",\"size\":1}]"));    /* not UTF-8 */
    assert(!files_ok("[{\"name\":\"a\xc3\",\"size\":1}]"));    /* cut short */
    assert(!files_ok("[{\"name\":\"\xc0\xaf\",\"size\":1}]")); /* overlong '/' */

#define TAIL "\"files\":[" FILE_A "]}"
    assert(parses("{\"v\":1,\"type\":\"offer\",\"name\":\"n\",\"device\":\"tv\",\"extra\":[{}]," TAIL));
    assert(!parses("{\"v\":2,\"type\":\"offer\",\"name\":\"n\",\"device\":\"phone\"," TAIL));
    assert(!parses("{\"v\":\"1\",\"type\":\"offer\",\"name\":\"n\",\"device\":\"phone\"," TAIL));
    assert(!parses("{\"type\":\"offer\",\"name\":\"n\",\"device\":\"phone\"," TAIL));
    assert(!parses("{\"v\":1,\"name\":\"n\",\"device\":\"phone\"," TAIL));
    assert(!parses("{\"v\":1,\"type\":\"accept\",\"name\":\"n\",\"device\":\"phone\"," TAIL));
    assert(!parses("{\"v\":1,\"type\":\"offer\",\"device\":\"phone\"," TAIL));
    assert(!parses("{\"v\":1,\"type\":\"offer\",\"name\":\"n\"," TAIL));
    assert(!parses("{\"v\":1,\"type\":\"offer\",\"name\":\"n\",\"device\":\"phone\"}"));
    assert(!parses("{\"v\":1,\"type\":\"offer\",\"name\":\"n\",\"device\":\"phone\"," TAIL "x"));
    assert(!parses("[]"));
    assert(!parses(""));
    assert(!tr_nearby_offer_parse(NULL, 1, &(tr_nearby_offer_t){0}));

    /* A frame of exactly 65536 bytes is fine, one more is not. */
    static char big[TR_NEARBY_FRAME_MAX + 1];
    const char *ok = "{\"v\":1,\"type\":\"offer\",\"name\":\"n\",\"device\":\"phone\"," TAIL;
    memset(big, ' ', sizeof(big));
    memcpy(big, ok, strlen(ok));
    tr_nearby_offer_t o;
    assert(tr_nearby_offer_parse(big, TR_NEARBY_FRAME_MAX, &o));
    tr_nearby_offer_free(&o);
    assert(!tr_nearby_offer_parse(big, TR_NEARBY_FRAME_MAX + 1, &o));
}

static void test_control_characters(void) {
    const char *json = "{\"v\":1,\"type\":\"offer\",\"name\":\"a\\nb\",\"device\":\"phone\","
                       "\"files\":[{\"name\":\"a\\u0000b\\u007f\\u009bé\",\"size\":1}]}";
    tr_nearby_offer_t o;
    assert(tr_nearby_offer_parse(json, strlen(json), &o));
    assert(strcmp(o.name, "a_b") == 0);
    assert(strcmp(o.files[0].name, "a_b__é") == 0);
    tr_nearby_offer_free(&o);
}

/* Builds an offer, checks that it parses back to the same values. */
static bool round_trip(const tr_nearby_offer_t *in) {
    char *json = tr_nearby_offer_build(in);
    if (!json) return false;
    tr_nearby_offer_t o;
    assert(tr_nearby_offer_parse(json, strlen(json), &o));
    assert(strcmp(o.name, in->name) == 0 && strcmp(o.device, in->device) == 0);
    assert(o.count == in->count && o.total == in->total);
    for (size_t i = 0; i < o.count; ++i) {
        assert(strcmp(o.files[i].name, in->files[i].name) == 0);
        assert(o.files[i].size == in->files[i].size);
    }
    tr_nearby_offer_free(&o);
    free(json);
    return true;
}

static void test_build(void) {
    static tr_nearby_file_t files[TR_NEARBY_FILES_MAX + 1];
    for (size_t i = 0; i < TR_NEARBY_FILES_MAX + 1; ++i) {
        snprintf(files[i].name, sizeof(files[i].name), "../x \"%zu\" \\ é", i);
        files[i].size = 1;
    }
    tr_nearby_offer_t o = {.name = "PC", .device = "desktop", .files = files, .count = 256, .total = 256};
    assert(round_trip(&o));
    o.count = 257;
    assert(!round_trip(&o));

    /* 257 files are refused by the parser too, not only by the builder. */
    static char many[16384] = "{\"v\":1,\"type\":\"offer\",\"name\":\"n\",\"device\":\"phone\",\"files\":[" FILE_A;
    size_t len = strlen(many);
    for (size_t i = 1; i < 256; ++i) {
        len += (size_t)snprintf(many + len, sizeof(many) - len, "," FILE_A);
    }
    snprintf(many + len, sizeof(many) - len, "]}");
    assert(parses(many));
    snprintf(many + len, sizeof(many) - len, "," FILE_A "]}");
    assert(!parses(many));

    o.count = 1;
    o.total = 1;
    strcpy(files[0].name, "../x");
    assert(round_trip(&o));
    memset(files[0].name, 'n', 255);
    files[0].name[255] = '\0';
    memset(o.name, 'd', 63);
    assert(round_trip(&o));

    /* The same names one byte longer. */
    char json[1024];
    snprintf(json, sizeof(json), "[{\"name\":\"%sn\",\"size\":1}]", files[0].name);
    assert(!files_ok(json));
    snprintf(json, sizeof(json),
             "{\"v\":1,\"type\":\"offer\",\"name\":\"%sd\",\"device\":\"phone\"," TAIL, o.name);
    assert(!parses(json));

    files[0].size = TR_NEARBY_SIZE_MAX + 1;
    assert(!tr_nearby_offer_build(&o));
    files[0].size = 1;
    files[0].name[0] = (char)0xFF;
    assert(!tr_nearby_offer_build(&o));

    for (size_t i = 0; i < 256; ++i) {
        memset(files[i].name, 'n', 255);
        files[i].name[255] = '\0';
    }
    o.count = 256;
    assert(!tr_nearby_offer_build(&o)); /* longer than one frame */
}

static void check_reply(const char *type, const char *reason, int64_t saved) {
    char *json = tr_nearby_reply_build(type, reason, saved);
    assert(json);
    tr_nearby_reply_t r;
    assert(tr_nearby_reply_parse(json, strlen(json), &r));
    assert(strcmp(r.type, type) == 0 && strcmp(r.reason, reason ? reason : "") == 0);
    assert(r.saved == saved);
    free(json);
}

static bool reply_ok(const char *json, tr_nearby_reply_t *r) {
    return tr_nearby_reply_parse(json, strlen(json), r);
}

static void test_replies(void) {
    check_reply("accept", NULL, 0);
    check_reply("refuse", "declined", 0);
    check_reply("error", "storage", 0);
    check_reply("done", NULL, 2);
    assert(!tr_nearby_reply_build("offer", NULL, 0));
    assert(!tr_nearby_reply_build("refuse", "because", 0));
    assert(!tr_nearby_reply_build("refuse", NULL, 0));
    assert(!tr_nearby_reply_build("done", NULL, -1));

    tr_nearby_reply_t r;
    assert(reply_ok("{\"type\":\"refuse\",\"reason\":\"a reason from a later version\"}", &r));
    assert(strcmp(r.type, "refuse") == 0 && r.reason[0] == '\0');
    assert(!reply_ok("{\"type\":\"done\"}", &r));
    assert(!reply_ok("{\"type\":\"done\",\"saved\":-1}", &r));
    assert(!reply_ok("{\"type\":\"accept\\u0000x\"}", &r));
    assert(!reply_ok("{}", &r));
    assert(!reply_ok("\"accept\"", &r));
}

/* ---- hello ---- */

static bool hello_ok(const char *json, bool answer, tr_nearby_hello_t *h) {
    bool ok = tr_nearby_hello_parse(json, strlen(json), answer, h);
    if (!ok) assert(!h->name[0] && !h->device[0] && h->port == 0);
    return ok;
}

static bool asks(const char *fields) { /* besides "v" and "type" */
    char json[512];
    snprintf(json, sizeof(json), "{\"v\":1,\"type\":\"hello\"%s}", fields);
    tr_nearby_hello_t h;
    return hello_ok(json, false, &h);
}

static void test_hello(void) {
    char line[2][256];
    FILE *f = fopen(FIXTURES "/nearby-hello.json", "rb"); /* one message per line */
    assert(f && fgets(line[0], sizeof(line[0]), f) && fgets(line[1], sizeof(line[1]), f));
    fclose(f);
    tr_nearby_hello_t h;
    assert(hello_ok(line[0], false, &h));
    assert(strcmp(h.name, "Zoé's phone") == 0 && strcmp(h.device, "phone") == 0 && h.port == 7445);
    for (int i = 0; i < 2; ++i) { /* building gives back the same bytes */
        assert(hello_ok(line[i], false, &h));
        line[i][strcspn(line[i], "\n")] = '\0';
        char *json = tr_nearby_hello_build(&h, false);
        assert(json && strcmp(json, line[i]) == 0);
        free(json);
        assert(tr_nearby_message_type(line[i], strlen(line[i])) == TR_NEARBY_MESSAGE_HELLO);
    }
    assert(!h.name[0] && !h.device[0] && h.port == 0);

#define WHO ",\"name\":\"n\",\"device\":\"phone\""
    assert(asks(WHO ",\"port\":1") && asks(WHO ",\"port\":65535") && asks(",\"extra\":[{}]"));
    assert(!asks(WHO ",\"port\":0") && !asks(WHO ",\"port\":65536") && !asks(WHO ",\"port\":-1"));
    assert(!asks(WHO ",\"port\":1.5") && !asks(WHO ",\"port\":\"1\"") && !asks(",\"port\":4294967297"));
    assert(!asks(",\"name\":\"\"") && !asks(",\"name\":1") && !asks(",\"name\":\"\xff\""));
    assert(!asks(",\"device\":1"));
    char name[128] = ",\"name\":\"";
    memset(name + 9, 'n', 64);
    strcpy(name + 73, "\"");
    assert(!asks(name)); /* 64 bytes */
    strcpy(name + 72, "\"");
    assert(asks(name));
    /* Without all three it is as good as anonymous. */
    assert(hello_ok("{\"v\":1,\"type\":\"hello\"" WHO "}", false, &h) && !h.name[0] && !h.device[0]);
    assert(hello_ok("{\"v\":1,\"type\":\"hello\",\"name\":\"a\\nb\",\"device\":\"tv\",\"port\":9}", false, &h));
    assert(strcmp(h.name, "a_b") == 0 && strcmp(h.device, "desktop") == 0 && h.port == 9);

    assert(!hello_ok("{\"type\":\"hello\"}", false, &h) && !hello_ok("{\"v\":2,\"type\":\"hello\"}", false, &h));
    assert(!hello_ok("{\"v\":1,\"type\":\"offer\"}", false, &h) && !hello_ok("[]", false, &h));
    assert(hello_ok("{\"type\":\"hello\"" WHO "}", true, &h) && strcmp(h.device, "phone") == 0 && h.port == 0);
    assert(!hello_ok("{\"type\":\"hello\",\"name\":\"n\"}", true, &h) && !hello_ok("{\"type\":\"hello\"}", true, &h));
    assert(!hello_ok("{\"type\":\"refuse\",\"reason\":\"invalid\"}", true, &h));

    assert(!tr_nearby_hello_build(&(tr_nearby_hello_t){.port = 1}, false));
    assert(!tr_nearby_hello_build(&(tr_nearby_hello_t){.name = "\xff", .port = 1}, false));
    assert(!tr_nearby_hello_build(&(tr_nearby_hello_t){0}, true) && !tr_nearby_hello_build(NULL, true));
    assert(tr_nearby_message_type(NULL, 0) == TR_NEARBY_MESSAGE_OTHER);
    assert(tr_nearby_message_type("{\"type\":\"offer\"}", 16) == TR_NEARBY_MESSAGE_OFFER);
    assert(tr_nearby_message_type("{\"type\":\"hello\\u0000\"}", 22) == TR_NEARBY_MESSAGE_OTHER);
    assert(tr_nearby_message_type("{\"type\":1}", 10) == TR_NEARBY_MESSAGE_OTHER);

    /* Optional mesh multi-IP & peer hint fields (backward-compatible). */
    tr_nearby_hello_t mh = {.name = "mesh", .device = "desktop", .port = 7445, .ip_count = 2};
    strcpy(mh.ips[0], "192.168.1.51");
    strcpy(mh.ips[1], "100.119.15.28");
    mh.peer_count = 1;
    mh.peers[0].port = 7445;
    mh.peers[0].ip_count = 2;
    strcpy(mh.peers[0].ips[0], "192.168.1.8");
    strcpy(mh.peers[0].ips[1], "100.119.245.75");
    char *mjson = tr_nearby_hello_build(&mh, false);
    assert(mjson);
    tr_nearby_hello_t mp;
    assert(tr_nearby_hello_parse(mjson, strlen(mjson), false, &mp));
    assert(mp.ip_count == 2 && strcmp(mp.ips[0], "192.168.1.51") == 0 && strcmp(mp.ips[1], "100.119.15.28") == 0);
    assert(mp.peer_count == 1 && mp.peers[0].port == 7445 && mp.peers[0].ip_count == 2);
    assert(strcmp(mp.peers[0].ips[0], "192.168.1.8") == 0 && strcmp(mp.peers[0].ips[1], "100.119.245.75") == 0);
    free(mjson);

    /* Public, loopback, malformed, and invalid-port entries are ignored without failing parse. */
    const char *mixed =
        "{\"v\":1,\"type\":\"hello\",\"name\":\"n\",\"device\":\"phone\",\"port\":7445,"
        "\"ips\":[\"127.0.0.1\",\"8.8.8.8\",\"not-an-ip\",\"192.168.1.9\",\"192.168.1.9\",\"100.96.202.23\"],"
        "\"peers\":[{\"port\":0,\"ips\":[\"192.168.1.10\"]},{\"port\":7445,\"ips\":[\"1.1.1.1\"]},"
        "{\"port\":7446,\"ips\":[\"10.0.0.5\",\"127.0.0.2\"]}]}";
    assert(tr_nearby_hello_parse(mixed, strlen(mixed), false, &mp));
    assert(mp.ip_count == 2 && strcmp(mp.ips[0], "192.168.1.9") == 0 && strcmp(mp.ips[1], "100.96.202.23") == 0);
    assert(mp.peer_count == 1 && mp.peers[0].port == 7446 && mp.peers[0].ip_count == 1);
    assert(strcmp(mp.peers[0].ips[0], "10.0.0.5") == 0);
}

static void write_file(const char *path, const char *data, size_t len) {
    FILE *f = fopen(path, "wb");
    assert(f && fwrite(data, 1, len, f) == len && fclose(f) == 0);
}

static void test_identity(void) {
    char dir[] = "/tmp/gd-nearby-XXXXXX";
    assert(mkdtemp(dir));
    char path[PATH_MAX], lock[PATH_MAX];
    snprintf(path, sizeof(path), "%s/share-identity.pem", dir);
    snprintf(lock, sizeof(lock), "%s.lock", path);

    tr_nearby_identity_t a, b;
    assert(tr_nearby_identity_load(path, &a));
    assert(tr_nearby_identity_load(path, &b));
    assert(strlen(a.id) == TR_NEARBY_ID_LEN && strcmp(a.id, b.id) == 0);
    assert(X509_cmp(a.cert, b.cert) == 0 && EVP_PKEY_eq(a.key, b.key) == 1);
    assert(X509_verify(a.cert, a.key) == 1);
    int days = 0, secs = 0;
    assert(ASN1_TIME_diff(&days, &secs, X509_get0_notBefore(a.cert), X509_get0_notAfter(a.cert)) == 1);
    assert(days == 36526);
    assert(X509_cmp_current_time(X509_get0_notBefore(a.cert)) < 0);
    struct stat st;
    assert(stat(path, &st) == 0 && (st.st_mode & 0777) == 0600);

    char code[TR_NEARBY_CODE_LEN + 1];
    assert(tr_nearby_code("0a1b2c3d4e5f67890123456789abcdef", code) && strcmp(code, "0A1B-2C3D-4E5F-6789") == 0);
    assert(!tr_nearby_code("0a1b2c3d4e5f6789", code) && code[0] == '\0');
    assert(!tr_nearby_code("0a1b2c3d4e5f67890123456789abcdeg", code));
    tr_nearby_identity_free(&a);
    tr_nearby_identity_free(&b);

    /* Cut inside the certificate: refused, and the file is not replaced. */
    char pem[4096], after[4096];
    FILE *f = fopen(path, "rb");
    assert(f);
    size_t n = fread(pem, 1, sizeof(pem), f);
    fclose(f);
    write_file(path, pem, n - 60);
    assert(!tr_nearby_identity_load(path, &a) && !a.key && !a.cert);
    f = fopen(path, "rb");
    assert(f && fread(after, 1, sizeof(after), f) == n - 60);
    fclose(f);
    assert(memcmp(pem, after, n - 60) == 0);
    write_file(path, "", 0);
    assert(!tr_nearby_identity_load(path, &a));

    /* A key that belongs to another certificate is damaged too. */
    assert(unlink(path) == 0 && tr_nearby_identity_load(path, &a));
    tr_nearby_identity_free(&a);
    f = fopen(path, "rb");
    assert(f);
    size_t m = fread(after, 1, sizeof(after) - 1, f);
    fclose(f);
    after[m] = '\0';
    char *cert = strstr(after, "-----BEGIN CERTIFICATE");
    pem[n < sizeof(pem) ? n : sizeof(pem) - 1] = '\0';
    char *old_cert = strstr(pem, "-----BEGIN CERTIFICATE");
    assert(cert && old_cert);
    f = fopen(path, "wb");
    assert(f && fwrite(after, 1, (size_t)(cert - after), f) > 0 && fputs(old_cert, f) >= 0);
    assert(fclose(f) == 0);
    assert(!tr_nearby_identity_load(path, &a));

    unlink(path);
    unlink(lock);
    assert(rmdir(dir) == 0);
}

/* The id belongs to the key alone: nobody can try certificate after certificate
 * until one of them has somebody else's code. */
static void test_id_is_the_key(void) {
    FILE *f = fopen(FIXTURES "/nearby-device.pem", "r");
    assert(f);
    X509 *cert = PEM_read_X509(f, NULL, NULL, NULL);
    fclose(f);
    char id[TR_NEARBY_ID_LEN + 1], other[TR_NEARBY_ID_LEN + 1], code[TR_NEARBY_CODE_LEN + 1];
    assert(cert && tr_nearby_id_from_cert(cert, id));
    assert(strcmp(id, "f5f02cbccd5d3ac08c1fda5872b21dc2") == 0); /* as in NearbySecurityTest.kt */
    assert(tr_nearby_code(id, code) && strcmp(code, "F5F0-2CBC-CD5D-3AC0") == 0);
    X509_free(cert);

    EVP_PKEY *key = EVP_EC_gen("P-256");
    cert = X509_new();
    assert(key && cert && X509_set_pubkey(cert, key) == 1);
    assert(X509_sign(cert, key, EVP_sha256()) > 0 && tr_nearby_id_from_cert(cert, id));
    assert(X509_sign(cert, key, EVP_sha256()) > 0 && tr_nearby_id_from_cert(cert, other));
    assert(strcmp(id, other) == 0);
    assert(ASN1_INTEGER_set(X509_get_serialNumber(cert), 77) == 1 &&
           X509_time_adj_ex(X509_getm_notAfter(cert), 9, 0, NULL) && X509_sign(cert, key, EVP_sha512()) > 0);
    assert(tr_nearby_id_from_cert(cert, other) && strcmp(id, other) == 0);
    X509_free(cert);
    EVP_PKEY_free(key);

    /* RSA, P-384, and P-256 written in two unusual ways */
    f = fopen(FIXTURES "/nearby-refused.pem", "r");
    assert(f);
    int accepted = 0;
    for (int i = 0; i < 4; ++i) {
        assert((cert = PEM_read_X509(f, NULL, NULL, NULL)));
        if (tr_nearby_id_from_cert(cert, id)) {
            fprintf(stderr, "certificate %d was accepted\n", i);
            accepted++;
        }
        X509_free(cert);
    }
    fclose(f);
    assert(accepted == 0 && id[0] == '\0' && !tr_nearby_id_from_cert(NULL, id));
}

int main(void) {
    test_fixture();
    test_bad_offers();
    test_control_characters();
    test_build();
    test_replies();
    test_hello();
    test_identity();
    test_id_is_the_key();
    puts("test_nearby_wire: ok");
    return 0;
}
