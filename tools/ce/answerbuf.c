// answerbuf.c -- test-c4pc-answerbuf: a hypervisor command whose answer
// buffer is not memory (past the machine's end) is answered -1, not done
// (pc/hv.c: dev_dma_probe's result). Run in VM 0 with no MMU (a plain
// machine: the probe's range check, not a page fault). It asks INFO,
// NETINFO and LOG twice each: into a buffer of its own (a length), then
// into an address past VM 0's memory (-1).
// (no headers, no library: cc builds it alone)
enum { R_A0 = 0x564, R_A1 = 0x568, R_A2 = 0x56c, R_A3 = 0x570, R_CMD = 0x574, R_RES = 0x578,
       C_INFO = 10, C_LOG = 17, C_NETINFO = 28, NOWHERE = 0x7ff00000 };

static int hv(int c, int a0, int a1, int a2, int a3) {
    *(int *)R_A0 = a0; *(int *)R_A1 = a1; *(int *)R_A2 = a2; *(int *)R_A3 = a3;
    *(int *)R_CMD = c;
    return *(int *)R_RES;
}

int main() {
    char *b;
    b = (char *)malloc(8192);
    printf("answerbuf: info, its own buffer: %d\n", hv(C_INFO, 0, (int)b, 4096, 0));
    printf("answerbuf: info, no memory: %d\n", hv(C_INFO, 0, NOWHERE, 4096, 0));
    printf("answerbuf: netinfo, its own buffer: %d\n", hv(C_NETINFO, (int)b, 4096, 0, 0));
    printf("answerbuf: netinfo, no memory: %d\n", hv(C_NETINFO, NOWHERE, 4096, 0, 0));
    printf("answerbuf: log, its own buffer: %d\n", hv(C_LOG, (int)b, 4096, 0, 0));
    printf("answerbuf: log, no memory: %d\n", hv(C_LOG, NOWHERE, 4096, 0, 0));
    return 0;
}
