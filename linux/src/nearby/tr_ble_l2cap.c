#include "tr_ble.h"

#include <endian.h>
#include <errno.h>
#include <poll.h>
#include <stddef.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

/* Linux kernel Bluetooth constants (no bluez headers required). */
#ifndef AF_BLUETOOTH
#define AF_BLUETOOTH 31
#endif
#ifndef BTPROTO_L2CAP
#define BTPROTO_L2CAP 0
#endif
#ifndef SOL_BLUETOOTH
#define SOL_BLUETOOTH 274
#endif
#ifndef BDADDR_LE_PUBLIC
#define BDADDR_LE_PUBLIC 1
#endif
#ifndef BDADDR_LE_RANDOM
#define BDADDR_LE_RANDOM 2
#endif
#ifndef BT_SECURITY
#define BT_SECURITY 4
#endif
#ifndef BT_SECURITY_LOW
#define BT_SECURITY_LOW 1
#endif
#ifndef BT_RCVMTU
#define BT_RCVMTU 13
#endif
#ifndef BT_MODE
#define BT_MODE 15
#endif
#ifndef BT_MODE_LE_FLOWCTL
#define BT_MODE_LE_FLOWCTL 3
#endif

/* Exact Linux kernel struct sockaddr_l2 layout (natural alignment, 14 bytes). */
struct tr_sockaddr_l2 {
    sa_family_t l2_family;
    uint16_t l2_psm;
    uint8_t l2_bdaddr[6];
    uint16_t l2_cid;
    uint8_t l2_bdaddr_type;
};

struct tr_bt_security {
    uint8_t level;
    uint8_t key_size;
};

_Static_assert(offsetof(struct tr_sockaddr_l2, l2_family) == 0, "l2_family offset");
_Static_assert(offsetof(struct tr_sockaddr_l2, l2_psm) == 2, "l2_psm offset");
_Static_assert(offsetof(struct tr_sockaddr_l2, l2_bdaddr) == 4, "l2_bdaddr offset");
_Static_assert(offsetof(struct tr_sockaddr_l2, l2_cid) == 10, "l2_cid offset");
_Static_assert(offsetof(struct tr_sockaddr_l2, l2_bdaddr_type) == 12, "l2_bdaddr_type offset");
_Static_assert(sizeof(struct tr_sockaddr_l2) == 14, "sockaddr_l2 size");

bool tr_ble_mode_ok(int rc, int err, uint8_t mode) {
    if (rc == 0) return mode == BT_MODE_LE_FLOWCTL;
    return err == ENOPROTOOPT || err == EOPNOTSUPP;
}

static bool lowenergy_ok(int fd) {
    uint8_t mode = 0xff;
    socklen_t len = sizeof(mode);
    int rc = getsockopt(fd, SOL_BLUETOOTH, BT_MODE, &mode, &len);
    return tr_ble_mode_ok(rc, errno, mode);
}

static void configure_l2cap(int fd) {
    struct tr_bt_security sec = {.level = BT_SECURITY_LOW, .key_size = 0};
    (void)setsockopt(fd, SOL_BLUETOOTH, BT_SECURITY, &sec, sizeof(sec));
    uint16_t rcvmtu = TR_BLE_RCVMTU;
    (void)setsockopt(fd, SOL_BLUETOOTH, BT_RCVMTU, &rcvmtu, sizeof(rcvmtu));
}

int tr_ble_l2cap_listen(uint16_t *out_psm) {
    if (!out_psm) return -1;
    *out_psm = 0;

    int fd = socket(AF_BLUETOOTH, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, BTPROTO_L2CAP);
    if (fd < 0) return -1;

    configure_l2cap(fd);

    struct tr_sockaddr_l2 sa = {
        .l2_family = AF_BLUETOOTH,
        .l2_psm = htole16(0),
        .l2_bdaddr_type = BDADDR_LE_PUBLIC,
    };
    if (bind(fd, (const struct sockaddr *)&sa, sizeof(sa)) != 0 || !lowenergy_ok(fd) ||
        listen(fd, 8) != 0) {
        close(fd);
        return -1;
    }

    socklen_t len = sizeof(sa);
    if (getsockname(fd, (struct sockaddr *)&sa, &len) != 0) {
        close(fd);
        return -1;
    }
    uint16_t psm = le16toh(sa.l2_psm);
    if (psm == 0) {
        close(fd);
        return -1;
    }
    *out_psm = psm;
    return fd;
}

int tr_ble_l2cap_accept(int listen_fd, tr_nearby_bt_addr_t *out_peer) {
    if (listen_fd < 0) return -1;
    struct tr_sockaddr_l2 sa = {0};
    socklen_t len = sizeof(sa);
    int fd = accept4(listen_fd, (struct sockaddr *)&sa, &len, SOCK_NONBLOCK | SOCK_CLOEXEC);
    if (fd < 0) return -1;
    if (!lowenergy_ok(fd)) {
        close(fd);
        return -1;
    }
    if (out_peer) {
        memset(out_peer, 0, sizeof(*out_peer));
        memcpy(out_peer->bdaddr, sa.l2_bdaddr, sizeof(out_peer->bdaddr));
        out_peer->addr_type = sa.l2_bdaddr_type;
        out_peer->psm = le16toh(sa.l2_psm);
    }
    return fd;
}

tr_nearby_io_t tr_ble_connect(tr_nearby_tls_t *out, const tr_nearby_bt_addr_t *bt,
                              int64_t deadline) {
    if (!out) return TR_NEARBY_IO_LOST;
    out->fd = -1;
    out->ssl = NULL;
    out->broken = false;
    if (!bt || bt->psm == 0) return TR_NEARBY_IO_LOST;

    out->fd = socket(AF_BLUETOOTH, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, BTPROTO_L2CAP);
    if (out->fd < 0) return TR_NEARBY_IO_LOST;

    configure_l2cap(out->fd);

    /* Unbound, the kernel leaves the socket in ERTM mode, whose first packet on an LE link is a kernel bug (skb_put). */
    struct tr_sockaddr_l2 local = {
        .l2_family = AF_BLUETOOTH,
        .l2_bdaddr_type = BDADDR_LE_PUBLIC,
    };
    if (bind(out->fd, (const struct sockaddr *)&local, sizeof(local)) != 0 ||
        !lowenergy_ok(out->fd)) {
        close(out->fd);
        out->fd = -1;
        return TR_NEARBY_IO_LOST;
    }

    struct tr_sockaddr_l2 sa = {
        .l2_family = AF_BLUETOOTH,
        .l2_psm = htole16(bt->psm),
        .l2_bdaddr_type = (bt->addr_type == BDADDR_LE_RANDOM) ? BDADDR_LE_RANDOM : BDADDR_LE_PUBLIC,
    };
    memcpy(sa.l2_bdaddr, bt->bdaddr, sizeof(sa.l2_bdaddr));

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
