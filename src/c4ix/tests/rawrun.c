// rawrun.c -- commands up to 1 MB on a disk (plan-fastdisk D5), for
// test-c4pc-ahci.sh:
//
//   rawrun DEV LBA MB SECT   MB MB written to device DEV (hd0 = 0) from
//                            sector LBA by SYS_BLKIO, SECT sectors a call
//                            (to 2048, where the disk takes them), read back
//                            the same way and SECT / 256 at a time (8 at
//                            least), each sector what was written: its
//                            number in its first word, then (n * 31 + i) & 255.
//                            "rawrun ok N" (N sectors), or "rawrun bad ..."
#include "c4ix_user.h"

enum { SYS_BLKIO = 255 };
static int ksys(int num, int a, int b, int c) { return __c4_opcode(c, b, a, num); }

static void fill(char *p, int s, int n) {
    int k, i;
    k = 0;
    while (k < n) {
        p[0] = s; p[1] = s >> 8; p[2] = s >> 16; p[3] = s >> 24;
        i = 4;
        while (i < 512) { p[i] = (s * 31 + i) & 255; ++i; }
        p = p + 512; ++s; ++k;
    }
}
// the first of N sectors from S at P that is not what fill made, or -1
static int check(char *p, int s, int n) {
    int k, i;
    k = 0;
    while (k < n) {
        if ((p[0] & 255) != (s & 255) || (p[1] & 255) != ((s >> 8) & 255) || (p[2] & 255) != ((s >> 16) & 255)) return s;
        i = 4;
        while (i < 512) { if ((p[i] & 255) != ((s * 31 + i) & 255)) return s; ++i; }
        p = p + 512; ++s; ++k;
    }
    return 0 - 1;
}
static int io(int dev, int wr, int lba, int n, char *buf) {
    return ksys(SYS_BLKIO, dev + (wr ? 256 : 0) + (n - 1) * 65536, lba, (int)buf);
}

int main(int argc, char **argv) {
    int dev, lba, end, n, sect, small, s, k, bad;
    char *buf;
    if (argc < 5) { uprintf("usage: rawrun DEV LBA MB SECT\n"); return 2; }
    dev = uatoi(argv[1]); lba = uatoi(argv[2]); n = uatoi(argv[3]) * 2048; sect = uatoi(argv[4]);
    if (sect < 1 || sect > 2048) { uprintf("rawrun: SECT 1 to 2048\n"); return 2; }
    small = sect / 256; if (small < 8) small = 8; if (small > sect) small = sect;
    if (!(buf = malloc(sect * 512))) { uprintf("rawrun: no memory\n"); return 1; }
    end = lba + n;
    s = lba;
    while (s < end) {
        k = end - s < sect ? end - s : sect;
        fill(buf, s, k);
        if (io(dev, 1, s, k, buf) < 0) { uprintf("rawrun bad: write of %d at %d refused\n", k, s); return 1; }
        s = s + k;
    }
    s = lba;
    while (s < end) {
        k = end - s < sect ? end - s : sect;
        if (io(dev, 0, s, k, buf) < 0) { uprintf("rawrun bad: read of %d at %d refused\n", k, s); return 1; }
        if ((bad = check(buf, s, k)) >= 0) { uprintf("rawrun bad: sector %d (read %d at a time)\n", bad, sect); return 1; }
        s = s + k;
    }
    s = lba;
    while (s < end) {
        k = end - s < small ? end - s : small;
        if (io(dev, 0, s, k, buf) < 0) { uprintf("rawrun bad: read of %d at %d refused\n", k, s); return 1; }
        if ((bad = check(buf, s, k)) >= 0) { uprintf("rawrun bad: sector %d (read %d at a time)\n", bad, small); return 1; }
        s = s + k;
    }
    uprintf("rawrun ok %d\n", n);
    return 0;
}
