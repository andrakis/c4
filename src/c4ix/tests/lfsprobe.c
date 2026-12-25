// lfsprobe.c -- a file's positions past 2 and 4 GB, for test-c4ix-lfs.sh
// (plan-2gb A2, docs/c4ix-lfs.md): SYS_LSEEK64 to a place given in MB,
// then a read or a write there, and the size the kernel says.
//
//   lfsprobe FILE size                the size, from ST_SIZE_LO/HI: "size HI LO" (hex)
//   lfsprobe FILE read MB N           N bytes at MB, printed: "read MB TEXT" ('.' for a 0)
//   lfsprobe FILE write MB TEXT       TEXT written at MB: "wrote MB N"
//   lfsprobe FILE back MB K           seek to MB, then K bytes back (SEEK_CUR): "at HI LO"
// "refused ..." where the kernel says no (a seek, or a short read or write).
#include "c4ix_user.h"

// MB as a position: its two 32-bit words, low then high
static void at(int *pos, int mb) {
    pos[0] = (mb & 4095) << 20;
    pos[1] = (mb >> 12) & 0x7FFFFFFF;
}
// "HI LO", LO as 8 hex digits: two halves, so that a word with bit 31 set
// prints the same at either word size
static void hilo(char *tag, int hi, int lo) {
    uprintf("%s %x %04x%04x\n", tag, hi & 0x7FFFFFFF, (lo >> 16) & 0xFFFF, lo & 0xFFFF);
}
static int seek_mb(int fd, int mb) {
    int pos[2];
    at(pos, mb);
    return ulseek64(fd, pos, 0);
}

int main(int argc, char **argv) {
    int fd, mb, n, i, k, pos[2], st[ST_WORDS];
    char buf[256];
    if (argc < 3) { uprintf("usage: lfsprobe FILE size|read MB N|write MB TEXT|back MB K\n"); return 2; }
    if (!ustrcmp(argv[2], "size")) {
        if (ustat2(argv[1], st, ST_WORDS) < 0) { uprintf("refused stat\n"); return 1; }
        hilo("size", st[ST_SIZE_HI], st[ST_SIZE_LO]);
        return 0;
    }
    if (argc < 5) { uprintf("lfsprobe: %s wants two more words\n", argv[2]); return 2; }
    mb = uatoi(argv[3]);
    fd = uopen(argv[1], !ustrcmp(argv[2], "write") ? O_RDWR : O_RD);
    if (fd < 0) { uprintf("refused open\n"); return 1; }
    if (seek_mb(fd, mb) < 0) { uprintf("refused seek %d\n", mb); uclose(fd); return 1; }
    if (!ustrcmp(argv[2], "read")) {
        n = uatoi(argv[4]);
        if (n > 255) n = 255;
        if (uread(fd, buf, n) != n) { uprintf("refused read %d\n", mb); uclose(fd); return 1; }
        i = 0;
        while (i < n) { if (!buf[i]) buf[i] = '.'; ++i; }
        buf[n] = 0;
        uprintf("read %d %s\n", mb, buf);
    } else if (!ustrcmp(argv[2], "write")) {
        n = ustrlen(argv[4]);
        if ((k = write(fd, argv[4], n)) != n) { uprintf("refused write %d (%d)\n", mb, k); uclose(fd); return 1; }
        uprintf("wrote %d %d\n", mb, n);
    } else if (!ustrcmp(argv[2], "back")) {
        pos[0] = 0 - uatoi(argv[4]); pos[1] = 0 - 1;
        if (ulseek64(fd, pos, 1) < 0) { uprintf("refused back\n"); uclose(fd); return 1; }
        hilo("at", pos[1], pos[0]);
    } else { uprintf("lfsprobe: no %s\n", argv[2]); uclose(fd); return 2; }
    if (uclose(fd) < 0) { uprintf("refused close\n"); return 1; }
    return 0;
}
