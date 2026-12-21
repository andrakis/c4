// hvprobe.c -- test-c4pc-ce: what c4pc's hypervisor lets a guest ask
// (docs/c4pc-hypervisor.md, the machine manager's window). Run in a guest,
// as root: hvprobe OTHER, OTHER another machine's id. It asks
//   - STOP and DELETE of OTHER: VM 0's alone, so -1;
//   - BOOTDEV 3: no such device, -1;
//   - BOOTDEV 1 with A1 0 and OTHER in A2 and A3, BOOTDEV 2 with OTHER
//     in A1 to A3, then BOOTDEV 1 with OTHER in A1 to A3 (refused, or this
//     task killed for its root's address): whatever it says, only this
//     machine's boot device may change (vm boots, in VM 0, then names this
//     machine alone, its archive last).
// (no headers, no library: cc builds it alone; IOPERM is system call 244)
enum { R_ID = 0x560, R_A0 = 0x564, R_A1 = 0x568, R_A2 = 0x56c, R_A3 = 0x570, R_CMD = 0x574, R_RES = 0x578,
       C_STOP = 6, C_DELETE = 11, C_BOOTDEV = 36, C4I_MMU = 0x80000,
       SYS_IOPERM = 244, UIOPERM_DEV = 2 };

static int hv(int c, int a0, int a1, int a2, int a3) {
    *(int *)R_A0 = a0; *(int *)R_A1 = a1; *(int *)R_A2 = a2; *(int *)R_A3 = a3;
    *(int *)R_CMD = c;
    return *(int *)R_RES;
}

int main(int argc, char **argv) {
    int o, k;
    if (argc < 2) { printf("usage: hvprobe OTHER\n"); return 2; }
    if (__c4_info() & C4I_MMU) __c4_opcode(0, 0, UIOPERM_DEV, SYS_IOPERM);
    o = 0; k = 0;
    while (argv[1][k] >= '0' && argv[1][k] <= '9') { o = o * 10 + argv[1][k] - '0'; ++k; }
    printf("hvprobe: me %d, other %d\n", *(int *)R_ID, o);
    printf("hvprobe: stop other: %d\n", hv(C_STOP, o, 1, 0, 0));
    printf("hvprobe: delete other: %d\n", hv(C_DELETE, o, 0, 0, 0));
    printf("hvprobe: bootdev 3: %d\n", hv(C_BOOTDEV, 3, 0, 0, 0));
    printf("hvprobe: bootdev disk, other in A2-A3: %d\n", hv(C_BOOTDEV, 1, 0, o, o));
    printf("hvprobe: bootdev archive, other in A1-A3: %d\n", hv(C_BOOTDEV, 2, o, o, o));
    // last: OTHER as the root's address (the device reads it from this
    // task's memory: no such page kills this task, which is all it may do)
    printf("hvprobe: bootdev disk, other in A1-A3: %d\n", hv(C_BOOTDEV, 1, o, o, o));
    return 0;
}
