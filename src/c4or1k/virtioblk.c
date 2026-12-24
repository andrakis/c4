// virtioblk.c -- a disk for the guest (plan B's B7: c4pc's Linux guests
// keep /home on it), on virtio.c's transport as its second device:
// virtio-blk, deviceid 2, no features, at 0x9C000000 on line 11, where
// jor1k's system.js puts its virtiodev2 when a disk is given
// (dev/virtio/block.js, ported).
//
// A request is a descriptor chain: a 16-byte header the guest wrote (type
// le32, reserved le32, sector le64), the data (read for a write, written
// for a read), and one status byte the device writes last. The sectors
// are the host's: blk_host_sectors and blk_host_rw (c4pc's pc/hvor1k.c,
// built with -D BLK_HOST: an image on VM 0's disk). Without a host there
// is no disk (0 sectors) and the window stays empty, as before B7.

#include "virtioblk.h"
#include "virtio.h"
#include "mem.h"

enum { BLK_T_IN = 0, BLK_T_OUT = 1, BLK_T_FLUSH = 4 };
enum { BLK_S_OK = 0, BLK_S_IOERR = 1, BLK_S_UNSUPP = 2 };
enum { VRF_NEXT = 1, VRF_WRITE = 2 };

void virtio_get_descriptor(int queueidx, int index, int *addr_out, int *len_out, int *flags_out, int *next_out);

#ifdef BLK_HOST
int blk_host_sectors();
int blk_host_rw(int write, int sector, int n, char *buf);   // n sectors; write 2: flush. 0, or -1
#else
int blk_host_sectors() { return 0; }
int blk_host_rw(int write, int sector, int n, char *buf) { return 0 - 1; }
#endif

int virtioblk_on() { return blk_host_sectors() > 0; }

// its config space: the capacity in sectors, le64
void virtioblk_config(int *cfg) {
    int n, i;
    n = blk_host_sectors();
    for (i = 0; i < 16; ++i) cfg[i] = 0;
    cfg[0] = n & 0xFF; cfg[1] = (n >> 8) & 0xFF; cfg[2] = (n >> 16) & 0xFF; cfg[3] = (n >> 24) & 0xFF;
}

int blk_get32() {
    int v;
    v = virtio_get_byte();
    v = v | (virtio_get_byte() << 8);
    v = v | (virtio_get_byte() << 16);
    v = v | (virtio_get_byte() << 24);
    return v;
}

// the request at descriptor HEAD of queue Q (virtio.c has started the
// stream at its header)
void virtioblk_request(int q, int head) {
    int addr, len, flags, next, d, rd, wr, type, sector, i, n, st;
    char *buf;
    rd = 0; wr = 0; d = head;
    while (1) {
        virtio_get_descriptor(q, d, &addr, &len, &flags, &next);
        if (flags & VRF_WRITE) wr = wr + len; else rd = rd + len;
        if (!(flags & VRF_NEXT)) break;
        d = next;
    }
    type = blk_get32();
    blk_get32();                       // reserved
    sector = blk_get32();
    blk_get32();                       // the sector's high word: 0 below 2 TB
    st = BLK_S_OK;
    buf = malloc(wr > rd ? wr + 1 : rd + 1);
    if (type == BLK_T_IN) {
        n = wr - 1;
        if (n < 0 || (n & 511) || blk_host_rw(0, sector, n / 512, buf)) {
            st = BLK_S_IOERR;
            for (i = 0; i < n; ++i) buf[i] = 0;
        }
        if (wr > 0) buf[wr - 1] = st;
        virtio_send_reply(q, head, buf, wr);
        free(buf);
        return;
    }
    if (type == BLK_T_OUT) {
        n = rd - 16;
        for (i = 0; i < n; ++i) buf[i] = virtio_get_byte();
        if (n < 0 || (n & 511) || blk_host_rw(1, sector, n / 512, buf)) st = BLK_S_IOERR;
    } else if (type == BLK_T_FLUSH) {
        if (blk_host_rw(2, 0, 0, buf)) st = BLK_S_IOERR;
    } else {
        st = BLK_S_UNSUPP;             // GET_ID and the rest
    }
    // the status, the last of the bytes it may write (an id left zeros)
    for (i = 0; i < wr; ++i) buf[i] = 0;
    if (wr > 0) buf[wr - 1] = st;
    virtio_send_reply(q, head, buf, wr);
    free(buf);
}
