// dbench -- plan-fastdisk's measurements of C4IX's disk path
//
//   dbench w FILE MB BUF     write MB MB to FILE, BUF bytes a write()
//   dbench r FILE BUF        read FILE to its end, BUF bytes a read()
//   dbench rw DEV MB SECT    raw: MB MB to device DEV (hd1 = 1) by SYS_BLKIO, SECT sectors a call (to 2048 where the disk takes 1 MB: blk_run), from sector 2048
//   dbench rr DEV MB SECT    raw reads, the same
//
// Each prints the wall ms, KB/s, and where the machine's time went: each
// CPU's busy and idle cycles (cpustat), the ms it napped, and the tasks
// that used the most (user, kernel) in that time.

#include "c4ix_user.h"
#include "cpustat.h"

enum { SYS_BLKIO = 255 };
static int ksys(int num, int a, int b, int c) { return __c4_opcode(c, b, a, num); }

static struct cpusample s0, s1;

static int now_ms() {
    int t[2];
    uclock(1, t);
    return t[0] * 1000 + t[1] / 1000000;
}

static int kc(long long v) { return (int)(v / 1000); }

static void report(char *what, int kb, int ms) {
    int i, k, j, cpms, busy, idle, nap, u, kern;
    cpms = s1.h.cpms;
    if (ms < 1) ms = 1;
    uprintf("DB %s: %d KB in %d ms, %d KB/s\n", what, kb, ms, (int)((long long)kb * 1000 / ms));
    uprintf("DB   cpms %d (cycles a ms), cpus %d\n", cpms, s1.h.ncpu);
    i = 0;
    while (i < s1.h.ncpu) {
        busy = kc(s1.h.cbusy[i] - s0.h.cbusy[i]);
        idle = kc(s1.h.cidle[i] - s0.h.cidle[i]);
        nap = s1.h.cnap[i] - s0.h.cnap[i];
        uprintf("DB   cpu%d busy %d kcyc (%d ms) idle %d kcyc (%d ms) napped %d ms\n", i, busy,
                cpms ? (int)((long long)busy * 1000 / cpms) : 0, idle,
                cpms ? (int)((long long)idle * 1000 / cpms) : 0, nap);
        ++i;
    }
    k = 0;
    while (k < s1.h.ntasks && k < CPU_MAXT) {
        j = cpu_find(&s0, s1.t[k].id);
        u = kc(s1.t[k].user - (j >= 0 ? s0.t[j].user : 0));
        kern = kc(s1.t[k].kernel - (j >= 0 ? s0.t[j].kernel : 0));
        if (u + kern > 1000 && !cpu_isidle(&s1, s1.t[k].id))
            uprintf("DB   task %d %s user %d kcyc kernel %d kcyc\n", s1.t[k].id, s1.t[k].name, u, kern);
        ++k;
    }
}

static int fill(char *b, int n) {
    int i;
    i = 0;
    while (i < n) { b[i] = (char)(i * 7 + (i >> 9)); ++i; }
    return n;
}

int main(int argc, char **argv) {
    char *buf;
    int fd, mb, bs, t0, t1, n, total, kb, dev, sect, lba, end, r, wr;
    if (argc < 4) {
        ufprintf(STDERR, "dbench w FILE MB BUF | r FILE BUF | rw DEV MB SECT | rr DEV MB SECT\n");
        return 2;
    }
    if (argv[1][0] == 'w' && argc >= 5) {
        mb = uatoi(argv[3]); bs = uatoi(argv[4]);
        buf = malloc(bs); fill(buf, bs);
        fd = uopen(argv[2], O_WR | O_CREATE | O_TRUNCATE);
        if (fd < 0) { ufprintf(STDERR, "dbench: cannot make %s\n", argv[2]); return 1; }
        total = 0; kb = mb * 1024;
        cpu_sample(&s0); t0 = now_ms();
        while (total < mb * 1048576) {
            n = write(fd, buf, bs);
            if (n != bs) { ufprintf(STDERR, "dbench: write gave %d\n", n); break; }
            total = total + bs;
        }
        kb = total / 1024;
        uclose(fd);
        t1 = now_ms(); cpu_sample(&s1);
        report("write", kb, t1 - t0);
        return 0;
    }
    if (argv[1][0] == 'r' && argv[1][1] == 0) {
        bs = uatoi(argv[3]);
        buf = malloc(bs);
        fd = uopen(argv[2], O_RD);
        if (fd < 0) { ufprintf(STDERR, "dbench: cannot open %s\n", argv[2]); return 1; }
        total = 0;
        cpu_sample(&s0); t0 = now_ms();
        while ((n = uread(fd, buf, bs)) > 0) total = total + n / 512;
        uclose(fd);
        t1 = now_ms(); cpu_sample(&s1);
        report("read", total / 2, t1 - t0);
        return 0;
    }
    if (argv[1][0] == 'r' && (argv[1][1] == 'w' || argv[1][1] == 'r') && argc >= 5) {
        wr = argv[1][1] == 'w';
        dev = uatoi(argv[2]); mb = uatoi(argv[3]); sect = uatoi(argv[4]);
        if (sect < 1 || sect > 2048) { ufprintf(STDERR, "dbench: SECT 1 to 2048\n"); return 2; }
        buf = malloc(sect * 512); fill(buf, sect * 512);
        lba = 2048; end = lba + mb * 2048;
        cpu_sample(&s0); t0 = now_ms();
        while (lba < end) {
            r = ksys(SYS_BLKIO, dev + (wr ? 256 : 0) + (sect - 1) * 65536, lba, (int)buf);
            if (r < 0) { ufprintf(STDERR, "dbench: blkio failed at %d\n", lba); break; }
            lba = lba + sect;
        }
        t1 = now_ms(); cpu_sample(&s1);
        report(wr ? "raw write" : "raw read", (lba - 2048) / 2, t1 - t0);
        return 0;
    }
    ufprintf(STDERR, "dbench: what?\n");
    return 2;
}
