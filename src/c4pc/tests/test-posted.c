// test-posted -- a processor's posted device writes are all applied, in
// order, before the request after them (src/c4pc/par.c service).
//
// CPU 1 does what C4IX's blk.c does for each disk command: the sector, the
// count and the address written, then a request of CPU 0. The request here
// is the registers read back (no disk is written), while CPU 0 is parked and
// answers as it is asked, and CPU 2 asks it for one thing after another,
// so that it is often looking at CPU 1's queue as CPU 1 fills it. CPU 1
// waits a different while before each. A value that is not the one just written is a
// disk command that would have gone to the wrong sectors or memory.
//
// Run:  ./c4pc-host --cpus 3 --parallel --disk ANY.img test-posted.c4r

enum { BLK_COUNT = 0x540, BLK_SEL = 0x544, BLK_LBA = 0x550, BLK_NSECT = 0x554, BLK_ADDR = 0x558, NTRY = 20000 };

int done;
int bad_lba, bad_n, bad_addr;
int first;

void asker() { int x; while (!done) x = *(int *)BLK_SEL; }

void worker() {
    int i, a, b, c, w;
    for (i = 1; i <= NTRY; i = i + 1) {
        w = i * 7919 % 997;
        while (w) w = w - 1;
        *(int *)BLK_LBA = i;
        *(int *)BLK_NSECT = i + 1;
        *(int *)BLK_ADDR = i + 2;
        // the last first: the one that has had the least time
        c = *(int *)BLK_ADDR;
        a = *(int *)BLK_LBA;
        b = *(int *)BLK_NSECT;
        if (a != i) bad_lba = bad_lba + 1;
        if (b != i + 1) bad_n = bad_n + 1;
        if (c != i + 2) bad_addr = bad_addr + 1;
        if (!first && bad_lba + bad_n + bad_addr) first = i;
    }
    done = 1;
}

int main() {
    if (!*(int *)BLK_COUNT) { printf("test-posted: no disk (--disk FILE)\n"); return 2; }
    if (__c4_cpu_count() < 3) { printf("test-posted: too few processors (--cpus 3)\n"); return 2; }
    if (!__c4_cpu_start(1, (int)&worker, (int)malloc(65536) + 65536) ||
        !__c4_cpu_start(2, (int)&asker, (int)malloc(65536) + 65536)) { printf("test-posted: a processor did not start\n"); return 2; }
    while (!done) __c4_wait((int)&done, 0);
    if (bad_lba + bad_n + bad_addr) {
        printf("test-posted: FAIL of %d: the sector %d times, the count %d, the address %d, the first at %d\n", NTRY, bad_lba, bad_n, bad_addr, first);
        return 1;
    }
    printf("test-posted: all %d had their own sector, count and address\n", NTRY);
    return 0;
}
