#include "tr_nearby_identity.h"

#include "tr_settings.h"

#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <openssl/bio.h>
#include <openssl/bn.h>
#include <openssl/crypto.h>
#include <openssl/ec.h>
#include <openssl/err.h>
#include <openssl/pem.h>
#include <openssl/rand.h>

#define IDENTITY_FILE_MAX 16384
#define IDENTITY_DAYS 36525 /* 100 years */

typedef enum { READ_OK, READ_MISSING, READ_FAILED } read_result_t;

/* An encrypted key counts as damaged: never let OpenSSL ask on the terminal. */
static int no_password(char *buf, int size, int rwflag, void *user) {
    (void)buf;
    (void)size;
    (void)rwflag;
    (void)user;
    return -1;
}

bool tr_nearby_id_from_cert(const X509 *cert, char out[TR_NEARBY_ID_LEN + 1]) {
    /* SubjectPublicKeyInfo of an uncompressed point on the named curve P-256: all
     * bytes before the point's coordinates. One key must not have several ids. */
    static const unsigned char prefix[] = {
        0x30, 0x59, 0x30, 0x13, 0x06, 0x07, 0x2A, 0x86, 0x48, 0xCE, 0x3D, 0x02, 0x01, 0x06,
        0x08, 0x2A, 0x86, 0x48, 0xCE, 0x3D, 0x03, 0x01, 0x07, 0x03, 0x42, 0x00, 0x04};
    if (!out) return false;
    out[0] = '\0';
    unsigned char *der = NULL;
    int len = cert ? i2d_X509_PUBKEY(X509_get_X509_PUBKEY(cert), &der) : 0;
    unsigned char md[EVP_MAX_MD_SIZE];
    unsigned int md_len = 0;
    bool ok = len == (int)sizeof(prefix) + 64 && memcmp(der, prefix, sizeof(prefix)) == 0 &&
              EVP_Digest(der, (size_t)len, md, &md_len, EVP_sha256(), NULL) == 1 && md_len == 32;
    OPENSSL_free(der);
    if (!ok) return false;
    static const char hex[] = "0123456789abcdef";
    for (size_t i = 0; i < TR_NEARBY_ID_LEN / 2; ++i) {
        out[i * 2] = hex[md[i] >> 4];
        out[i * 2 + 1] = hex[md[i] & 0x0F];
    }
    out[TR_NEARBY_ID_LEN] = '\0';
    return true;
}

bool tr_nearby_code(const char *id, char out[TR_NEARBY_CODE_LEN + 1]) {
    if (!out) return false;
    out[0] = '\0';
    if (!id || strlen(id) != TR_NEARBY_ID_LEN ||
        strspn(id, "0123456789abcdef") != TR_NEARBY_ID_LEN) {
        return false;
    }
    size_t o = 0;
    for (size_t i = 0; i < 16; ++i) {
        if (i > 0 && i % 4 == 0) out[o++] = '-';
        out[o++] = (id[i] >= 'a') ? (char)(id[i] - 'a' + 'A') : id[i];
    }
    out[o] = '\0';
    return true;
}

void tr_nearby_identity_free(tr_nearby_identity_t *identity) {
    if (!identity) return;
    EVP_PKEY_free(identity->key);
    X509_free(identity->cert);
    memset(identity, 0, sizeof(*identity));
}

static bool is_p256(EVP_PKEY *key) {
    char group[32] = "";
    return EVP_PKEY_is_a(key, "EC") &&
           EVP_PKEY_get_group_name(key, group, sizeof(group), NULL) == 1 &&
           strcmp(group, "prime256v1") == 0;
}

static bool parse_pem(const char *pem, size_t len, tr_nearby_identity_t *out) {
    BIO *bio = BIO_new_mem_buf(pem, (int)len);
    if (!bio) return false;
    out->key = PEM_read_bio_PrivateKey(bio, NULL, no_password, NULL);
    if (out->key) out->cert = PEM_read_bio_X509(bio, NULL, no_password, NULL);
    BIO_free(bio);
    return out->cert && is_p256(out->key) && X509_check_private_key(out->cert, out->key) == 1 &&
           tr_nearby_id_from_cert(out->cert, out->id);
}

static read_result_t read_identity(const char *path, tr_nearby_identity_t *out) {
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0) return errno == ENOENT ? READ_MISSING : READ_FAILED;
    struct stat st;
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_uid != geteuid() ||
        ((st.st_mode & 077) != 0 && fchmod(fd, 0600) != 0)) {
        close(fd);
        return READ_FAILED;
    }
    char buf[IDENTITY_FILE_MAX];
    size_t len = 0;
    bool ok = true;
    while (len < sizeof(buf)) {
        ssize_t n = read(fd, buf + len, sizeof(buf) - len);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) ok = false;
        if (n <= 0) break;
        len += (size_t)n;
    }
    close(fd);
    /* A full buffer means the file is larger than any identity we write. */
    ok = ok && len > 0 && len < sizeof(buf) && parse_pem(buf, len, out);
    OPENSSL_cleanse(buf, sizeof(buf));
    if (!ok) tr_nearby_identity_free(out);
    return ok ? READ_OK : READ_FAILED;
}

static bool set_random_serial(X509 *cert) {
    unsigned char raw[16];
    if (RAND_bytes(raw, sizeof(raw)) != 1) return false;
    raw[0] = (unsigned char)((raw[0] & 0x7F) | 0x40); /* positive, never zero */
    BIGNUM *bn = BN_bin2bn(raw, sizeof(raw), NULL);
    bool ok = bn && BN_to_ASN1_INTEGER(bn, X509_get_serialNumber(cert)) != NULL;
    BN_free(bn);
    return ok;
}

static bool generate(tr_nearby_identity_t *out) {
    out->key = EVP_EC_gen("P-256");
    out->cert = X509_new();
    if (!out->key || !out->cert) return false;
    X509_NAME *name = X509_get_subject_name(out->cert);
    return X509_set_version(out->cert, X509_VERSION_3) == 1 && set_random_serial(out->cert) &&
           X509_time_adj_ex(X509_getm_notBefore(out->cert), -1, 0, NULL) &&
           X509_time_adj_ex(X509_getm_notAfter(out->cert), IDENTITY_DAYS, 0, NULL) &&
           X509_NAME_add_entry_by_txt(name, "CN", MBSTRING_ASC,
                                      (const unsigned char *)"GhostDesk", -1, -1, 0) == 1 &&
           X509_set_issuer_name(out->cert, name) == 1 &&
           X509_set_pubkey(out->cert, out->key) == 1 &&
           X509_sign(out->cert, out->key, EVP_sha256()) > 0 &&
           tr_nearby_id_from_cert(out->cert, out->id);
}

static bool store(const char *path, const tr_nearby_identity_t *identity) {
    BIO *bio = BIO_new(BIO_s_mem());
    if (!bio) return false;
    char *data = NULL;
    bool ok = PEM_write_bio_PrivateKey(bio, identity->key, NULL, NULL, 0, NULL, NULL) == 1 &&
              PEM_write_bio_X509(bio, identity->cert) == 1;
    long len = ok ? BIO_get_mem_data(bio, &data) : 0;
    ok = len > 0 && tr_settings_write_atomic_0600(path, data, (size_t)len);
    BIO_free(bio); /* wipes its buffer */
    return ok;
}

bool tr_nearby_identity_load(const char *path, tr_nearby_identity_t *out) {
    if (!out) return false;
    memset(out, 0, sizeof(*out));
    if (!path || !path[0]) return false;

    read_result_t res = read_identity(path, out);
    if (res == READ_MISSING) {
        /* Two GhostDesk processes may start together: only one may create it. */
        int lock_fd = tr_settings_lock_acquire(path);
        if (lock_fd >= 0) {
            res = read_identity(path, out);
            if (res == READ_MISSING && generate(out) && store(path, out)) res = READ_OK;
            tr_settings_lock_release(lock_fd);
        }
    }
    if (res != READ_OK) {
        tr_nearby_identity_free(out);
        ERR_clear_error(); /* stale errors would confuse other TLS users of this thread */
        return false;
    }
    return true;
}
