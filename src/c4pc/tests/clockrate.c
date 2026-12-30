// clockrate -- test-c4pc-clock's program (plan-fastdisk Q5): runs flat out
// for MS ms of the machine's clock (default 3000), the clock read once a
// million cycles, and prints the rate it ran at beside the boot's
// (klog_calibrate's cpms, as cpustat has it), and the CPUs' busy time by
// cpustat over the run: what top and System Monitor would show.
//
//   CR go cpms N               before the run
//   CR done ms M cycles C rate R cpms N busy B permille
//
// R is C / M; N is cpms after the run (the kernel learns it from what the
// CPUs ran, sched.c sched_learn); B is the CPUs' busy cycles over that
// cpms, per mille of M (1000 for one CPU flat out, if cpms is right).
//
//   clockrate s MS             sleeps MS ms (umsleep), between two lines:
//   CR sleep go / CR slept ms M (M by the machine's clock), for the host
//   to time

#include "c4ix_user.h"
#include "cpustat.h"

static struct cpusample s0, s1;

static int now_ms() {
    int t[2];
    uclock(1, t);
    return t[0] * 1000 + t[1] / 1000000;
}

int main(int argc, char **argv) {
    int ms, t0, t, c, i, cpms;
    long long cyc, busy;
    if (argc > 2 && argv[1][0] == 's') {
        ms = uatoi(argv[2]);
        uprintf("CR sleep go\n");
        t0 = now_ms();
        umsleep(ms);
        uprintf("CR slept ms %d\n", now_ms() - t0);
        return 0;
    }
    ms = argc > 1 ? uatoi(argv[1]) : 3000;
    cpu_sample(&s0);
    cpms = s0.h.cpms;
    uprintf("CR go cpms %d\n", cpms);
    cyc = 0;
    t0 = now_ms();
    t = t0;
    while (t - t0 < ms) {
        c = __c4_cycles();
        while (__c4_cycles() - c < 1000000) ;
        cyc = cyc + (__c4_cycles() - c);
        t = now_ms();
    }
    cpu_sample(&s1);
    cpms = s1.h.cpms;
    busy = 0;
    i = 0;
    while (i < s1.h.ncpu) {
        busy = busy + (s1.h.cbusy[i] - s0.h.cbusy[i]);
        ++i;
    }
    t = t - t0;
    uprintf("CR done ms %d cycles %d rate %d cpms %d busy %d permille\n", t, (int)(cyc / 1000), (int)(cyc / t),
            cpms, cpms > 0 ? (int)(busy * 1000 / ((long long)cpms * t)) : 0);
    return 0;
}
