// hvcall.h -- a call to the hypervisor's window (0x560, docs/c4pc-hypervisor.md)
// that nothing can come between (plan-spflush). By the window's registers a
// call is five stores and a load (A0-A3, CMD, RES): a task preempted among
// them may find another task's call between them on its processor, or go on
// on another processor, whose window has another's arguments -- its command
// then runs with arguments it never gave. So the call is a record of six
// words { command, A0, A1, A2, A3, answer } in the caller's memory, and one
// store of its address to CMD (0x80000000 | ADDR >> 2): c4pc's hv.c (since
// plan-spflush) and libjs's hv.js run it and put the answer in the record.
// An older hypervisor runs nothing for such a CMD and writes no answer: the
// first call finds the answer word as it left it, and from then on this
// program calls as before. A program includes this once, after
// c4ix_user.h, and has the window (uioperm, root's) as it had.
enum { HVC_A0 = 0x564, HVC_A1 = 0x568, HVC_A2 = 0x56c, HVC_A3 = 0x570, HVC_CMD = 0x574, HVC_RES = 0x578,
       HVC_UNSET = 0 - 1234567890 };
static int hvc_records;                 // 0 not known yet, 1 the hypervisor takes records, 2 it does not
static int hv_call(int c, int a0, int a1, int a2, int a3) {
    int rec[6];
    if (hvc_records != 2) {
        rec[0] = c; rec[1] = a0; rec[2] = a1; rec[3] = a2; rec[4] = a3; rec[5] = HVC_UNSET;
        *(int *)HVC_CMD = ((int)rec >> 2) | (1 << 31);
        if (hvc_records == 1 || rec[5] != HVC_UNSET) { hvc_records = 1; return rec[5]; }
        hvc_records = 2;
    }
    *(int *)HVC_A0 = a0; *(int *)HVC_A1 = a1; *(int *)HVC_A2 = a2; *(int *)HVC_A3 = a3;
    *(int *)HVC_CMD = c;
    return *(int *)HVC_RES;
}
