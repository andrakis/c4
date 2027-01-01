//
// C4IX scheduler.
//
// Every switch runs inside a trap handler -- the soft trap that
// sched_yield raises, or the cycle interrupt that gives preemption.
// c4m's trap() builds the handler an ordinary frame whose ARGUMENTS
// are the interrupted registers; assigning to those parameters and
// returning (through TLEV) IS the context switch.
//
// (There was a second backend, for plain c4, which has no traps: a
// cooperative switch through a trampoline LEV. No host ever reached it
// -- plain c4 runs C4IX only through c4m.c, so C4IX always sees c4m --
// and it went, with the systable it needed, in docs/c4ix-cpu.md step 10.
// src/tests/test_coop_switch.c still shows the trick.)
//
// Fresh tasks are forged SV_FRAME states: the fake pair sends control
// into task_shim, which calls the real entry and turns its return
// value into task_exit.
//

#include "c4ix.h"


// Idle backoff, in microseconds: how long the idle task sleeps when
// every other task is parked waiting on the outside world.
// With nobody reading the console, nothing can come from outside that a
// task is waiting for, and the idle task naps straight to the next
// deadline -- but no longer than IDLE_NAP_LONG, so a Ctrl-C, or a host
// whose sleep does not end early for one, is still seen promptly.
enum { IDLE_NAP_MIN = 100, IDLE_NAP_MAX = 20000, IDLE_NAP_LONG = 100000 };
// a guest's tasks (tr_tick): the record's sizes, its call, the hypervisor's window
enum { TR_HEAD = 64, TR_ENTRY = 128, TR_MAXT = 128, TR_EVERY = 1000, TR_C_TASKS = 52, TR_I_HVG = 0x800000,
       TR_HV_CMD = 0x574, TR_UNSET = 0 - 1234567890 };

// The context the machine booted in, which waits for the end once the
// scheduler runs (sched_run), and the task that runs when nothing else
// can (sched_idle). The idle task is never in the round-robin: sched_pick
// gives it the machine only when no other task can have it, so a busy
// task's syscalls do not each pass through it on the way back.
// (CPU 0's. Every other CPU has an idle task of its own: cpu_self->idle.)
static struct task *kernel_task;
static struct task *idle_task;
static int sched_idle(int argc, int argv);
static int sched_unblocked(struct task *n);
static int sched_napto;         // CPU 0's idle loop naps until this ms (0: it does not)
static int sched_pipesready(struct task *t);
static int sched_pipegen;       // bumped by every pipe's write and last writer's close (sched_events)
static void sched_banner();
static int sched_interval;   // preemption interval, 0 = none
// A turn is also this many ms of the machine's clock at most. The slice
// is counted in cycles, and a device's work costs the machine none: a
// task whose time goes in a disk's commands (vm mkdisk's 1 GB, a MB a
// write) made a few thousand cycles of kernel code a write, and so ran
// on for seconds of the clock on one slice, the desktop and every other
// task on its CPU waiting until it was done. The turn's start by the
// clock, each CPU's (the trap's own __time(): nothing more is read)
enum { SCHED_TURN_MS = 20 };
static int sched_slice0ms[CPU_MAX];

// ---- processors (docs/c4ix-smp.md S3) ----
//
// What was the scheduler's own state -- the running task, the trap
// flag, the mask depth, the accounting stamps -- is each CPU's: struct
// cpu (c4ix.h), at cpu_self. On one CPU that is cpu_boot, and nothing
// else here changes: every test below of smp_ncpu fails, and the code
// is the code it was. Under SMP cpu_self is the CPU-local window, and:
//
// - The KERNEL LOCK (bkl_*) serializes the kernel. The trap handler
//   holds it from entry to exit; sched_lock takes it outside the
//   handler; a kernel task holds it the whole time it runs, since
//   kernel tasks call the kernel directly. User tasks run without it,
//   at once, one per CPU. Idle tasks run without it too, and take
//   sched_lock where they look at the kernel.
// - Kernel tasks run on CPU 0 only; each idle task on its own CPU.
// - A task that some CPU may still be standing on (oncpu) is neither
//   resumed elsewhere nor freed. A CPU is on the stack of the task it
//   switches out until its trap returns, so the mark is cleared at that
//   CPU's next trap, or when its idle loop next looks (smp_settle).
// - A CPU with nothing to run parks, CPU 0 in its idle task's nap and
//   the others in CWAI; a trap that leaves work some idle CPU could do
//   sends it an IPI (smp_kick), which arrives as a cycle interrupt.
#define sched_lockdepth (cpu_self->lockdepth)
#define acct_in (cpu_self->acct_in)
#define acct_out (cpu_self->acct_out)
#define sched_slice0 (cpu_self->slice0)
#define sched_resched (cpu_self->resched)
#define sched_dying (cpu_self->dying)
#define sched_dying_code (cpu_self->dying_code)

struct cpu *cpu_self;
static struct cpu cpu_boot;
int smp_ncpu;
static int smp_idlemask;             // the CPUs running their idle tasks, bit k for CPU k
#define SMP_IDLE(k, on) (smp_idlemask = (on) ? smp_idlemask | (1 << (k)) : smp_idlemask & ~(1 << (k)))
static int smp_park[CPU_MAX];        // what an idle CPU parks on: an IPI wakes it, and a switch
                                     // back to its idle task makes it 1 (smp_ap)
static int smp_stack[CPU_MAX];       // each other CPU's boot stack, its idle task's
static struct task *smp_idle_t[CPU_MAX];   // ... and that idle task
static int smp_stopping;             // shutdown: the other CPUs halt
static int smp_halted;               // ... and count themselves out
static int smp_slots;                // library slots given out (loader.c)
// Spins before a CPU parks on a lock: a hold is usually a syscall's
// worth, much less than a park and a wake.
enum { BKL_SPIN = 64, SMP_STACK_BYTES = 65536 };

void sched_early() {
    cpu_self = &cpu_boot;
}

// ---- locks ----
//
// A kernel lock is two words: 1 + the CPU holding it (0 if none), and
// its holds, nested, so a CPU can take one it has. A CPU spins a little
// on one held elsewhere, then parks in CWAI until the holder lets go.
// On one CPU there is no other CPU to lock against, and these only mask
// preemption (below).
int klock_spin(int *lk) {
    int me, o, spin;
    if (smp_ncpu < 2) return 0;
    me = cpu_self->id + 1;
    if (lk[0] == me) { ++lk[1]; return 0; }
    spin = 0;
    while ((o = __c4_cas((int)lk, 0, me))) {
        if (++spin > BKL_SPIN) { __c4_wait((int)lk, o); spin = 0; }
    }
    lk[1] = 1;
    return 0;
}

int klock_let(int *lk) {
    if (smp_ncpu < 2) return 0;
    if (--lk[1]) return 0;
    __c4_xchg((int)lk, 0);
    __c4_wake((int)lk, 1);
    return 0;
}

// A lock is the CPU's, not the task's: taken again on the CPU that holds
// it, it is had at once. So whoever holds one is not to be switched out
// while it does -- outside the trap handler, which nothing preempts, that
// is a kernel task, and the clock would switch it out where it stood. A
// trap of the task switched in then took the lock as its own, and went
// through what the kernel task was halfway through: init's mmu_valloc,
// its scan of the window half done, gave a new task's image the page a
// program's malloc had just been given there (the program's write then
// killed it, "the kernel's, for a task being made"). On one CPU, where
// the lock itself is nothing, the same. So outside the handler a lock
// masks preemption while it is held, as sched_lock does.
//
// The mask holds the clock back, but not an IPI or the display's
// interrupt (c4m.js boundary): they land wherever this CPU stands, and
// outside the handler that is a whole trap. One that landed while a lock
// was half taken or half let go -- its owner word set and its count not
// yet, its count down to 0 and its word not yet cleared, the mask not
// yet raised or already lowered -- ran the handler's own take and drop
// of the kernel lock on top of it: the drop let go of a lock the code
// below still thought it had, or the lock stayed held while the handler
// switched this CPU to another task. On four CPUs, every CPU parked
// (test-c4ix-smp's busybox -- httpd forking -- at some quanta). So
// cpu_self->lkop says a lock is changing hands here, and a trap that
// lands then is a nested one (sched_trap): it does what an IPI inside the
// handler does, and the rest waits for the next look. The mask's depth
// counts the lock from before it is taken until after it is let go.
int klock_take_slow(int *lk) {
    // masked first and unmasked last: the clock, and a signal, wait for the
    // mask; a trap that lkop turns into a nested one would be lost
    if (sched_lockdepth == 0 && sched_interval) __c4_configure(C4IX_CONF_INTERVAL, 0);
    ++cpu_self->lkop;
    ++sched_lockdepth;
    klock_spin(lk);
    --cpu_self->lkop;
    return 0;
}

int klock_drop_slow(int *lk) {
    ++cpu_self->lkop;
    klock_let(lk);
    --sched_lockdepth;
    --cpu_self->lkop;
    if (sched_lockdepth == 0 && sched_interval) __c4_configure(C4IX_CONF_INTERVAL, sched_interval);
    return 0;
}

// The big one, the KERNEL LOCK: everything in the kernel but what has a
// lock of its own -- so far, the tasks' memory (task.c, umem_lock), which
// a program's malloc and free reach without it (sched_trap's light path).
int sched_bkl[2];
int sched_lightcpu[CPU_MAX];
// It is taken in turns when it is wanted. A CPU that let it go took it
// again a few instructions later, at its task's next syscall, while one
// parked waiting for it was still being woken: so a task writing a disk
// (vm mkdisk, a syscall after another, each holding the lock some ms)
// had it for as long as it wrote, 30 s, and the desktop and the shells on
// the other CPU waited all that time for theirs. So a CPU that has parked
// on it says so here (1 + its id), and a CPU coming to take it afresh
// while another is owed it waits until that one has had it.
static int bkl_owed;
// how long a CPU spins for its turn before it parks: the other's hold is a
// syscall or two, much less than a park and a wake on both sides
enum { BKL_OWED_SPIN = 4096 };
static void bkl_take() {
    int me, o, w, spin;
    if (smp_ncpu < 2) return;
    me = cpu_self->id + 1;
    if (sched_bkl[0] == me) { ++sched_bkl[1]; return; }
    spin = 0;
    while ((w = bkl_owed) && w != me) {
        if (++spin > BKL_OWED_SPIN) { __c4_wait((int)&bkl_owed, w); spin = 0; }
    }
    spin = 0;
    while ((o = __c4_cas((int)sched_bkl, 0, me))) {
        if (++spin > BKL_SPIN) { __c4_cas((int)&bkl_owed, 0, me); __c4_wait((int)sched_bkl, o); spin = 0; }
    }
    sched_bkl[1] = 1;
    if (bkl_owed == me) { __c4_xchg((int)&bkl_owed, 0); __c4_wake((int)&bkl_owed, 0); }
}
// Whether this CPU holds the kernel lock: the MMU swaps only then (mmu.c)
static void bkl_drop() { klock_let(sched_bkl); }

// Whether N may run on CPU K by its mask (pin, SYS_AFFINITY). A mask
// naming no CPU this machine has is no mask at all.
static int sched_allows(struct task *n, int k) {
    int m;
    if (!n->cpumask) return 1;
    m = n->cpumask & ((1 << smp_ncpu) - 1);
    return !m || (m & (1 << k)) != 0;
}

// Is N held (mmu.c, load control), or parked (sys.c: a game Alt+Tab put
// in the background)? Not with a signal to take: it runs to take it.
#define sched_held(n) (((n)->tflags & (TF_HELD | TF_PARKED)) && !((n)->tflags & TF_SIG))

// Whether this CPU may run N: not while another CPU is on its stack,
// an idle task only on its own CPU, a kernel task only on CPU 0, and a
// pinned task only on its CPUs; and no CPU a task held.
static int sched_mine_smp(struct task *n) {
    int me;
    me = cpu_self->id + 1;
    if (n->oncpu && n->oncpu != me) return 0;
    if (n->cpuidle) return n->cpuidle == me;
    if (n->privs == PRIV_KERNEL) return me == 1;
    return sched_allows(n, me - 1);
}
#define sched_mine(n) (!sched_held(n) && (smp_ncpu < 2 || sched_mine_smp(n)))

// This CPU is off the stack of the task it last switched out. Under the
// lock: at a trap's start, or in an idle loop.
static void smp_settle() {
    struct task *p;
    if (!(p = cpu_self->prev)) return;
    if (p != sched_cur && p->oncpu == cpu_self->id + 1) p->oncpu = 0;
    cpu_self->prev = 0;
}

int task_busy(struct task *t) {
    if (t->nthreads) return 1;            // its threads are in its memory still
    if (smp_ncpu < 2) return t == sched_cur;
    return t->oncpu != 0;
}

// what ps and top say a task runs on
int task_cpu(struct task *t) {
    if (t->state != TS_RUNNING) return 0 - 1;
    if (smp_ncpu < 2) return 0;
    return t->oncpu - 1;
}

// A shared library's __c4_dbase slot, one word of the window: every CPU
// points it at the data of the task it runs (loader_switch)
int smp_slot_alloc() {
    if (smp_slots >= CPU_SLOTS) return 0;
    ++smp_slots;
    return CPU_WINDOW + (CPU_SLOT0 + smp_slots - 1) * sizeof(int);
}

// An idle CPU other than this one that N may run on, the highest, or -1
static int smp_idlefor(struct task *n) {
    int k;
    k = smp_ncpu - 1;
    while (k >= 0) {
        if (k != cpu_self->id && (smp_idlemask & (1 << k)) && sched_allows(n, k)) return k;
        --k;
    }
    return 0 - 1;
}

// ---- the queues ----
//
// A task is on the queue its state says, and what the scheduler looks at is the
// queues, not the table: on a machine with many tasks and few of them ready the
// walks were most of a switch's cost, a yield with 50 asleep four times one alone.
//
//   Q_READY  ready, oldest first. A task goes on the tail as it is preempted or woken,
//            so the turns go round; each CPU takes the first it may run (sched_mine:
//            pins, a task still on another's stack, kernel tasks CPU 0's, the held).
//   Q_SLEEP  on the clock alone, soonest first: one compare says if anyone is due.
//   Q_POLL   what nothing says has arrived, because the host writes it: an event in
//            a window's ring (SYS_EVWAIT), the console's input. Looked at each ms.
//   Q_PIPE   blocked reading a pipe, on the pipe's own list: woken by a write, and by
//            the last writer's close (sched_pipewake); or blocked writing one that is
//            full (block_pos PIPE_WRITER), woken by the read that makes room, and by
//            the last reader's close (vfs.c, "a pipe's bytes").
//
// Every change of state comes through task_state, under the lock. And the walk that
// used to find the ready is kept, each 16 ms, as a watch (sched_tick): a task its state
// says should be on a queue and is not, it puts there, and counts. So a site that
// forgets costs a few ms, not a task that never runs; and the tests fail on the count
// (/proc/meminfo's rqlost).
enum { Q_READY = 1, Q_SLEEP = 2, Q_POLL = 3, Q_PIPE = 4 };
static struct task *rq_head, *rq_tail, *sl_head, *pl_head;
int sched_rqlost;
static int sched_tickms;        // the machine ms it last looked
static int sched_watchms;       // ... and when the watch last walked the table
enum { SCHED_WATCH_MS = 16 };

static void q_off(struct task *t) {
    if (!t->q) return;
    if (t->qprev) t->qprev->qnext = t->qnext;
    else if (t->q == Q_READY) rq_head = t->qnext;
    else if (t->q == Q_SLEEP) sl_head = t->qnext;
    else if (t->q == Q_POLL) pl_head = t->qnext;
    else t->block_vn->waiters = (int)t->qnext;
    if (t->qnext) t->qnext->qprev = t->qprev;
    else if (t->q == Q_READY) rq_tail = t->qprev;
    t->q = 0;
    t->qnext = 0;
    t->qprev = 0;
}

static void rq_add(struct task *t) {
    t->q = Q_READY;
    t->qnext = 0;
    t->qprev = rq_tail;
    if (rq_tail) rq_tail->qnext = t;
    else rq_head = t;
    rq_tail = t;
}

// On a list with no tail kept, at its head
#define Q_PUSH(head, t, which) ((t)->q = (which), (t)->qprev = 0, (t)->qnext = (head), ((head) ? ((head)->qprev = (t)) : 0), (head) = (t))

static void sl_add(struct task *t) {
    struct task *p;
    t->q = Q_SLEEP;
    if (!sl_head || t->ck_wake - sl_head->ck_wake < 0) {
        t->qprev = 0;
        t->qnext = sl_head;
        if (sl_head) sl_head->qprev = t;
        sl_head = t;
        return;
    }
    p = sl_head;
    while (p->qnext && p->qnext->ck_wake - t->ck_wake <= 0) p = p->qnext;
    t->qprev = p;
    t->qnext = p->qnext;
    if (p->qnext) p->qnext->qprev = t;
    p->qnext = t;
}

void task_state(struct task *t, int s) {
    struct task *h;
    sched_lock();
    q_off(t);
    t->state = s;
    if (s == TS_READY) {
        if (!t->cpuidle) rq_add(t);
    } else if (s == TS_SLEEPING) {
        if (t->ev_wait & ~EV_FUTEX) Q_PUSH(pl_head, t, Q_POLL);
        else sl_add(t);
        // CPU 0's idle loop naps to the soonest deadline it knew of, and
        // the other CPUs park with none: one sooner, set on another CPU,
        // ends the nap, or nobody looks until it is over. A task pinned to
        // CPU 1 slept 100 ms, the nap with nobody asleep, for each 3 it
        // asked (test-c4ix-pipewake's writer).
        if (sched_napto && t->ck_wake - sched_napto < 0 && cpu_self->id) { sched_napto = 0; __c4_ipi(0); }
    } else if (s == TS_BLOCKED) {
        // a pty's reader too, unless its read has a deadline (VTIME), which
        // the poll queue's look each ms sees pass
        if (t->block_vn->type == VN_PIPE || ((t->block_vn->type == VN_PTM || t->block_vn->type == VN_PTS) && !t->block_pos)) {
            h = (struct task *)t->block_vn->waiters;
            Q_PUSH(h, t, Q_PIPE);
            t->block_vn->waiters = (int)h;
        } else Q_PUSH(pl_head, t, Q_POLL);
    }
    sched_unlock();
}

void task_unqueue(struct task *t) {
    sched_lock();
    q_off(t);
    sched_unlock();
}

// N can run: its wait is over
static void sched_wakeup(struct task *n) {
    n->ev_wait = 0;
    task_state(n, TS_READY);
    n->woke = 1;
    sched_wake = 1;
}

// Whoever's time has come
#define SCHED_DUE(now) while (sl_head && (now) - sl_head->ck_wake >= 0) sched_wakeup(sl_head)

// A pipe or socket changed (sched_pipegen) on a CPU other than 0: CPU 0's
// idle nap ends, so that its next ms looks at the poll queue (sched_tick).
// The nap was IDLE_NAP_LONG, 100 ms, with nobody reading the console: a
// poller on another task's socket waited out the rest of it -- 101 ms
// for each request on a kept HTTP connection (hload -k). The nap begun on
// CPU 0 itself is the shorter for it (sched_sleep_due).
static void sched_pollkick() {
    if (sched_napto && pl_head) { sched_napto = 0; if (cpu_self->id) __c4_ipi(0); }
}

// ... and the pollers it made ready are woken at once (plan-pgaccel, pollwake).
// A task asleep in SYS_POLL was looked at only by the scheduler's look each
// ms (sched_tick), and its CPU told only after that look: a reply across CPUs
// waited for the next ms, and the one after it for the next. PostgreSQL's
// backend on one CPU and its client on the other, each in poll between
// messages, took twice the time of both on one CPU at 2 CPUs (db32: 283 s
// against 144), and a psql read of 10 MB of blobs 70 s against 11. Here
// each poller is asked what it asks (sys_pollready) and woken if it has
// come, and an idle CPU that may run it is told now (smp_kick). Its evgen is
// left as it was: a poller this look finds not ready yet (a change said
// before its state is all in place, tcp_finin's) is looked at again the next
// ms, as before. Only SYS_POLL's: SYS_EVWAIT's sleepers still wait for the
// look, as their rings are written by the host and nothing here says so.
static void smp_kick(int now);
static void sched_pollwake() {
    struct task *n, *x;
    int woke;
    woke = 0;
    n = pl_head;
    while (n) {
        x = n->qnext;
        if (n->state == TS_SLEEPING && (n->ev_wait & 4) && sys_pollready(n, 1)) {
            sched_wakeup(n);
            woke = 1;
        }
        n = x;
    }
    if (woke && smp_ncpu > 1 && (smp_idlemask & ~(1 << cpu_self->id))) smp_kick(__time());
}

// Data has come to a pipe, or its last writer has gone; or room has, or its
// last reader has gone. Their reads and writes run again, and whoever is too
// late blocks again.
// ... and to a socket, or it changed (net.c): SYS_EVWAIT's sleepers look
// again. Its readers are on the poll queue, looked at each ms.
void sched_netgen() {
    sched_lock();
    ++sched_pipegen;
    if (pl_head) sched_pollwake();
    sched_pollkick();
    sched_unlock();
}

// SYS_POLL is about to look at T's fds: what changes after, its sleep sees
void sched_evmark(struct task *t) {
    t->evgen = sched_pipegen;
}

void sched_pipewake(struct vnode *vn) {
    sched_lock();
    ++sched_pipegen;
    while (vn->waiters) sched_wakeup((struct task *)vn->waiters);
    if (pl_head) sched_pollwake();
    sched_pollkick();
    sched_unlock();
}

// ---- alarms (SYS_ALARM) ----
//
// A task's SIGALRM at a time of the machine's clock, and again every so
// often after, as alarm and setitimer's ITIMER_REAL. The tick looks at
// the soonest only; when it is due, a walk of the table sends each that
// is due and finds the next. A task blocked or asleep is woken for its
// handler (ck_kill), and the call it was in runs again after. With no
// handler, SIGALRM ends the task, as POSIX has it (ck_default_kills,
// c4pc-sigdfl).
static int sched_alarm_at;     // the soonest armed alarm's time, 0 none

static void sched_alarms(int now) {
    struct task *n;
    int next;
    next = 0;
    n = task_head;
    while (n) {
        if (n->al_at && n->state == TS_ZOMBIE) n->al_at = 0;
        if (n->al_at && now - n->al_at >= 0) {
            if (n->al_every) {
                n->al_at = n->al_at + n->al_every;
                if (now - n->al_at >= 0) n->al_at = now + n->al_every;
                if (!n->al_at) n->al_at = 1;
            } else n->al_at = 0;
            ck_kill(n->id, CK_SIGALRM);
        }
        if (n->al_at && (!next || n->al_at - next < 0)) next = n->al_at;
        n = n->next;
    }
    sched_alarm_at = next;
}

// T's alarm in MS (0: off; -1: left as it is), again every EVERY ms
// (0: once). OLD, if given, gets what was left and the interval. The ms
// that were left.
int sched_alarm(struct task *t, int ms, int every, int *old) {
    int now, left;
    sched_lock();
    now = __time();
    left = t->al_at ? t->al_at - now : 0;
    if (t->al_at && left <= 0) left = 1;
    if (old) { old[0] = left; old[1] = t->al_every; }
    if (ms >= 0) {
        t->al_at = ms > 0 ? now + ms : 0;
        if (ms > 0 && !t->al_at) t->al_at = 1;
        t->al_every = ms > 0 && every > 0 ? every : 0;
        if (t->al_at && (!sched_alarm_at || t->al_at - sched_alarm_at < 0)) {
            sched_alarm_at = t->al_at;
            // CPU 0's idle nap ends for it, as for a sleeper (task_state)
            if (sched_napto && t->al_at - sched_napto < 0 && cpu_self->id) { sched_napto = 0; __c4_ipi(0); }
        }
    }
    sched_unlock();
    return left;
}

// a shutdown (sched_halt, below): when it began, its stragglers' last sweep
int sched_halt_how;
int sched_halting;
static int sched_halt_ms;
enum { SCHED_HALT_GRACE = 3000, SCHED_HALT_SWEEP = 100, SCHED_HALT_HOLD = 120000 };
static void sched_halt_sweep(struct task *spare, int kill);
// a task holding the shutdown back (SYS_HALTHOLD) still there: 1
static int sched_holders() {
    struct task *t;
    t = task_head;
    while (t) { if ((t->tflags & TF_HALTHOLD) && t->state != TS_ZOMBIE) return 1; t = t->next; }
    return 0;
}

// ---- the load average (/proc/loadavg, docs/c4ix-metrics.md) ----
//
// Linux's: every 5 s the tasks that could run -- running, or ready and
// waiting for a CPU, the idle tasks not counted -- are folded into three
// averages that forget at 1, 5 and 15 minutes' rates. Fixed point, 11
// bits of fraction, with Linux's constants (1/exp(5s/1min) and so on, in
// those bits). Intervals the machine slept through (no trap came, so no
// tick) are folded in when it wakes, with the count it has then.
enum { LOAD_FSHIFT = 11, LOAD_ONE = 2048, LOAD_EVERY = 5000, LOAD_EXP1 = 1884, LOAD_EXP5 = 2014, LOAD_EXP15 = 2037 };
static int sched_load[3];
static int sched_loadms;
static int sched_ldecay(int load, int e, int n) {
    long long v;
    v = (long long)load * e + (long long)n * LOAD_ONE * (LOAD_ONE - e);
    return (int)(v >> LOAD_FSHIFT);
}
// the tasks that could run now
static int sched_runnable() {
    struct task *t;
    int n;
    n = 0;
    t = task_head;
    while (t) {
        if (!t->cpuidle && (t->state == TS_READY || t->state == TS_RUNNING)) ++n;
        t = t->next;
    }
    return n;
}
static void sched_loadcalc(int now) {
    int n, k;
    n = sched_runnable();
    k = 0;
    while (now - sched_loadms >= LOAD_EVERY && k < 720) {
        sched_load[0] = sched_ldecay(sched_load[0], LOAD_EXP1, n);
        sched_load[1] = sched_ldecay(sched_load[1], LOAD_EXP5, n);
        sched_load[2] = sched_ldecay(sched_load[2], LOAD_EXP15, n);
        sched_loadms = sched_loadms + LOAD_EVERY;
        ++k;
    }
    // asleep for more than an hour: the averages have forgotten it all
    if (now - sched_loadms >= LOAD_EVERY) sched_loadms = now;
}

static void tr_tick(int now);
static int tr_on, tr_lastms;

// Each ms of the machine's clock, by whoever has the lock first
static void sched_tick(int now) {
    struct task *n, *x;
    int s;
    sched_tickms = now;
    if (!sched_loadms) sched_loadms = now;
    else if (now - sched_loadms >= LOAD_EVERY) sched_loadcalc(now);
    SCHED_DUE(now);
    if (sched_alarm_at && now - sched_alarm_at >= 0) sched_alarms(now);
    // a shutdown's stragglers (sched_halt)
    if (sched_halting && now - sched_halting >= SCHED_HALT_GRACE && now - sched_halt_ms >= SCHED_HALT_SWEEP &&
        (now - sched_halting >= SCHED_HALT_HOLD || !sched_holders())) {
        sched_halt_ms = now;
        sched_halt_sweep(0, 1);
    }
    n = pl_head;
    while (n) {
        x = n->qnext;
        sched_unblocked(n);
        n = x;
    }
    // Alt+Tab, while a game has the display over the desktop (sys.c)
    if (disp_armed) sys_display_tick();
    // a guest's tasks for VM 0's vmtop, once a second while it asks (below)
    if (tr_on != 2 && now - tr_lastms >= TR_EVERY) tr_tick(now);
    // the watch: a walk of the whole table, for what should never be
    if (now - sched_watchms < SCHED_WATCH_MS) return;
    sched_watchms = now;
    n = task_head;
    while (n) {
        s = n->state;
        if (!n->q && !n->cpuidle && (s == TS_READY || s == TS_SLEEPING || s == TS_BLOCKED)) {
            if (!sched_rqlost) klog("sched: task %d (%s) in state %d was on no queue\n", n->id, n->name, s);
            ++sched_rqlost;
            task_state(n, s);
            sched_wake = 1;
        } else if (n->q == Q_PIPE && vfs_readable(n->block_vn, n->block_pos)) {
            if (!sched_rqlost) klog("sched: task %d (%s) was left waiting for a pipe that is ready\n", n->id, n->name);
            ++sched_rqlost;
            sched_wakeup(n);
        } else if (n->q == Q_POLL && n->state == TS_SLEEPING && (n->ev_wait & 2) && n->evgen == sched_pipegen &&
                   sched_pipesready(n)) {
            if (!sched_rqlost) klog("sched: task %d (%s) was left asleep with a pipe it reads ready\n", n->id, n->name);
            ++sched_rqlost;
            sched_wakeup(n);
        }
        n = n->next;
    }
}

// Work some idle CPU could do: an IPI to one for each task ready, among
// the CPUs it may run on. Kernel tasks are CPU 0's. Under the lock, at the end
// of a trap, when some CPU is idle and something has changed: a switch, or
// sched_wake. Each millisecond of the machine's clock it looks anyway, for what
// nothing says: a sleeper's time come, an event in a window's ring, which the
// host writes. A walk at every trap made a getpid with 50 tasks asleep cost 6
// times what it did alone. A millisecond is 100,000 cycles at 100 MHz, two
// slices, in which the CPU running would be picking for itself anyway.
int sched_wake;
static int smp_kickms;          // the machine ms it last looked

static void smp_kick(int now) {
    struct task *n;
    int k, me;
    me = cpu_self->id;
    n = rq_head;
    while (n && (smp_idlemask & ~(1 << me))) {
        if (!n->cpuidle && !n->oncpu && !sched_held(n)) {
            if (n->privs == PRIV_KERNEL) {
                if (me != 0 && (smp_idlemask & 1)) { __c4_ipi(0); SMP_IDLE(0, 0); }
            } else if ((k = smp_idlefor(n)) >= 0) { __c4_ipi(k); SMP_IDLE(k, 0); }
        }
        n = n->qnext;
    }
}

// Something this CPU could run now: an idle loop asks, under the lock,
// before it parks
static int sched_ready_here() {
    struct task *n;
    int now;
    now = __time();
    if (now != sched_tickms) sched_tick(now);
    else SCHED_DUE(now);
    n = rq_head;
    while (n) {
        if (!n->cpuidle && sched_mine(n)) return 1;
        n = n->qnext;
    }
    // Ready, but not for this CPU: a task pinned to another, which this
    // look may have just woken. That CPU is parked, and nothing else would
    // tell it until this one trapped again, after its nap: 100 ms for each
    // 3 ms sleep of a task pinned to CPU 1 (test-c4ix-pipewake's writer).
    if (rq_head && smp_ncpu > 1) smp_kick(now);
    return 0;
}

// ---- accounting ----
//
// Every cycle belongs to someone (docs/c4ix-cpu.md). From the end of one
// trap to the start of the next, the running task ran its own code; from
// the start of a trap to its end the kernel ran on behalf of the task that
// trapped. So the handler reads the counter twice, and the two differences
// are the whole of it: no per-switch stamps, and nothing the kernel does
// goes to whichever task happened to be switched in afterwards.
//
// The idle loop's cycles are idle time, and so is the time it naps, during
// which the counter stands still: that is counted in machine milliseconds,
// so System Monitor can weigh the two together.
//
// The differences are words, and the VM's counter wraps -- a difference
// is right modulo the word as long as it is less than half of it, and a
// trap at least every preemption slice sees to that.
// (acct_in and acct_out, the two readings, are each CPU's: struct cpu)
static int acct_napms;
// And by CPU (docs/c4ix-smp.md S4): the cycles each ran, busy (every
// task but its idle task) or idle, and the machine ms it parked, which
// for CPU 0 are acct_napms. Added to with the tasks' own, under the
// kernel lock; a parked CPU adds its own ms.
static long long acct_cbusy[CPU_MAX];
static long long acct_cidle[CPU_MAX];
static int acct_cnap[CPU_MAX];
// ... and of each CPU's busy cycles, the kernel's part: its trap handler's,
// from a trap's start to its end (/proc/stat's system; the rest is user)
static long long acct_ckern[CPU_MAX];

// The cycles the busiest CPU has run its tasks since the last asking: how long
// that was, in the cycles it had. The machine's clock is no measure of them:
// on threads a CPU runs what its host gives it, however many MHz it says.
static int sched_lastbusy[CPU_MAX];
int sched_busiest() {
    int k, b, d, most;
    most = 0;
    k = 0;
    while (k < smp_ncpu) {
        b = (int)acct_cbusy[k];
        d = b - sched_lastbusy[k];
        sched_lastbusy[k] = b;
        if (d > most) most = d;
        ++k;
    }
    return most;
}

// D cycles run on this CPU since the last trap ended, K of them the trap's
static void acct_cpu(struct task *t, int d, int k) {
    if (t->cpuidle) acct_cidle[cpu_self->id] = acct_cidle[cpu_self->id] + d;
    else {
        acct_cbusy[cpu_self->id] = acct_cbusy[cpu_self->id] + d;
        acct_ckern[cpu_self->id] = acct_ckern[cpu_self->id] + k;
    }
}

// Under SMP an idle CPU's park or nap ends when it is woken, which is an
// IPI: its trap switches to the work at once, before the idle loop's next
// line, so the park is closed in the trap, or by that line if it comes
// first. (Closed by the loop alone, it was charged the time the CPU then
// spent running tasks too.) A park still going is the snapshot's to count
// as far as it has got -- a CPU can park for many seconds -- so where each
// stands is here, where every CPU can read it, not in the CPU's window.
static int acct_parked[CPU_MAX];
static int acct_parked_at[CPU_MAX];

static void acct_park() {
    acct_parked_at[cpu_self->id] = __time();
    acct_parked[cpu_self->id] = 1;
}
static void acct_unpark() {
    int d, k;
    k = cpu_self->id;
    if (!acct_parked[k]) return;
    acct_parked[k] = 0;
    d = __time() - acct_parked_at[k];
    if (k) acct_cnap[k] = acct_cnap[k] + d;
    else acct_napms = acct_napms + d;
}

// CPU k's parked ms since boot, the park it is in included
static int acct_napped(int k) {
    int n;
    n = k ? acct_cnap[k] : acct_napms;
    if (smp_ncpu > 1 && acct_parked[k]) n = n + (__time() - acct_parked_at[k]);
    return n;
}
static long long acct_gone_user, acct_gone_kernel;

// The machine's rate as it runs (plan-fastdisk Q5). The boot's
// (console.c klog_calibrate) times a loop in the kernel before the cycle
// interrupt is set: no interrupts, no MMU, none of the engine's checks
// between instructions. A program runs slower: in QEMU/KVM, 213,000
// cycles a ms with the MMU and 279,000 without, against the boot's
// 300,000, so top would show one flat out at 71%. So the rate is
// learned from what the CPUs run. At a look SCHED_LEARN_GAP ms or more
// after the last, each CPU that ran
// nearly all of the time between (napped or parked an eighth of it at
// most, its idle task an eighth of its cycles at most, and a quarter of
// klog_cpms's cycles run at least) adds its cycles and its ms; once there
// are SCHED_LEARN_MS ms of them, their rate is klog_cpms. A CPU that was
// mostly idle says little: its ms are the idle loop's reads of the clock
// and the host's polls, few cycles each; and one whose task waits on the
// console waits in the host (c4pc's STOP_INPUT), not napping, its cycles
// standing still. The looks are cpustat's and /proc/stat's: top's every
// second. A rate within 1/16 of klog_cpms is let be: what turns cycles
// into seconds since boot (top's TIME+, /proc/PID/stat, c4exporter's
// node_cpu_seconds_total) moves with every change, and back when it
// rises, so it changes for the boot's error (30-60% fast) and for a host
// that runs the machine at another speed, not for each workload's own.
enum { SCHED_LEARN_GAP = 500, SCHED_LEARN_MS = 2000 };
static int learn_at, learn_ncpu;
static int learn_nap[CPU_MAX];
static long long learn_cyc0[CPU_MAX], learn_idle0[CPU_MAX];
static long long learn_cyc, learn_ms;
static void sched_learn() {
    int now, k, c, d, run, nap;
    long long cyc, idle, r, dr;
    now = __time();
    c = smp_ncpu > 1 ? smp_ncpu : 1;
    if (learn_ncpu == c && now - learn_at < SCHED_LEARN_GAP) return;
    d = now - learn_at;
    k = 0;
    while (k < c) {
        nap = acct_napped(k);
        cyc = acct_cbusy[k] + acct_cidle[k];
        idle = acct_cidle[k];
        if (learn_ncpu == c) {
            run = d - (nap - learn_nap[k]);
            if (run > 0 && run * 8 >= d * 7 && (idle - learn_idle0[k]) * 8 <= cyc - learn_cyc0[k] &&
                (cyc - learn_cyc0[k]) * 4 >= (long long)run * klog_cpms) {
                learn_cyc = learn_cyc + (cyc - learn_cyc0[k]);
                learn_ms = learn_ms + run;
            }
        }
        learn_nap[k] = nap;
        learn_cyc0[k] = cyc;
        learn_idle0[k] = idle;
        ++k;
    }
    learn_ncpu = c;
    learn_at = now;
    if (learn_ms >= SCHED_LEARN_MS) {
        r = learn_cyc / learn_ms;
        dr = r - klog_cpms;
        if (dr < 0) dr = 0 - dr;
        if (r > 0 && (klog_cpms <= 0 || dr * 16 > klog_cpms)) klog_cpms = (int)r;
        learn_cyc = 0;
        learn_ms = 0;
    }
}

// An accumulator past 2^30 (or, impossibly, negative) folds now, long
// before it could overflow; -2^30 is that mask at either word size.
enum { ACCT_FOLD_AT = -1073741824 };

static void acct_fold(struct task *t) {
    t->ucycles = t->ucycles + t->uacc;
    t->kcycles = t->kcycles + t->kacc;
    t->uacc = 0;
    t->kacc = 0;
}

// Read, not folded: under SMP the CPU running a task adds to its
// accumulators without the kernel lock (sched_trap's light path), so only
// that CPU folds them, and a task that has stopped.
long long task_cycles(struct task *t) {
    return t->ucycles + t->uacc + t->kcycles + t->kacc;
}

// A task leaving the table takes its cycles to the reaped totals, so the
// sum of everything ever run never goes backwards.
void sched_retire(struct task *t) {
    if (t->state == TS_ZOMBIE) --sched_nzombies;
    else if (t != kernel_task && !t->cpuidle) --sched_nlive;
    // shutdown: sched_pick must not fall back on it, its memory freed. It
    // did, once each CPU had its own (cpu_self->idle): with the kernel task
    // dead too, the trap switched to the freed record and the machine spun
    // there, its power button without effect (test-c4ix-kdeath)
    if (t == idle_task) idle_task = 0;
    if (t == cpu_self->idle) cpu_self->idle = 0;
    acct_fold(t);
    acct_gone_user = acct_gone_user + t->ucycles;
    acct_gone_kernel = acct_gone_kernel + t->kcycles;
}

// The snapshot behind System Monitor and top: one trap, so nothing runs
// between the first record and the last.
// The bytes a task holds: its image, its stack, and what it allocated
// (its ublocks, each with its header, task.c)
int task_mem(struct task *t) {
    int b;
    if (mmu_on) return task_umem(t);   // its pages, all of them
    b = t->img_bytes;
    if (t->stack) b = b + t->stack_words * sizeof(int);
    return b + task_umem(t);
}

int sched_cpustat(struct cpustat *h, struct cpustat_task *r, int max) {
    struct task *t;
    struct cpustat_task *p;
    int n, i;

    n = 0;
    t = task_head;
    while (t && n < max) {
        p = &r[n];
        p->id = t->id;
        p->parent = t->parent;
        p->state = t->state;
        p->privs = t->privs;
        p->nsyscalls = t->nsyscalls;
        p->user = t->ucycles + t->uacc;       // read, not folded (task_cycles)
        p->kernel = t->kcycles + t->kacc;
        p->mem = task_mem(t);
        p->cpu = task_cpu(t);
        p->start = t->born;
        p->tgid = ((t->tflags & TF_THREAD) && t->vfparent) ? ((struct task *)t->vfparent)->id : t->id;
        i = 0;
        while (i < TASK_NAME_MAX) { p->name[i] = t->name[i]; ++i; }
        ++n;
        t = t->next;
    }
    h->ntasks = n;
    h->ms = __time();
    h->napms = acct_napms;
    h->idle = idle_task ? idle_task->id : -1;
    h->gone_user = acct_gone_user;
    h->gone_kernel = acct_gone_kernel;
    // the heap, where the host says (libjs: ANNOUNCED, so never probed)
    h->heap = 0;
    h->heapused = 0;
    if (host_has(C4IX_I_C4MJS)) {
        h->heap = *(int *)C4IX_HEAP_END - *(int *)C4IX_HEAP_BASE;
        h->heapused = *(int *)C4IX_HEAP_USED;
    }
    // the processors, CPU 0's naps as its parking
    h->ncpu = smp_ncpu > 1 ? smp_ncpu : 1;
    i = 0;
    while (i < CPU_MAX) {
        h->idles[i] = 0 - 1;
        h->cnap[i] = acct_napped(i);
        h->cbusy[i] = acct_cbusy[i];
        h->cidle[i] = acct_cidle[i];
        ++i;
    }
    h->idles[0] = h->idle;
    i = 1;
    while (i < h->ncpu) { if (smp_idle_t[i]) h->idles[i] = smp_idle_t[i]->id; ++i; }
    sched_learn();
    h->cpms = klog_cpms;
    // and how many tasks there are, should max have been too few
    h->total = n;
    while (t) { ++h->total; t = t->next; }
    return n;
}

// ---- a guest's tasks for VM 0 (docs/c4pc-vmtop.md, plan-vmtop V2) ----
//
// Under c4pc's hypervisor (or libjs's), a guest's kernel puts a record of
// its tasks into its own slot of the hypervisor's (C_TASKS 52) while VM
// 0's vmtop or `vm tasks` asks for them, so that they are seen however
// stuck its programs are. Once a second (sched_tick): while not wanted, one
// call asks whether VM 0 wants them; while wanted, the record is made from
// the task list, as sched_cpustat's, and put, which answers whether it is
// still wanted. Unwatched, a guest pays the ask a second. A machine that is
// no guest, or a hypervisor without records or the call (the record's
// answer not written), never looks again. The record is little-endian,
// byte by byte, the same at both words; the hypervisor checks and cleans it
static char tr_buf[TR_HEAD + TR_MAXT * TR_ENTRY];
static int tr_rec[6];                  // a call record: hvcall.h's, in a word each
static int tr_wanted;
static void tr_p32(char *p, int v) { p[0] = v & 255; p[1] = (v >> 8) & 255; p[2] = (v >> 16) & 255; p[3] = (v >> 24) & 255; }
static void tr_p64(char *p, long long v) { tr_p32(p, (int)(v & 0xffffffff)); tr_p32(p + 4, (int)((v >> 32) & 0xffffffff)); }
// A0, A1 to C_TASKS in one store: its answer, or TR_UNSET
static int tr_call(int a0, int a1) {
    tr_rec[0] = TR_C_TASKS; tr_rec[1] = a0; tr_rec[2] = a1; tr_rec[3] = 0; tr_rec[4] = 0; tr_rec[5] = TR_UNSET;
    *(int *)TR_HV_CMD = ((int)tr_rec >> 2) | (1 << 31);
    return tr_rec[5];
}
// N bytes of S at P, NUL-padded
static void tr_text(char *p, char *s, int n) {
    int k;
    k = 0;
    while (k < n - 1 && s[k]) { p[k] = s[k]; ++k; }
    while (k < n) { p[k] = 0; ++k; }
}
// /proc/N/status's State letter (vfs.c proc_state's)
static int tr_state(struct task *t) {
    if (t->state == TS_RUNNING || t->state == TS_READY) return 'R';
    if (t->state == TS_ZOMBIE) return 'Z';
    if (t->state == TS_VFORK) return 'D';
    return 'S';
}
// the record of the tasks now: its bytes
static int tr_make(int now) {
    struct task *t;
    char *e;
    int n, total, k;
    k = 0;
    while (k < TR_HEAD) { tr_buf[k] = 0; ++k; }
    n = 0; total = 0;
    t = task_head;
    while (t) {
        if (n < TR_MAXT) {
            e = tr_buf + TR_HEAD + n * TR_ENTRY;
            tr_p32(e, t->id);
            tr_p32(e + 4, t->parent);
            tr_p32(e + 8, ((t->tflags & TF_THREAD) && t->vfparent) ? ((struct task *)t->vfparent)->id : t->id);
            e[12] = tr_state(t); e[13] = 0; e[14] = 0; e[15] = 0;
            tr_p32(e + 16, t->ruid);
            tr_p32(e + 20, t->nice);
            tr_p32(e + 24, task_cpu(t));
            tr_p32(e + 28, task_mem(t) / 1024);
            tr_p32(e + 32, t->born);
            tr_p32(e + 36, t->nsyscalls);
            tr_p64(e + 40, t->ucycles + t->uacc);
            tr_p64(e + 48, t->kcycles + t->kacc);
            tr_text(e + 56, t->name, 16);
            tr_text(e + 72, t->cmdline ? (char *)t->cmdline : t->name, 56);
            ++n;
        }
        ++total;
        t = t->next;
    }
    tr_buf[0] = 'T'; tr_buf[1] = 'S'; tr_buf[2] = 'K'; tr_buf[3] = '1';
    tr_buf[4] = TR_HEAD; tr_buf[6] = TR_ENTRY & 255;
    tr_p32(tr_buf + 8, n);
    tr_p32(tr_buf + 12, total);
    tr_p32(tr_buf + 16, now);
    tr_p32(tr_buf + 20, acct_napms);
    tr_p32(tr_buf + 24, smp_ncpu > 1 ? smp_ncpu : 1);
    tr_p32(tr_buf + 28, klog_cpms);
    if (host_has(C4IX_I_C4MJS)) {
        tr_p32(tr_buf + 32, (*(int *)C4IX_HEAP_END - *(int *)C4IX_HEAP_BASE) / 1024);
        tr_p32(tr_buf + 36, *(int *)C4IX_HEAP_USED / 1024);
    }
    tr_p64(tr_buf + 40, acct_gone_user);
    tr_p64(tr_buf + 48, acct_gone_kernel);
    tr_p32(tr_buf + 56, idle_task ? idle_task->id : 0 - 1);
    return TR_HEAD + n * TR_ENTRY;
}
// once a second, under the lock (sched_tick)
static void tr_tick(int now) {
    int r;
    tr_lastms = now;
    if (!tr_on) tr_on = (__c4_info() & TR_I_HVG) ? 1 : 2;
    if (tr_on != 1) return;
    if (!tr_wanted) {
        if ((r = tr_call(0, 0)) == TR_UNSET) { tr_on = 2; return; }
        tr_wanted = r == 1;
    }
    if (!tr_wanted) return;
    if ((r = tr_call((int)tr_buf, tr_make(now))) == TR_UNSET) { tr_on = 2; return; }
    tr_wanted = r == 1;
}

// ---- /proc/stat and /proc/loadavg (vfs.c; docs/c4ix-metrics.md) ----
//
// /proc/stat, a line each:
//   cpuN USER SYSTEM IDLE NAP   CPU N's cycles since boot: its tasks' own,
//                               the kernel's on their behalf, its idle
//                               task's; and the machine ms it napped or
//                               parked, when its counter stood still
//   cpms N                      cycles in a machine ms (0: not measured),
//                               which makes the cycles seconds
//   ctxt N                      context switches since boot
//   tasks N                     tasks in the table, of every state
//   running N                   ... that could run now (the load's count)
//   sleeping N, waiting N, blocked N, vfork N, zombie N: the rest by state
//   created N                   tasks made since boot
// The cycles of a CPU add up to all it ran, so USER + SYSTEM + IDLE over
// cpms, and NAP, are its whole time; they only grow.
static int sched_lld(char *p, long long v) {
    char d[24];
    int n, i;
    if (v < 0) v = 0;
    n = 0;
    d[n++] = '0' + (int)(v % 10); v = v / 10;
    while (v) { d[n++] = '0' + (int)(v % 10); v = v / 10; }
    i = 0;
    while (n) p[i++] = d[--n];
    return i;
}
static int sched_kv(char *p, int n, char *name, long long v) {
    while (*name) p[n++] = *name++;
    p[n++] = ' ';
    n = n + sched_lld(p + n, v);
    p[n++] = '\n';
    return n;
}
int sched_stat_text(char *p) {
    struct task *t;
    int n, i, c, st[8];
    n = 0;
    c = smp_ncpu > 1 ? smp_ncpu : 1;
    i = 0;
    while (i < c) {
        p[n++] = 'c'; p[n++] = 'p'; p[n++] = 'u';
        n = n + sched_lld(p + n, (long long)i);
        p[n++] = ' ';
        n = n + sched_lld(p + n, acct_cbusy[i] - acct_ckern[i]);
        p[n++] = ' ';
        n = n + sched_lld(p + n, acct_ckern[i]);
        p[n++] = ' ';
        n = n + sched_lld(p + n, acct_cidle[i]);
        p[n++] = ' ';
        n = n + sched_lld(p + n, (long long)acct_napped(i));
        p[n++] = '\n';
        ++i;
    }
    i = 0;
    while (i < 8) { st[i] = 0; ++i; }
    t = task_head;
    i = 0;
    while (t) {
        if (!t->cpuidle && t->state > 0 && t->state < 8) ++st[t->state];
        ++i;
        t = t->next;
    }
    sched_learn();
    n = sched_kv(p, n, "cpms", (long long)klog_cpms);
    n = sched_kv(p, n, "ctxt", (long long)sched_switches);
    n = sched_kv(p, n, "tasks", (long long)i);
    n = sched_kv(p, n, "running", (long long)(st[TS_READY] + st[TS_RUNNING]));
    n = sched_kv(p, n, "sleeping", (long long)st[TS_SLEEPING]);
    n = sched_kv(p, n, "waiting", (long long)st[TS_WAITING]);
    n = sched_kv(p, n, "blocked", (long long)st[TS_BLOCKED]);
    n = sched_kv(p, n, "vfork", (long long)st[TS_VFORK]);
    n = sched_kv(p, n, "zombie", (long long)st[TS_ZOMBIE]);
    n = sched_kv(p, n, "created", (long long)task_created());
    p[n] = 0;
    return n;
}
// /proc/loadavg, as Linux's: the three averages with two decimals, the
// tasks that could run now over all the tasks, and the last task's id
static int sched_l2(char *p, int v) {
    int n;
    v = (v * 100 + LOAD_ONE / 2) >> LOAD_FSHIFT;
    n = sched_lld(p, (long long)(v / 100));
    p[n++] = '.';
    p[n++] = '0' + v / 10 % 10;
    p[n++] = '0' + v % 10;
    return n;
}
int sched_loadavg_text(char *p) {
    struct task *t;
    int n, k, all;
    n = 0;
    k = 0;
    while (k < 3) { n = n + sched_l2(p + n, sched_load[k]); p[n++] = ' '; ++k; }
    all = 0;
    t = task_head;
    while (t) { if (!t->cpuidle) ++all; t = t->next; }
    n = n + sched_lld(p + n, (long long)sched_runnable());
    p[n++] = '/';
    n = n + sched_lld(p + n, (long long)all);
    p[n++] = ' ';
    n = n + sched_lld(p + n, (long long)(task_created() - 1));
    p[n++] = '\n';
    p[n] = 0;
    return n;
}

int sched_switches;          // context switches since boot
// (sched_reload, sched_stale_stack, sched_slice0, sched_resched and
// sched_dying are each CPU's: struct cpu)

// ---- preemption masking (nestable) ----
//
// The depth belongs to the TASK, not to the machine. It has to: the
// mask says "do not preempt me", and if it were global then a task
// that held it across a context switch would hand the next task an
// interrupt-masked machine. A compute-bound task landing in that
// state never traps again -- it just runs, burning cycles, while
// nothing else is scheduled and nothing can stop it. (C4KE shows the
// same failure: a rogue benchmark with a cycle count thousands of
// times everyone else's, issuing no traps.) So the switch saves the
// outgoing depth and restores the incoming one, and the re-arm at
// the end of the handler reflects whoever is about to run.

// Inside the trap handler the interrupt is already off and the
// handler re-arms it on the way out, so the hardware half is skipped
// there -- re-arming mid-handler would invite a nested interrupt.
//
// Under SMP the mask is also the kernel lock, outside the handler: the
// handler holds that already. Masked first, so that nothing preempts a
// CPU holding it.
// In the trap handler the kernel lock is held already -- but on the light
// path (sched_light), where a program's malloc runs without it, and where
// what the malloc reaches past the task's own blocks locks this way: the
// slab caches (sl4b.c, a record for a new region), the files' cache
// (vfs_trim, vfs_reclaim). Unlocked there, a region's record went to two
// at once, freed by a task's exit on one CPU as a compile's malloc took
// it on another: a region list with a cycle in it, and c4sc writing where
// it had no memory (a -j 3 build in 32 MB).
//
// Outside the handler the lock changes hands under cpu_self->lkop, and
// the mask is up from before it is taken until after it is let go, as
// klock_take_slow's (above): an IPI that lands in between is a nested
// trap, and one after keeps the task.
int sched_lock_slow() {
    int d;
    if (!sched_intrap) {
        if (sched_lockdepth == 0 && sched_interval) __c4_configure(C4IX_CONF_INTERVAL, 0);
        ++cpu_self->lkop;
        d = ++sched_lockdepth;
        bkl_take();
        --cpu_self->lkop;
        return d;
    }
    bkl_take();
    return ++sched_lockdepth;
}

int sched_unlock_slow() {
    if (!sched_intrap) {
        ++cpu_self->lkop;
        bkl_drop();
        --sched_lockdepth;
        --cpu_self->lkop;
        if (sched_lockdepth == 0 && sched_interval) __c4_configure(C4IX_CONF_INTERVAL, sched_interval);
    } else { --sched_lockdepth; bkl_drop(); }
    return 0;
}

// The running task's slice starts again now: after a service that
// spent its slice in the kernel on the task's behalf (SYS_SPAWN).
void sched_new_slice() {
    sched_slice0 = __c4_cycles();
    sched_slice0ms[cpu_self->id] = __time();
}

// ---- picking the next task ----

// What a parked task is waiting for, asked of the poll list each ms. (A
// TS_WAITING task is not asked: task_zombify wakes it when its target
// dies, below.)
// A TS_BLOCKED task is parked on a vnode -- an empty pipe. It wakes
// when the data it wanted arrives, or when the last writer closes
// and the emptiness becomes end-of-file instead.
// A TS_SLEEPING task is parked on the clock. Subtract rather than
// compare the raw values -- the habit that survives a wrap.
static int sched_evpoll(struct task *t);
static int sched_unblocked(struct task *n) {
    if (n->state == TS_SLEEPING) {
        if (__time() - n->ck_wake < 0 && !((n->ev_wait & ~EV_FUTEX) && sched_evpoll(n))) return 0;
        sched_wakeup(n);
        return 1;
    }
    if (n->state != TS_BLOCKED) return 0;
    if (!vfs_readable(n->block_vn, n->block_pos)) return 0;
    sched_wakeup(n);
    return 1;
}

// What SYS_EVWAIT waits for besides the clock: an event in the task's GUI
// ring, whose header is [capacity, head, tail] -- the host moves the head,
// the task the tail -- or data, or end of file, on a pipe it reads. The
// pipes are walked only as far as the task has had an fd (fdtop), and each
// walk notes sched_pipegen, so the poll each ms (sched_evpoll) walks them
// again only once some pipe has had data or lost its last writer since.
// Walked every ms, they were half the kernel's time with Quake in a window,
// and 2% of the machine's with Wolf3D or Duke3D in one.
static int sched_pipesready(struct task *t) {
    struct file *f;
    int fd;
    t->evgen = sched_pipegen;
    fd = 0;
    while (fd < FDT(t)->fdtop) {
        f = (struct file *)FDT(t)->fds[fd];
        if (f && f->vn->type == VN_PIPE && ((f->flags & 3) == C4IX_O_RDONLY || f->vn->spair)
            && (f->vn->size > f->vn->rpos || !f->vn->writers)) return 1;
        if (f && f->vn->type == VN_SOCK && net_readable(f->vn->host)) return 1;
        if (f && (f->vn->type == VN_PTM || f->vn->type == VN_PTS) && tty_readable(f->vn, 0)) return 1;
        ++fd;
    }
    return 0;
}

// Has the ring an event -- or is it gone, freed by another thread of the
// task's while it slept? Then it wakes, to find that out for itself.
// The ring's words are T's, read in T's space whoever looks (plan-procspace
// P2): one that cannot be read wakes it too
static int sched_ringready(struct task *t) {
    int w[2];
    if (!t->ev_ring) return 0;
    if (!mmu_still_has(t, t->ev_ring, 3 * sizeof(int))) return 1;
    if (!uspace_read(t, t->ev_ring + sizeof(int), (char *)w, 2 * sizeof(int))) return 1;
    return w[0] != w[1];
}

int sched_events(struct task *t) {
    if ((t->ev_wait & 1) && sched_ringready(t)) return 1;
    return (t->ev_wait & 2) && sched_pipesready(t);
}

// ... asked each ms of a task asleep in SYS_EVWAIT: its ring, which the host
// writes with no event the kernel sees, and its pipes only if one has changed
static int sched_evpoll(struct task *t) {
    int ch;
    // SYS_POLL's (sys.c): its fds looked at when some pipe or socket has
    // changed since it last looked, or it polls the console
    if (t->ev_wait & 4) {
        ch = t->evgen != sched_pipegen;
        t->evgen = sched_pipegen;
        return sys_pollready(t, ch);
    }
    if ((t->ev_wait & 1) && sched_ringready(t)) return 1;
    return (t->ev_wait & 2) && t->evgen != sched_pipegen && sched_pipesready(t);
}

// The earliest deadline among sleeping tasks, or 0 if none. The idle
// loop uses it to cap its nap so a short sleep is not served late.
int sched_sleep_due(int *pms) {
    struct task *t;
    int found, w;

    found = 0;
    sched_lock();
    if (sl_head) { *pms = sl_head->ck_wake; found = 1; }
    t = pl_head;
    while (t) {
        if (t->state == TS_SLEEPING) {
            // a poll's or EVWAIT's pipes or sockets changed since it last
            // looked: it is looked at the next ms (sched_tick), which the
            // nap must not outlast
            w = (t->ev_wait & 6) && t->evgen != sched_pipegen ? __time() + 1 : t->ck_wake;
            if (!found || w - *pms < 0) { *pms = w; found = 1; }
        }
        t = t->qnext;
    }
    // an alarm (sched_alarm): the nap ends for it too
    if (sched_alarm_at && (!found || sched_alarm_at - *pms < 0)) { *pms = sched_alarm_at; found = 1; }
    sched_unlock();
    return found;
}

// ---- the living and the dead ----
//
// Both counted as they change, so that nothing scans the table to find
// out. sched_nlive is the tasks still to finish: all but the kernel and
// idle tasks and the zombies (background jobs too), and shutdown is when
// it reaches 0. sched_nzombies says whether the orphan reaper has
// anything to look for. task.c counts a task in as it joins the table;
// task_zombify and sched_retire count them out.
int sched_nlive;
int sched_nzombies;

// A signal by name, for the log
static char *sched_signame(int sig) {
    if (sig == CK_SIGINT) return "SIGINT, Ctrl-C";
    if (sig == CK_SIGKILL) return "SIGKILL";
    if (sig == C4IX_SIGSEGV) return "SIGSEGV, a fault";
    if (sig == CK_SIGTERM) return "SIGTERM";
    if (sig == CK_SIGHUP) return "SIGHUP, a hang-up";
    if (sig == CK_SIGQUIT) return "SIGQUIT";
    return "a signal";
}

// Every death comes through here: a task's exit, a Ctrl-C, a signal's
// default action. Whoever waits on the task is woken now, with its code,
// and reaps it -- the event sched_pick used to look for, on every pick,
// by asking each waiting task whether its target had died yet. A task
// that starts waiting later finds the zombie and reaps it itself.
//
// A waitpid waiter (wait_posix) is only woken: its syscall runs again and
// reaps whichever child it finds, so waiting for any child (-1) works too.
//
// A vfork child's death gives its parent its memory back; a vfork
// parent's takes the child with it, since what it was running in goes.
// A group's end (docs/c4ix-threads.md): every thread of leader L, dead
// with it -- what it was running in goes. Zombies, reaped as a thread's
// are (task_reap_orphans) once off their CPUs; L's memory waits for them.
static void task_group_end(struct task *l, int code) {
    struct task *w;
    int again;
    again = 1;
    while (again) {
        again = 0;
        w = task_head;
        while (w && !again) {
            if ((w->tflags & TF_THREAD) && w->vfparent == l && w->state != TS_ZOMBIE) {
                if (!w->killsig) w->killsig = l->killsig;
                task_zombify(w, code);
                again = 1;
            }
            w = w->next;
        }
    }
}

// CAS, XCHG and FADD (70, 71, 72) on a machine of one CPU, which has no
// atomics: done here, in the trap, where nothing else runs, as the CPU
// would (smp.c smp_op: CAS's word at sp[2], what it expects at sp[1],
// the new value at sp[0]; XCHG's and FADD's word at sp[1], the value at
// sp[0]); the word as it was. A thread library uses them unasked
// (docs/c4ix-threads.md). c4pc and libjs run them themselves on one CPU
// now (smp.c smp_atomic, plan-pgaccel A1), so this is for engines that
// still trap: c4bb's board, and the engines from before.
// A 32-bit program's words, 4 bytes each, sign-extended; and one stored (plan-compat32)
static int sched_rd4(int a) {
    char *p;
    int v;
    p = (char *)a;
    v = (p[0] & 255) | ((p[1] & 255) << 8) | ((p[2] & 255) << 16) | ((p[3] & 255) << 24);
    if (v & 0x80000000L) v = v | (0 - 1 - 0xFFFFFFFFL);
    return v;
}
static void sched_wr4(int a, int v) { char *p; p = (char *)a; p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }

static int sched_atomic(int op, int *sp) {
    int w, v, s0, s1, s2;
    // a 32-bit program's: its stack's words, and the one it names, 4 bytes (plan-compat32)
    if (sched_cur && sched_cur->w32) {
        if (!uaccess((int)sp, 12, 0)) return 0 - 1;
        s0 = sched_rd4((int)sp); s1 = sched_rd4((int)sp + 4); s2 = sched_rd4((int)sp + 8);
        w = op == 70 ? s2 : s1;
        if (!uaccess(w, 4, 1)) {
            kprintf("c4ix: task %d: atomic opcode %d on %x, not its memory; killing it\n", sched_cur->id, op, w);
            task_exit(0 - 1);
            return 0;
        }
        v = sched_rd4(w);
        if (op == 70) { if (v == s1) sched_wr4(w, s0); }
        else if (op == 71) sched_wr4(w, s0);
        else sched_wr4(w, v + s0);
        return v;
    }
    if (mmu_on && !uaccess((int)sp, 3 * sizeof(int), 0)) return 0 - 1;
    w = op == 70 ? sp[2] : sp[1];
    if (mmu_on && !uaccess(w, sizeof(int), 1)) {
        kprintf("c4ix: task %d: atomic opcode %d on %x, not its memory; killing it\n", sched_cur->id, op, w);
        task_exit(-1);
        return 0;
    }
    v = *(int *)w;
    if (op == 70) { if (v == sp[1]) *(int *)w = sp[0]; }
    else if (op == 71) *(int *)w = sp[0];
    else *(int *)w = v + sp[0];
    return v;
}

// SIGCHLD to the parent of a task that ended, as POSIX has it, when the
// parent has a handler for it: the default is to do nothing, so a parent
// without one is spared the wake. Dropbear learns that a session's shell
// ended, and its status, this way (its handler reaps it, and writes to a
// pipe its select is waiting on); tcpsvd that a connection's slot is free.
// Not for threads, nor a parent that ignores it (SIG_IGN or SA_NOCLDWAIT:
// TF_NOCLDWAIT). A parent parked in waitpid is woken by its child anyway,
// and gets the signal as it goes on.
static void task_sigchld(int ppid) {
    struct task *p;
    if ((p = task_get(ppid)) && p->state != TS_ZOMBIE && !(p->tflags & TF_NOCLDWAIT) &&
        ck_has_handler(p, CK_SIGCHLD)) ck_kill(ppid, CK_SIGCHLD);
}

void task_zombify(struct task *t, int code) {
    struct task *w;
    int was, ppid;
    if (t->state == TS_ZOMBIE) return;
    c4ix_dbg_gone(t);
    // The kernel task waits for the last program's end, to shut the machine
    // down (sched_run): without it nothing would, and the machine would run
    // on with nothing in it, or spin. It ends only by a fault of its own,
    // which has been said; the disks are left as they are, as a panic leaves
    // them -- what is in memory is not to be trusted to them.
    if (t == kernel_task) {
        kputs("c4ix: panic: the kernel task has died\n");
        exit(-1);
    }
    was = t->state;
    ppid = (t->tflags & TF_THREAD) ? 0 : t->parent;
    // Said in the kernel log (dmesg): every task the boot made, and after
    // it every death that was not a plain exit(0) -- a signal's, or a
    // code that says something went wrong -- so that a program that
    // vanishes from the screen has its reason in dmesg -w. (What killed
    // one for a fault, mmu.c and the stack guard say on the console too.)
    if (con_is_booting() || t->id <= boot_lastid) klog("task %d (%s) exited %d\n", t->id, t->name, code);
    else if (t->killsig) klog("task %d (%s) killed by signal %d (%s)\n", t->id, t->name, t->killsig, sched_signame(t->killsig));
    else if (code) klog("task %d (%s) exited %d\n", t->id, t->name, code);
    t->exitcode = code;
    task_state(t, TS_ZOMBIE);
    TF_SET(t, TF_NOPAGE);
    if (t->held) mmu_letgo(t);
    if (t->nice) sched_setnice(t, 0);
    ++sched_nzombies;
    // its memory given back once it is off its CPU (task.c, task_shed)
    task_shed_later(t);
    if (t != kernel_task && !t->cpuidle) --sched_nlive;
    task_unborrow(t);
    // its descriptors closed now, as POSIX's _exit does, not when its
    // parent reaps it (task_release): a pipe's reader sees end of file
    // while the writer is a zombie -- `cmd | cat` in a shell that waits
    // for both after, forktest's pipes. Only from its own context (exit,
    // its own fault or signal): one killed while it runs on another CPU
    // may be in a syscall on one of them, and one asleep in a syscall is
    // on its own stack still: theirs close once no CPU is on it (task_shed,
    // at the next safe point), not when they are reaped.
    // ... and its maps written back to their files now, from its memory, as
    // Linux's are at exit (mmap.c): the parent's read after its wait has them.
    // (A leader a thread's death takes: the thread is in its memory too.)
    mm_drop(t, 1);
    if (t == sched_current()) fd_closeall(t);
    sys_display_drop(t->id);      // the desktop has the display back
    con_task_gone(t->id);         // ... and the console its line, should it have asked for raw keys
    tty_task_gone(t);             // ... and a pty its mode, and a session leader's its session
    // threads: a thread's death that is not its own uthread_exit takes its
    // group, its leader first (an exit, a fault, a signal), and a leader's
    // death takes its threads
    if ((t->tflags & TF_THREAD) && !t->thread_alone && t->vfparent) {
        w = (struct task *)t->vfparent;
        if (t->killsig && !w->killsig) w->killsig = t->killsig;
        task_zombify(w, code);
    }
    if (t->nthreads) task_group_end(t, code);
    if (was == TS_VFORK && (w = task_get(t->wait_for)) && w->vfparent == t) task_zombify(w, code);
    w = task_head;
    while (w) {
        if (w->state == TS_WAITING && w->wait_posix &&
            (w->wait_for == t->id || (w->wait_for == -1 && t->parent == w->id && !(t->tflags & TF_THREAD)))) {
            w->wait_posix = 0;
            task_state(w, TS_READY);
            sched_wake = 1;
            w->woke = 1;
            if (ppid) task_sigchld(ppid);
            return;
        }
        if (w->state == TS_WAITING && w->wait_for == t->id && !w->wait_posix) {
            // into wait_result for a kernel caller in task_wait, and into
            // sv_a for a user task parked mid-syscall: the switch restores
            // sv_a into the accumulator, where SYS_WAIT's result belongs.
            // Never a kernel task's: the cycle interrupt can have switched
            // it out between any two instructions of task_wait's loop, with
            // its accumulator in use. CODE there turned sched_yield's
            // __c4_trap(2, 0) into (0, 0), "task 1 hit illegal opcode 0",
            // or was loaded through, a segfault of native c4m.
            w->wait_result = code;
            if (w->privs != PRIV_KERNEL) w->sv_a = code;
            task_state(w, TS_READY);
            sched_wake = 1;
            w->woke = 1;
            task_release(t);
            if (ppid) task_sigchld(ppid);
            return;
        }
        w = w->next;
    }
    // nobody waits, and its parent ignores SIGCHLD (SYS_NOCLDWAIT): no
    // zombie, as POSIX has it -- released now, and its memory with it.
    // Busybox's httpd never waits for its children, a child a connection;
    // their zombies, each with its memory, filled the machine.
    if (!(t->tflags & TF_THREAD) && (w = task_get(t->parent)) && (w->tflags & TF_NOCLDWAIT)) task_release(t);
    if (ppid) task_sigchld(ppid);
}

// The queue's first that this CPU may run (sched_mine), and the idle task is
// this CPU's; else t itself, if it can still run; else the idle task, which
// never takes a turn of its own. N stays on the queue until it is switched to:
// the caller may yet keep T.
static struct task *sched_pick(struct task *t) {
    struct task *n, *x, *idle;
    int now;
    idle = cpu_self->idle;
    now = __time();
    SCHED_DUE(now);
    n = rq_head;
    while (n) {
        x = n->qnext;
        // (an idle task is one only once it has been made)
        if (n->cpuidle) q_off(n);
        else if (n != t && n != idle && sched_mine(n)) return n;
        n = x;
    }
    if ((t->state == TS_RUNNING || t->state == TS_READY || sched_unblocked(t)) &&
        (t == idle || t->cpuidle || sched_mine(t))) return t;
    return idle ? idle : t;
}

// Where a kernel task was as it hit an illegal opcode: PC is the next word's
static void sched_kwhere(int pc, int sp, int bp, int a) {
    int k;
    kprintf("c4ix: in the kernel, before pc 0x%08x: sp 0x%08x, bp 0x%08x, a 0x%08x; on the stack:", pc, sp, bp, a);
    for (k = 0; k < 8; ++k) kprintf(" 0x%08x", ((int *)sp)[k]);
    kprintf("\n");
}

// ---- the c4m backend: switching inside a trap handler ----

// The kernel's single trap entry: yields, preemption, syscalls and
// protected-mode violations all arrive here. Assigning to the
// a/bp/sp/returnpc/mode parameters changes what TLEV resumes with --
// that is both the context switch and the syscall return path.
//
// c4m enters a handler unprotected with the cycle interrupt off, so
// the kernel always runs privileged; the mode assignment on the way
// out is what puts a user task back behind the boundary.
//
// The leading `interval` parameter is the frame slot c4m saves the
// cycle interrupt interval into, and it is a register like the rest:
// assigning to it says what the interrupt state should be for the
// context this trap returns to. That is the only safe way to re-arm
// preemption. Doing it with __c4_configure before returning arms the
// machine while the switch is still only half done -- sched_cur has
// moved but the registers have not, because they do not change until
// TLEV runs -- and an interrupt in that window saves the outgoing
// task's registers into the incoming task and restores the incoming
// task's stale ones. The two contexts trade places, one then rebuilds
// a trap frame over the frame the other is parked on, and the machine
// ends up spinning on a TLEV that returns to itself forever.
// ---- priority: nice ----
//
// A task's nice is -10, the most favoured, to 10; 0 for most, and when
// every task has 0 -- until something sets one -- scheduling is the round
// robin it always was. A favoured task is served sooner and longer, but
// never to the exclusion of the rest, which a game drawing in a window
// needs as much as anyone, since the desktop draws it:
// - sooner: when it wakes, from a sleep or a wait, it preempts a less
//   favoured task at once, instead of waiting out that task's slice;
// - longer: a turn of 1 - nice slices in a row, where the others' is one.
// The turns still go round, so a favoured task that never sleeps cannot
// starve the others; a task with a positive nice is only ever preempted
// by a woken task with a lower one. A child starts with its parent's.
static int sched_nniced;         // tasks alive with a nice set

void sched_setnice(struct task *t, int nice) {
    sched_nniced = sched_nniced + (nice != 0) - (t->nice != 0);
    t->nice = nice;
    TF_PUT(t, TF_FAV, nice < 0);
}

// the cycles a task runs before its turn passes
#define sched_turn(t) ((t)->nice < 0 ? sched_interval * (1 - (t)->nice) : sched_interval)

// May the task running here go on running here? Only being held or pinned can
// say no; anything else sched_mine asks is true of it.
#define SCHED_STAYS(t) (!((t)->tflags & (TF_HELD | TF_PARKED | TF_PINNED)) || sched_mine(t))

// A task that has woken and is more favoured than T, this CPU's to run:
// the most favoured, or 0
static struct task *sched_waker(struct task *t) {
    struct task *n, *best;
    best = 0;
    n = rq_head;
    while (n) {
        if (n->woke && n != t && !n->cpuidle && n->nice < t->nice && (!best || n->nice < best->nice) && sched_mine(n)) best = n;
        n = n->qnext;
    }
    return best;
}

// SYS_NICE: task ID's nice; one outside -10..10 only asks. The one it had,
// or -100: no such task, or one that is not a program's.
int sched_nice(int id, int nice) {
    struct task *t;
    int old;
    sched_lock();
    t = task_get(id);
    if (!t || t->cpuidle || t->privs == PRIV_KERNEL) { sched_unlock(); return 0 - 100; }
    old = t->nice;
    if (nice >= 0 - 10 && nice <= 10) {
        sched_setnice(t, nice);
    }
    sched_unlock();
    return old;
}

// Under SMP, may this trap be served without the kernel lock? A protected
// program's malloc or free -- a compile makes thousands -- touches only
// the heap, whose books are the host's and every thread's (libjs sheap.js),
// and the program's own list of blocks, under its own lock (task.c,
// umem_lock). So it may, as long as nothing else is to be done in this
// trap: the task runs on with its slice left, nothing is pending for it,
// and this CPU has nothing to settle. Everything else takes the lock, and
// does what the light path leaves for later -- the reaping, the stack
// guard -- at the next trap.
// (Not the free of a program with threads, nor of one with memory lent to
// another task: a syscall on another CPU may be using that memory, which it
// checked when it began -- mmu.c, "checking what a task hands the kernel".)
#define sched_light(t, trap, param) ((trap) == C4IX_TRAP_PM && (t) && ((param) == C4IX_OP_MALC || ((param) == C4IX_OP_FREE && !(t)->nthreads && !((t)->tflags & (TF_THREAD | TF_LENT)))) && (t)->state == TS_RUNNING && ((t)->tflags & (TF_USER | TF_SIG)) == TF_USER && !mmu_short && !(sched_dying | sched_resched | sched_reload | (int)cpu_self->prev) && (!sched_interval || acct_in - sched_slice0 < sched_turn(t)))

// ---- a 32-bit program's calls (plan-compat32 C2) ----
//
// Its gate is C4IX's (OPCD, the number at *sp and the arguments above it),
// in 4-byte words: sys.c reads them (sys_dispatch32). What it may not do
// yet -- fork, vfork, a host opcode, an atomic -- ends it, saying so, as a
// C4KE call always will (Q5); C3 brings the rest of the boundary.
static void sched_w32refuse(char *what, int n) {
    kprintf("c4ix: task %d (%s): %s (%d) from a 32-bit program: not on the 64-bit kernel yet; killed\n",
        sched_cur->id, sched_cur->name, what, n);
    sched_cur->killsig = C4IX_SIGSEGV;
    TF_SET(sched_cur, TF_SIG);
    task_exit(0 - 1);
}

static void sched_trap(int interval, int trap, int param, int mode, int a, int bp, int sp, int returnpc) {
    struct task *t, *n, *me, *fv;
    int reload, hold, d, rc;

    // Re-entry guard. c4m disables the cycle interrupt when IT takes
    // a trap, but not when user code raises one (the syscall gateway
    // and __c4_trap), so an interrupt can still land in the window
    // between entering this handler and the line below. The handler
    // keeps its state in globals and is not re-entrant, so a nested
    // invocation returns immediately: TLEV then resumes the outer
    // handler exactly where it was, and the interrupt stays disabled
    // (c4m's own cycle path clears the interval) until the outer
    // handler re-arms it on the way out.
    //
    // Nor are IPIs held while a handler runs (c4m.js boundary), and the
    // flag cannot cover all of one: an IPI can land before its first
    // instruction, or after the flag is cleared on its way out. A trap
    // that interrupted the kernel while the task is a user task's is in
    // another trap's handler, then -- a user task runs the kernel's code
    // only there. Served here as a handler, it would end by sending the
    // task to user mode at the kernel address it interrupted, in the
    // frame of the trap it landed in ("jump to ... the kernel's image").
    // It is only a shootdown's flush to do, if one is asked of this CPU
    // (mmu.c); the handler it landed in does the rest.
    //
    // So too one that lands outside the handler while a lock changes hands
    // on this CPU (cpu_self->lkop, klock_take_slow): what it came for is
    // looked at once the lock is had, or, as it is let go, by an idle loop
    // that would have parked -- its park word is set, and it looks again.
    if (sched_intrap || (smp_ncpu > 1 && cpu_self->lkop) ||
        (mode == C4IX_MODE_UNPROTECTED && sched_cur && sched_cur->privs == PRIV_USER)) {
        if (mmu_on && smp_ncpu > 1) mmu_trap_nested();
        if (!sched_intrap && smp_ncpu > 1 && cpu_self->lkop) smp_park[cpu_self->id] = 1;
        return;
    }
    // A shootdown another CPU is waiting on (mmu.c): before anything that
    // might wait for the kernel lock, which that CPU holds
    if (mmu_on && smp_ncpu > 1) mmu_trap_in();
    // Claim the handler BEFORE anything else, including the mask
    // below. Neither the syscall gateway nor __c4_trap disables the
    // cycle interrupt on the way in, so an interrupt can land in the
    // few instructions between entry and that __c4_configure -- and
    // if the flag were still clear it would run this whole handler
    // recursively, on top of the switch already in progress. Setting
    // it first makes that window a no-op instead of corruption.
    //
    // In-trap services also read this flag: yield and exit become
    // state changes the switch below acts on, rather than re-entering
    // the trap machinery.
    sched_intrap = 1;
    // Until now the task's own code ran; from here, the kernel on its
    // behalf (accounting, above). It is the one charged on the way out
    // too, whoever that switches to.
    acct_in = __c4_cycles();
    if (smp_ncpu > 1) {
        // The kernel is one CPU's at a time; then this CPU is off the
        // stack of the task it last switched out. (A task's accumulators
        // are its CPU's alone: a snapshot reads them, folds nothing.)
        __c4_configure(C4IX_CONF_INTERVAL, 0);
        // The light path: a program's malloc or free that leaves it
        // running is served without the kernel lock (sched_light)
        me = sched_cur;
        // Whoever moves pages sets mmu_moving and then waits for this word to
        // clear; this sets the word and then reads mmu_moving: one of the two
        // sees the other, whichever went first (mmu_still)
        hold = me && me->w32 ? 0 : sched_light(me, trap, param);   // a 32-bit program's: the whole way (plan-compat32 C3)
        if (hold) {
            __c4_cas((int)&sched_lightcpu[cpu_self->id], 0, 1);
            if (mmu_moving) { __c4_cas((int)&sched_lightcpu[cpu_self->id], 1, 0); hold = 0; }
        }
        if (hold) {
            ++me->ntraps;
            me->uacc = me->uacc + (acct_in - acct_out);
            d = acct_out;
            cpu_self->light = 1;
            sys_pmviolation(param, (int *)sp, (int *)returnpc, &a);
            cpu_self->light = 0;
            acct_out = __c4_cycles();
            me->kacc = me->kacc + (acct_out - acct_in);
            acct_cpu(me, acct_out - d, acct_out - acct_in);
            if ((me->uacc | me->kacc) & ACCT_FOLD_AT) acct_fold(me);
            mode = C4IX_MODE_PROTECTED;
            interval = (sched_interval && sched_lockdepth == 0) ? sched_interval : 0;
            if (mmu_on) mmu_trap_out(me);
            __c4_cas((int)&sched_lightcpu[cpu_self->id], 1, 0);
            sched_intrap = 0;
            return;
        }
        bkl_take();
        if (cpu_self->prev) smp_settle();
        if (acct_parked[cpu_self->id]) acct_unpark();
        // Killed by another CPU while it ran here: nothing of it is to be
        // served, only switched away from
        if (sched_cur && sched_cur->state == TS_ZOMBIE) trap = C4IX_TRAP_SOFT_IRQ;
    }
    if ((me = sched_cur)) {
        ++me->ntraps;
        me->uacc = me->uacc + (acct_in - acct_out);
    }
    // load control: a task held, or let go, while paging is most of what
    // the machine does (mmu.c)
    d = __time();
    if (mmu_swapok && d - mmu_lwin >= MMU_LOAD_MS) mmu_balance();
    // the kernel's own memory, tidied now and then once a task has gone
    if (mmu_tidying && d - mmu_tidywhen >= MMU_TIDY_MS) mmu_tidy();
    // shared file maps' clean pages given back where swap is short (mmap.c):
    // here, where no syscall of this CPU's has a pointer it checked in hand
    if (mm_shedding && d - mm_shedwhen >= MM_SHED_MS) mm_shed(d);
    // the network card's frames, each ms (net.c): before the queues are
    // looked at, so that a task waiting for the datagram one brought is
    // woken now -- after, it waited for the next look, and the idle task's
    // nap came first (pings of 100 to 300 ms)
    if ((net_up || net_tcp) && d != net_ms) net_tick(d);
    // the queues: what nothing says has happened (sched_tick)
    if (d != sched_tickms) sched_tick(d);
    // ... and what they did to this trap's own task. The tick sends each
    // alarm that is due (sched_alarms), and SIGALRM's default ends the task
    // there and then (ck_kill), in whatever trap it is in; as may a shutdown's
    // sweep. Ended so, it is only switched away from, as one killed by another
    // CPU is (above): served, its call to sleep put the zombie back to sleep
    // (task_state), a task again that never ran, and its parent waited for
    // it for ever (pipetest's sigdfl, test-c4ix-pipe32)
    if (me && me->state == TS_ZOMBIE) trap = C4IX_TRAP_SOFT_IRQ;

    // no nested switches while kernel structures move
    __c4_configure(C4IX_CONF_INTERVAL, 0);

    // Safe point: we are on the trapped task's stack, so any corpse
    // left over from an earlier exit can finally be freed. Usually
    // there is none, and then not even the call. What that costs -- the
    // dead task's memory given back, and the rest moved up (task_destroy)
    // -- is the kernel's, not this task's: charged to whoever trapped next,
    // a program that never stopped showed in ps as using three or four
    // slices more for each one beside it that ended (test-c4ix-smp's nice).
    // Lent memory whose owner gave it up waits here too (mmu.c, mmu_lent_keep).
    rc = 0;
    if (task_reaplist || task_nshed || mmu_nlent) {
        rc = __c4_cycles();
        task_reap();
        rc = __c4_cycles() - rc;
        if (kernel_task) {
            kernel_task->kacc = kernel_task->kacc + rc;
            if (kernel_task->kacc & ACCT_FOLD_AT) acct_fold(kernel_task);
        }
    }
    // the stack an execve left, which its handler was standing on
    // (by its task: a fork's copies share its address, utfree)
    if (sched_stale_stack) { utfree(task_get(sched_stale_owner), sched_stale_stack); sched_stale_stack = 0; }
    // ... and under the MMU, with the rest of its old space (mmu.c)
    if (mmu_on) mmu_retired();
    // a thread's that took its program over by execve: its old leader's
    // memory can go now (sys.c sys_exec_takeover)
    if (sched_stale_leader) { --sched_stale_leader->nthreads; sched_stale_leader = 0; }
    // The stack guard. A task whose stack pointer is inside the guard,
    // or whose top guard word has been written, ran off the end of its
    // stack: kill it here, before what it wrote under the stack -- some
    // other allocation -- takes the machine down in some other task.
    // Under the MMU the guard page below the stack does this, at the
    // store that runs into it (mmu.c), and the poison is just stack.
    if (!mmu_on && sched_cur && sched_cur->stack && sched_cur->privs == PRIV_USER && sched_cur->state != TS_ZOMBIE &&
        (sp < sched_cur->stack + C4IX_STACK_GUARD * sizeof(int) ||
         ((int *)sched_cur->stack)[C4IX_STACK_GUARD - 1] != C4IX_STACK_POISON)) {
        kprintf("c4ix: task %d (%s) overran its %d-byte stack; killing it\n",
            sched_cur->id, sched_cur->name, sched_cur->stack_words * sizeof(int));
        task_exit(-1);
        trap = C4IX_TRAP_SOFT_IRQ;   // nothing left to service: just switch
    }
    // a task_exit from outside the handler (above) takes effect here
    if (sched_dying && me) {
        sched_dying = 0;
        task_zombify(me, sched_dying_code);
        trap = C4IX_TRAP_SOFT_IRQ;
    }
    if (trap == C4IX_TRAP_ILLOP) {
        if (param >= SYS_BASE && param < SYS_TOP) {
            // OPCD leaves the syscall number at *sp with the
            // arguments above it. Cast BEFORE the offset: sp is an
            // int parameter, so "sp + 1" would step one byte.
            // vfork needs the trap's frame pointer, so it is served here
            if (sched_cur && sched_cur->w32 && param != SYS_VFORK && param != SYS_FORK) a = sys_dispatch32(param, sp + 4);
            else if (param == SYS_VFORK) a = sched_vfork(bp);
            else if (param == SYS_FORK) a = sched_fork(bp);
            else a = sys_dispatch(param, (int *)sp + 1);
        } else if (sched_cur && sched_cur->w32 && param >= CK_BASE && param < CK_TOP) {
            // a C4KE call is never a 32-bit program's (plan-compat32 Q5)
            sched_w32refuse("a C4KE call", param);
        } else if (param >= CK_BASE && param < CK_TOP) {
            // A C4KE program. Same door, same argument shape --
            // C4KE's ABI puts the opcode at sp[0] too.
            a = ck_dispatch(param, (int *)sp + 1);
        } else if (param >= 70 && param <= 72 && smp_ncpu < 2 && sched_cur && sched_cur->privs == PRIV_USER) {
            a = sched_atomic(param, (int *)sp);
        } else {
            // 89 is FPU. softfp's helpers ask first, so only a program built
            // with c4lc -mfpu gets here, and the machine is why it cannot run
            if (param == 89)
                kprintf("c4ix: task %d needs an FPU (it was built with -mfpu), and this machine has none\n",
                    sched_cur ? sched_cur->id : -1);
            else
                kprintf("c4ix: task %d hit illegal opcode %d\n",
                    sched_cur ? sched_cur->id : -1, param);
            // the kernel's own: where, as there is nothing to run again
            if (sched_cur && sched_cur->privs == PRIV_KERNEL) sched_kwhere(returnpc, sp, bp, a);
            task_exit(-1);
        }
    } else if (trap == C4IX_TRAP_OPV) {
        // c4m raises this when OPCD is handed a number below ADJ --
        // in practice, opcode 0, which is what a C4KE program ends up
        // executing when a symbol lookup failed and it stored the 0.
        // Without this branch the task would sail on with a wrong
        // result and the real fault would surface somewhere useless.
        kprintf("c4ix: task %d executed opcode %d via OPCD "
                "(an unresolved C4KE symbol?); killing it\n",
            sched_cur ? sched_cur->id : -1, param);
        task_exit(-1);
    } else if (trap == C4IX_TRAP_PM) {
        sys_pmviolation(param, (int *)sp, (int *)returnpc, &a);
    } else if (trap == C4IX_TRAP_SIGNAL) {
        // the host's SIGTERM is the machine's power button (c4pc's ACPI
        // one; cli.js's own SIGTERM): shut down, as shutdown does
        if (param == CK_SIGTERM) sched_halt(0, "the power button");
        else sched_interrupt();
    } else if (trap == C4IX_TRAP_SEGV) {
        // a page fault: only user mode is translated (mmu.c)
        if (sched_cur && sched_cur->privs == PRIV_USER) mmu_fault(sched_cur, param);
    }

    // The syscall could not finish because the task had to block.
    // Rewind one word so it re-executes the syscall opcode when it
    // wakes: the arguments are still on its own stack, untouched, so
    // the call simply happens again. (Both doors trap one word past
    // a single-word opcode, so the arithmetic is the same for the
    // gateway and for an emulated host opcode.)
    if (sys_restart) {
        returnpc = returnpc - (me && me->w32 ? 4 : sizeof(int));   // its word: a 32-bit program's OPCD is 4 bytes (plan-compat32)
        sys_restart = 0;
    }

    // The fast path. A syscall, or an opcode emulated for a protected
    // task, that left the task able to run and asked for no switch goes
    // straight back to it while its slice lasts. Picking costs the same
    // whether anything changed or not, and most syscalls change nothing:
    // a task they wake waits at most the rest of a slice. The slice is
    // kept here, in software, because c4m's cycle interrupt fires only
    // when the counter is a multiple of the interval, and every multiple
    // that falls inside the kernel is lost -- without this a task making
    // a syscall at the wrong moments would never be preempted.
    t = sched_cur;
    // a favoured task that has woken goes first (nice, above)
    fv = (sched_nniced && sched_lockdepth == 0 && t->state == TS_RUNNING && !t->cpuidle)
        ? sched_waker(t) : 0;
    if (fv) {
        n = fv;
        sched_slice0 = acct_in;
        sched_slice0ms[cpu_self->id] = d;
    }
    else if ((trap == C4IX_TRAP_ILLOP || trap == C4IX_TRAP_PM) && !sched_resched
        && t->state == TS_RUNNING && SCHED_STAYS(t)
        && (!sched_interval || (acct_in - sched_slice0 < sched_turn(t) && d - sched_slice0ms[cpu_self->id] < SCHED_TURN_MS * (t->nice < 0 ? 1 - t->nice : 1))))
        n = t;
    // An IPI arrives whatever the mask: a task that masked preemption (an
    // idle loop under sched_lock)
    // keeps the CPU. What it was sent for is found when the mask lifts.
    else if (trap == C4IX_TRAP_HARD_IRQ && sched_lockdepth > 0 && t->state == TS_RUNNING)
        n = t;
    // a favoured task's turn is several slices
    else if (trap == C4IX_TRAP_HARD_IRQ && t->nice < 0 && t->state == TS_RUNNING && !sched_resched &&
             sched_mine(t) && acct_in - sched_slice0 < sched_turn(t) && d - sched_slice0ms[cpu_self->id] < SCHED_TURN_MS * (1 - t->nice))
        n = t;
    else {
        n = sched_pick(t);
        // Several CPUs: a task preempted while another CPU idles keeps
        // this one, and what is ready goes to the idle one (smp_kick).
        // Switched out here, it could not: it would be this CPU's until its
        // next trap, which would switch the two back, and so on, one CPU
        // taking turns between them while the other parked. (Preempted: its
        // slice ran out, at the cycle interrupt or in a syscall; not a yield.)
        if (smp_ncpu > 1 && n != t && t->state == TS_RUNNING && !t->cpuidle && n->privs == PRIV_USER &&
            sched_mine(t) &&
            (trap == C4IX_TRAP_HARD_IRQ || ((trap == C4IX_TRAP_ILLOP || trap == C4IX_TRAP_PM) && !sched_resched)) &&
            smp_idlefor(n) >= 0) n = t;
        sched_slice0 = acct_in;
        sched_slice0ms[cpu_self->id] = d;
    }
    // (kept, and it was woken in its own trap: it is running, not waiting its turn)
    if (n == t && t->q == Q_READY) { q_off(t); t->state = TS_RUNNING; }
    sched_resched = 0;
    // An execve forged the running task a new context: it is resumed
    // from that even if it is picked again, and the trap's registers,
    // the old image's, are not saved over it.
    reload = sched_reload;
    sched_reload = 0;
    if (n != t || reload) {
        sched_wake = 1;
        if (!reload) {
            t->sv = SV_REGS;
            t->sv_a = a; t->sv_bp = bp; t->sv_sp = sp; t->sv_pc = returnpc;
        }
        // to the queue's tail, unless it is going on or it is an idle task
        if (t->state == TS_RUNNING) {
            t->state = TS_READY;
            if (n != t && !t->cpuidle) rq_add(t);
        }
        if (n->sv == SV_REGS) {
            a = n->sv_a; bp = n->sv_bp; sp = n->sv_sp; returnpc = n->sv_pc;
        } else {
            // SV_FRAME: registers derive from the pair. sp lands just
            // past it, exactly where the frame's LEV would have left it.
            a = 0;
            bp = n->sv_bp;
            sp = n->sv_sp + 2 * (n->w32 ? 4 : sizeof(int));   // its words' (plan-compat32)
            returnpc = n->sv_pc;
        }
        // the mask travels with the task, not with the machine
        t->lockdepth = sched_lockdepth;
        sched_lockdepth = n->lockdepth;
        q_off(n);
        n->state = TS_RUNNING;
        n->woke = 0;
        sched_cur = n;
        if (smp_ncpu > 1) {
            // this CPU stays on t's stack until the trap returns
            if (n != t) cpu_self->prev = t;
            n->oncpu = cpu_self->id + 1;
            SMP_IDLE(cpu_self->id, n == cpu_self->idle);
            if (n != t && n == cpu_self->idle) smp_park[cpu_self->id] = 1;
        }
        loader_switch(n);
        ++sched_switches;
    } else if (t->state == TS_ZOMBIE) {
        // The task died and nothing else is runnable: with no context
        // to resume, the kernel cannot return from this trap.
        kputs("c4ix: panic: last task exited with nothing to switch to\n");
        exit(-1);
    }

    // A user task resumes behind the boundary; the kernel does not.
    mode = (sched_cur->privs == PRIV_USER)
        ? C4IX_MODE_PROTECTED : C4IX_MODE_UNPROTECTED;

    // Preemption for whoever is about to run. sched_lockdepth was
    // swapped above, so it already belongs to the incoming task: a
    // task that trapped while holding the mask gets it back, and one
    // that did not gets a running clock. Writing the frame slot rather
    // than the machine leaves the interrupt off until TLEV has finished
    // installing the context -- there is no half-switched window for it
    // to land in.
    interval = (sched_interval && sched_lockdepth == 0) ? sched_interval : 0;

    // If the task about to run has a signal waiting, enter its handler
    // instead -- by rewriting the very registers just settled on.
    //
    // This is the ONLY delivery point, and it is here for a reason.
    // Above, a SV_FRAME task has already been turned into real
    // registers, so this never sees a forged frame; and whether or not
    // a switch happened, a/bp/sp/returnpc now describe the incoming
    // context, so the same code serves both. The mode and interval
    // just computed are handed over to be stored in the frame the
    // handler returns through, while this frame keeps them -- which is
    // what runs the handler itself in the task's own mode. Almost no
    // task has a signal waiting, and the count says so without a call.
    if (sched_cur->ck_sigpend)
        ck_signal_deliver(sched_cur, &a, &bp, &sp, &returnpc, mode, interval);

    // (the CPU's count takes the trap's cycles and the task's before it at once)
    d = acct_out;
    acct_out = __c4_cycles();
    if (me) {
        me->kacc = me->kacc + (acct_out - acct_in) - rc;
        acct_cpu(me, acct_out - d, acct_out - acct_in);
        if ((me->uacc | me->kacc) & ACCT_FOLD_AT) acct_fold(me);
    }

    // The lock: work for an idle CPU first, while it is still held; then
    // a kernel task keeps a hold of its own while it runs, and the
    // handler lets go of its.
    if (smp_ncpu > 1) {
        if (smp_idlemask & ~(1 << cpu_self->id)) {
            d = __time();
            if (sched_wake || d != smp_kickms) {
                sched_wake = 0;
                smp_kickms = d;
                smp_kick(d);
            }
        }
        hold = sched_cur->privs == PRIV_KERNEL && !sched_cur->cpuidle;
        if (cpu_self->bkl_task && !hold) { bkl_drop(); cpu_self->bkl_task = 0; }
        else if (!cpu_self->bkl_task && hold) { bkl_take(); cpu_self->bkl_task = 1; }
        bkl_drop();
    }

    if (mmu_on && smp_ncpu > 1) mmu_trap_out(sched_cur);
    // The flag stays set for the WHOLE handler, not just the service
    // call: everything below it -- task_release, the slab allocator,
    // any kprintf -- takes sched_lock, and an unlock outside the flag
    // would re-arm the cycle interrupt while the handler is still
    // mid-switch, letting a nested trap corrupt the switch it was
    // performing.
    sched_intrap = 0;
}

// Ctrl-C. c4m catches the host signal, records it, and raises
// TRAP_SIGNAL at the next instruction boundary with whatever handler
// was registered -- so it arrives here like any other trap.
//
// What should die is the program that is running, not the machine,
// and not whichever task the signal happened to land on. Since the
// console stopped blocking the host, the idle loop runs alongside
// user work, so "the current task" is as likely to be the kernel's
// idle loop as the program the person meant to stop.
//
// C4IX has no process groups and does not need them. A terminal picks
// its foreground job from a structure that is already here: init waits
// on the program it launched, a shell waits on the job it is running,
// so DESCEND THE WAIT CHAIN and the innermost task is the one in
// front. C4KE asks its programs to declare themselves instead
// (c4ke_set_focus), which is why the compat layer accepts that call
// and ignores it -- this answer is derived, and cannot go stale.
// Whom a parked task is waiting on: its vfork child, the task its wait
// names, or for a waitpid(-1) its newest child still alive.
static struct task *sched_waitee(struct task *t) {
    struct task *n, *c;
    if (t->state != TS_WAITING && t->state != TS_VFORK) return 0;
    if (t->wait_for != -1) return task_get(t->wait_for);
    c = 0;
    n = task_head;
    while (n) {
        if (n->parent == t->id && n->state != TS_ZOMBIE) c = n;
        n = n->next;
    }
    return c;
}

// The session's top-level program: whatever a kernel task waits on --
// other than the kernel itself, which waits on the idle task.
static struct task *sched_session() {
    struct task *t, *n;
    t = 0;
    n = task_head;
    while (n) {
        if (n != kernel_task && n->privs == PRIV_KERNEL && n->state == TS_WAITING) {
            if ((t = task_get(n->wait_for))) break;
        }
        n = n->next;
    }
    return t;
}

static struct task *sched_foreground() {
    struct task *t, *n;
    int guard;

    if (!(t = sched_session())) return 0;
    // Then inwards, one job at a time. The guard is paranoia about a
    // wait cycle, which should be impossible.
    guard = 0;
    while (guard < 32) {
        if (!(n = sched_waitee(t))) break;
        t = n;
        ++guard;
    }
    return (t->state == TS_ZOMBIE) ? 0 : t;
}

// The session's shell parked on console input is waiting to be typed at,
// which means the Ctrl-C was typed AT it. Nothing to cancel -- and in
// particular not a background job, which is not in front of anything.
// A job the shell runs that waits for a line (passwd asking for a
// password, cat) is in front, and is the one interrupted.
static int sched_reading_console(struct task *t) {
    return t && t->state == TS_BLOCKED && t->block_vn
        && t->block_vn->type == VN_CONSOLE;
}

// Interrupt the foreground job below one task -- a terminal's own Ctrl-C.
// The console's Ctrl-C starts from the session's top-level program; a
// terminal window (c4ix-desktop) starts from the shell it runs, and
// descends the same wait chain from there. Nothing is printed: the caller
// is the terminal, and it shows ^C in its own window. 1 if a job was
// cancelled or signalled, 0 if the root was not waiting on anything.
int sched_intr_below(struct task *root) {
    struct task *t, *n;
    int guard;
    if (!root) return -1;
    t = root;
    guard = 0;
    while (guard < 32) {
        if (!(n = sched_waitee(t))) break;
        t = n;
        ++guard;
    }
    if (t == root || t->state == TS_ZOMBIE || t->privs != PRIV_USER) return 0;
    if (!task_maysig(sched_current(), t, CK_SIGINT)) return -1;       // not the caller's (U3)
    if (ck_has_handler(t, CK_SIGINT)) { ck_kill(t->id, CK_SIGINT); return 1; }
    t->killsig = CK_SIGINT;
    TF_SET(t, TF_SIG);
    task_zombify(t, C4IX_EXIT_INTERRUPTED);
    return 1;
}

// A terminal's new size (SYS_WINSZ): SIGWINCH to ROOT and down the same
// wait chain, to each task that handles it (its default is to ignore it,
// c4ke.c). How many tasks there were.
int sched_winch_below(struct task *root) {
    struct task *t;
    int n;
    n = 0;
    t = root;
    while (t && n < 32) {
        if (t->state != TS_ZOMBIE && t->privs == PRIV_USER && task_maysig(sched_current(), t, CK_SIGWINCH)) ck_kill(t->id, CK_SIGWINCH);
        ++n;
        t = sched_waitee(t);
    }
    return n;
}

// Kernel tasks are spared (killing init or kernel ends everything). The
// victim becomes a zombie with a distinguishable status, so whoever
// waits on it learns it was interrupted.
static void sched_interrupt() {
    struct task *t;

    t = sched_foreground();
    // a shell editing its line with the console's keys (ESC _ T e,
    // console.c): the Ctrl-C is the line's, which it drops
    // -- or a program whose termios has no ISIG (ESC _ T k)
    if (t && con_intr_key(t->id, sched_reading_console(t))) return;
    if (sched_reading_console(t) && t == sched_session()) t = 0;
    // No foreground job: fall back to the running task, which covers a
    // program with nothing above it at all.
    if (!t) t = sched_cur;
    if (!t || t->privs != PRIV_USER) {
        kputs("\nc4ix: interrupt (nothing running to cancel)\n");
        return;
    }
    // Whoever typed it sees ^C, as at an ssh login; which task it was is
    // for dmesg (until 2026-12-17 the console said it too)
    con_intr_echo();
    // A C4KE program that installed a SIGINT handler gets to shut
    // itself down; that is the whole point of installing one.
    if (ck_has_handler(t, CK_SIGINT)) {
        klog("c4ix: interrupt: SIGINT to task %d '%s'\n", t->id, t->name);
        ck_kill(t->id, CK_SIGINT);
        return;
    }
    klog("c4ix: interrupt: cancelling task %d '%s'\n", t->id, t->name);
    t->killsig = CK_SIGINT;
    TF_SET(t, TF_SIG);
    task_zombify(t, C4IX_EXIT_INTERRUPTED);
}

// ---- shutdown ----
//
// SYS_SHUTDOWN (shutdown.c: shutdown, poweroff, reboot) and the host's
// SIGTERM (a PC's power button, c4pc's pc.c) end the machine as the
// session's last exit does: every program's task goes, init's wait for
// the shell returns, sched_run ends with no task still to finish, and the
// kernel task's end (boot.c) unmounts the disks clean and says the
// machine is done -- off, or restarted (C4IX_EXIT_REBOOT). A program
// that handles SIGTERM is asked first; what is left after
// SCHED_HALT_GRACE ms is killed, and so is anything started since.

// every program's task but SPARE: SIGTERM to each (its handler's, or
// its end), or (KILL) its end
static void sched_halt_sweep(struct task *spare, int kill) {
    struct task *t;
    t = task_head;
    while (t) {
        if (t != spare && t->privs == PRIV_USER && t->state != TS_ZOMBIE && (kill || !(t->tflags & TF_HALTHOLD))) {
            if (!kill) ck_kill(t->id, CK_SIGTERM);
            else {
                t->killsig = CK_SIGKILL;
                TF_SET(t, TF_SIG);
                task_zombify(t, C4IX_EXIT_INTERRUPTED);
            }
        }
        t = t->next;
    }
    sched_wake = 1;
}

// HOW 0 off, 1 restarted. The caller's own task is spared, to say so and
// exit; WHY goes in the log. 0, or -1 if a shutdown has begun already.
int sched_halt(int how, char *why) {
    int now;
    if (sched_halting) return 0 - 1;
    now = __time();
    sched_halting = now ? now : 1;
    sched_halt_ms = now;
    sched_halt_how = how;
    kprintf("\nc4ix: %s: %s\n", why, how ? "restarting" : "shutting down");
    sched_halt_sweep(sched_cur && sched_cur->privs == PRIV_USER ? sched_cur : 0, 0);
    return 0;
}

// ---- the common face ----

// SYS_AFFINITY: the CPUs task ID may run on, bit k for CPU k, 0 for any;
// MASK < 0 only asks. Its mask before, or -1: no such task, or one that
// is not a program's (kernel tasks are CPU 0's, idle tasks their own
// CPU's). A task running where it may no longer goes at its next trap --
// at once, if it is the caller.
int sched_affinity(int id, int mask) {
    struct task *t;
    int old;
    sched_lock();
    t = task_get(id);
    if (!t || t->cpuidle || t->privs == PRIV_KERNEL) { sched_unlock(); return 0 - 1; }
    old = t->cpumask;
    if (mask >= 0) {
        t->cpumask = mask;
        TF_PUT(t, TF_PINNED, mask);
        TF_CLR(t, TF_PINSOFT);
        sched_wake = 1;
        if (t == sched_cur) sched_resched = 1;
    }
    sched_unlock();
    return old;
}

// A program that draws runs on CPU 0, where the display is: its frames go there
// anyway, each from another CPU a round trip to it, and it is what a person watches.
// Not if anything chose its CPUs (pin), and not its children: what a desktop starts
// from a Terminal, a build among them, may run anywhere.
void sched_softpin(struct task *t) {
    if (t->cpumask || t->privs != PRIV_USER) return;
    sched_affinity(t->id, 1);
    TF_SET(t, TF_PINSOFT);
}

void sched_yield() {
    if (!sched_cur) return;
    // Already inside the trap handler: it switches on the way out,
    // which IS the yield -- once it knows not to take the fast path.
    // Raising another trap here would nest.
    if (sched_intrap) { sched_resched = 1; return; }
    // A user task gets here in its own context: task_shim, once its entry
    // has returned, dying through task_exit. That is protected mode, and
    // __c4_trap does not leave it (on c4m or libjs), so the handler would
    // run protected, every host opcode in it a nested trap that the
    // re-entry guard drops. It reaps there, so a dead task's frees were
    // all dropped: each cc left c4sc's stack (4 MB then) and its image behind.
    // The syscall gate raises the trap unprotected.
    if (sched_cur->privs == PRIV_USER) { __c4_opcode(0, 0, 0, SYS_YIELD); return; }
    __c4_trap(C4IX_TRAP_SOFT_IRQ, 0);
}

// ---- task start and end ----

static int task_lost() {
    kputs("c4ix: panic: task escaped its shim\n");
    exit(-1);
    return 0;
}

// Every task starts here (via the forged frame): run the image's
// constructors, call the real entry, run its destructors, and turn
// the return value into an exit.
//
// The constructors run HERE rather than at load time because this is
// the first code that executes as the new task. The loader runs in
// the SPAWNING task's context -- the new task does not exist yet, so
// a constructor asking who it is would be told the parent. C4KE's u0
// caches its pid and its parent's and installs eight signal handlers
// in its constructor, so every one of them would have been wired to
// the wrong task.
//
// Destructors run in reverse, the C convention, and it matters here:
// u0's own destructor frees the table the others might use. This is
// the first time C4IX has run them at all -- an X1 debt, closed by
// having somewhere to run them that still has the image mapped.
static int task_shim(int entry, int argc, int argv) {
    struct task *t;
    int e, r, i;

    t = sched_cur;
    i = 0;
    while (i < t->img_ncons) {
        e = ((int *)t->img_cons)[i];
        // The one argument is u0's `int *c4r` module pointer, which it
        // stores and never dereferences. A constructor declared with
        // no parameters simply never reads it.
        e(0);
        ++i;
    }
    e = entry;
    r = e(argc, argv);
    i = t->img_ndes;
    while (i) {
        --i;
        e = ((int *)t->img_des)[i];
        e();
    }
    task_exit(r);
    return 0;   // unreachable
}

// Inside the trap handler a death is a state change, which the switch
// on the way out acts on: someone else is picked, and the zombie never
// comes back. Outside it -- a task whose entry returned, in task_shim --
// the dying task is still running its own code on its own stack, a user
// task behind protected mode, and that is no place to die from:
// task_zombify releases the task to its waiter there and then, and the
// release takes the scheduler lock, which from protected mode is itself
// a trap, out of which the zombie is never picked again, half released.
// So it leaves the code in sched_dying and dies in the trap it raises next.

void task_exit(int code) {
    if (sched_intrap) {
        task_zombify(sched_cur, code);
        return;
    }
    sched_dying_code = code;
    sched_dying = 1;
    // a zombie is never picked again
    while (1) sched_yield();
}

// Block until t exits. No spinning: the caller parks in TS_WAITING
// and task_zombify wakes it with the exit code when t dies (and has
// reaped t by then -- t must not be touched after waking).
int task_wait(struct task *t) {
    struct task *me;
    int code;

    // The look at T and the start of the wait are one step, the cycle
    // interrupt masked: T exiting between the two woke nobody, and the
    // wait never ended (init's, so the machine never shut down: 2026-12-15)
    sched_lock();
    if (t->state == TS_ZOMBIE) {
        code = t->exitcode;
        task_release(t);
        sched_unlock();
        return code;
    }
    me = sched_cur;
    me->wait_for = t->id;
    me->wait_posix = 0;
    task_state(me, TS_WAITING);
    sched_unlock();
    while (me->state == TS_WAITING) sched_yield();
    return me->wait_result;
}

// Build the stack + fake frame that makes a never-run task resumable:
// sched_trap turns it into registers. Layout (see test_coop_switch.c):
//   X[0] saved bp (junk; the entry's ENT overwrites X[1], not this)
//   X[1] return pc -> task_shim
//   X[2] where task_shim's own LEV would land -> task_lost
//   X[3..5] task_shim's args, last first: argv, argc, entry
int sched_next_stack_words;
// An idle task's stack comes from the kernel arena instead (sched_init)
static int sched_next_kstack;

int sched_forge(struct task *t, int entry, int argc, int argv) {
    int *stk, *x;
    int i, words;

    words = sched_next_stack_words > C4IX_STACK_WORDS ? sched_next_stack_words : C4IX_STACK_WORDS;
    if (sched_next_kstack) {
        words = KMEM_STACK_BYTES / sizeof(int);
        if (!(stk = (int *)kmem_alloc(words * sizeof(int)))) return 0;
    } else if (!(stk = (int *)umalloc_stack(words * sizeof(int)))) return 0;
    memset(stk, 0, words * sizeof(int));
    x = stk + words - 8;              // slack above, as C4KE leaves
    t->stack_words = words;
    // the guard: the stack grows down towards it
    i = 0;
    while (i < C4IX_STACK_GUARD) { stk[i] = C4IX_STACK_POISON; ++i; }

    x[0] = 0;
    x[1] = (int)&task_shim;
    x[2] = (int)&task_lost;
    x[3] = argv;
    x[4] = argc;
    x[5] = entry;

    t->stack = (int)stk;
    t->sv = SV_FRAME;
    t->sv_sp = (int)x;
    t->sv_bp = 0;
    t->sv_pc = (int)&task_shim;
    return 1;
}

// ---- vfork ----
//
// The child borrows the parent's image, library data and heap until it
// execs or exits, and the parent waits in TS_VFORK meanwhile: one address
// space, as on any machine without an MMU. What it cannot borrow is the
// parent's stack. On a register machine the child runs on it, below the
// frame that called vfork, and that frame's state is in registers the
// kernel saved. Here the stack IS the registers: the caller F of vfork
// has its expression temporaries pushed below its locals -- in `pid =
// vfork()`, the address of pid -- and the child's first call would write
// its own frame over them, and over vfork's return address.
//
// So the child gets a stack of its own, and the trap returns it from
// vfork straight into F: pc is vfork's return address, bp is F's frame,
// in the parent's stack, so F's locals are the parent's own -- which is
// what vfork promises, and what Busybox's spawn() uses, a child's
// failed = errno that the parent reads -- and sp is in the new stack,
// over a copy of everything between vfork's frame and F's, its
// temporaries among it. A function the child calls builds its frame
// there, and the parent's stack below F is never touched.
//
// BP is the frame of the function that executed SYS_VFORK, libc's vfork:
// it must call nothing, so that its caller is F. The usual rule then
// holds as it does everywhere: the child must not return from F, which
// would put it back on the parent's stack, and must leave by execve or
// _exit.
int sched_vfork(int bp) {
    struct task *p, *c;
    int *w;
    int n, top, fr[2], ws;

    p = sched_cur;
    ++p->nsyscalls;
    if (p->privs != PRIV_USER) return -1;
    // (BP is whatever the program left in the register: its frame, and the
    // bytes to copy, must be its own)
    w = (int *)bp;
    ws = p->w32 ? 4 : sizeof(int);   // its word: a 32-bit program's frame is 4-byte words (plan-compat32)
    if (p->w32) {
        if (!uaccess(bp, 8, 0)) return -1;
        fr[0] = sched_rd4(bp); fr[1] = sched_rd4(bp + 4);
        w = fr;
    } else if (mmu_on) {
        if (!copyin((char *)fr, bp, 2 * sizeof(int))) return -1;
        w = fr;
    }
    // [w + 2, F's bp): what F had pushed when it called, and its locals
    n = w[0] - (bp + 2 * ws);
    if (n < 0 || n > C4IX_STACK_WORDS * sizeof(int) / 2) return -1;
    if (!uaccess(bp + 2 * ws, n, 0)) return -1;
    if (!(c = task_vchild(p))) return -1;
    top = mmu_uva(c->stack + (c->stack_words - 8) * sizeof(int));   // sched_forge's slack, where the child sees it
    c->sv = SV_REGS;
    c->sv_a = 0;
    c->sv_bp = w[0];
    c->sv_pc = w[1];
    c->sv_sp = top - n;
    memcpy((char *)c->sv_sp, (char *)(bp + 2 * ws), n);
    p->posix = 1;
    p->wait_for = c->id;
    task_state(p, TS_VFORK);
    TF_SET(p, TF_NOPAGE);
    return c->id;
}

// ---- fork ----
//
// With the MMU a child can have memory of its own at the parent's
// addresses (mmu.c mmu_fork): a copy of all of it, its stack among it.
// So the child goes on from where the parent does, in its own copy of the
// same frames, and nothing is borrowed: the parent does not wait. As with
// vfork, the trap returns the child from the function that executed
// SYS_FORK (libc4ix's ufork) into its caller, with 0 (task_fork), and the
// parent from it as from any syscall, with the child's id. Without the
// MMU there is one heap and nowhere to put a copy at the same addresses:
// ENOSYS (libc's fork sets errno from the result). Nor from a vfork child,
// which has its parent's memory, nor a thread (POSIX copies the calling
// thread alone; C4IX's threads share their leader's stack region list).
int sched_fork(int bp) {
    struct task *p, *c;
    p = sched_cur;
    ++p->nsyscalls;
    if (p->privs != PRIV_USER || !mmu_on || !mmu_uoff || (p->tflags & (TF_VFCHILD | TF_THREAD)) || p->nthreads) return 0 - 38;
    if (!uaccess(bp, 2 * (p->w32 ? 4 : sizeof(int)), 0)) return 0 - 14;
    if (!(c = task_fork(p, bp))) return 0 - 12;
    p->posix = 1;
    return c->id;
}

// Point a not-yet-started task's argv somewhere else. The forged frame
// holds whatever the spawner passed, which for a C4KE program is a
// borrowed pointer the caller is about to reuse or free -- so the
// compat layer copies it and then patches the copy in here. Only
// valid while the task is still SV_FRAME; once it has run, argv is
// wherever its own frame put it.
// The frame is T's, written in its space whoever spawns it (plan-procspace
// P2): before mmu_adopt, at its memory's address; after, at its user one
void sched_forge_argv(struct task *t, int argv) {
    int v[1];
    if (!t || t->sv != SV_FRAME) return;
    v[0] = mmu_uva(argv);
    uspace_write(t, t->sv_sp + 3 * sizeof(int), (char *)v, sizeof(int));
}

// ---- lifecycle ----

// The processors C4IX uses: libjs's SMP, which has the window, up to
// CPU_MAX; otherwise one.
int sched_ncpus() {
    int n;
    if (!host_has(C4IX_I_C4MJS) || !host_has(C4IX_I_SMP)) return 1;
    n = __c4_cpu_count();
    return n > CPU_MAX ? CPU_MAX : n;
}

// ---- off the boot stack ----
//
// The machine starts the kernel on its boot stack, the megabyte at the top
// of memory, above the heap. While the kernel task stood on it -- main,
// parked in sched_run for as long as the machine ran -- a program that
// wrote past the top of the heap landed in its frames, and nothing noticed
// until shutdown, or until something switched to it. So main's work after
// boot is the kernel task's on a stack from the kernel arena, the boot
// stack is left with only main's own frame on it, and libjs guards it:
// from then on a read or write there halts the machine, naming the pc and
// the address (libjs/c4m.js, guardHit), before it can do harm. At the end
// the guard is lifted and the kernel comes back, so main returns as it
// always did, through the image's destructors.
//
// Both hops are a trap whose handler swaps the registers with the ones
// saved on the other side, as every task switch is (sched_trap).
static int hop_sp, hop_bp, hop_pc;   // the side that is not running
static int hop_entry, hop_argc, hop_argv, hop_ret;

static void sched_hop(int interval, int trap, int param, int mode, int a, int bp, int sp, int returnpc) {
    int x;
    x = sp; sp = hop_sp; hop_sp = x;
    x = bp; bp = hop_bp; hop_bp = x;
    x = returnpc; returnpc = hop_pc; hop_pc = x;
}

// The boot stack guarded (1) or not (0), where libjs can
static void sched_bootguard(int on) {
    if (host_has(C4IX_I_C4MJS)) *(int *)C4IX_BOOT_GUARD = on;
}

// Where the first hop lands: the kernel task's stack, with nothing below.
static void sched_kmain() {
    int e;
    install_trap_handler(0);
    sched_bootguard(1);
    e = hop_entry;
    hop_ret = e(hop_argc, hop_argv);
    sched_bootguard(0);
    install_trap_handler((int)&sched_hop);
    __c4_trap(C4IX_TRAP_SOFT_IRQ, 0);
}

int sched_offboot(int entry, int argc, int argv) {
    int *stk, *x;
    if (!(stk = (int *)kmem_alloc(KMEM_STACK_BYTES))) {
        kputs("c4ix: panic: no stack for the kernel task\n");
        exit(-1);
    }
    // a return from sched_kmain, which never returns, is lost
    x = stk + KMEM_STACK_BYTES / sizeof(int) - 8;
    x[0] = (int)&task_lost;
    hop_entry = entry; hop_argc = argc; hop_argv = argv;
    hop_sp = (int)x; hop_bp = 0; hop_pc = (int)&sched_kmain;
    install_trap_handler((int)&sched_hop);
    __c4_trap(C4IX_TRAP_SOFT_IRQ, 0);
    // back from the kernel task: everything has shut down
    install_trap_handler(0);
    return hop_ret;
}

// This CPU's traps: the handler, and preemption. Every CPU's own.
static void sched_arm(int interval) {
    install_trap_handler((int)&sched_trap);
    if (interval) {
        __c4_configure(C4IX_CONF_TRAP_RESTORES_INTERVAL, 1);
        __c4_configure(C4IX_CONF_HANDLER, (int)&sched_trap);
        __c4_configure(C4IX_CONF_INTERVAL, interval);
    }
}

// Another CPU, from __c4_cpu_start: its struct cpu is its own copy of
// the window, so it says who it is there, arms its traps, and becomes
// its idle task, which the task list already has. That parks until an
// IPI says there is work, which arrives as a cycle interrupt and is a
// switch like any other. At shutdown it halts.
static void smp_ap() {
    struct task *me;
    int k, r;
    k = __c4_cpu_id();
    me = smp_idle_t[k];
    cpu_self->id = k;             // the rest of the window starts zeroed
    cpu_self->cur = me;
    cpu_self->idle = me;
    acct_out = __c4_cycles();
    sched_arm(sched_interval);
    mmu_cpu(k);
    while (!smp_stopping) {
        // A switch back to this loop sets the park word, so that the
        // park below falls through and the loop settles first. The loop
        // can be switched out anywhere -- an IPI held while it had the
        // lock lands as it lets go -- and comes back where it was: a
        // park then would keep the mark of the task it ran meanwhile
        // (oncpu, smp_settle), which no CPU then resumes and no IPI is
        // sent for (smp_kick). A -j 3 build in 32 MB stopped so: b4ke
        // ready, three children to reap, three CPUs parked. (Not while
        // the lock changes hands, though: an IPI then waits, and one that
        // waited as the lock was let go sets the park word too.)
        //
        // And any idle CPU sweeps the zombies nobody waits on, as CPU 0's
        // idle task does: a shell's background job is collected only so,
        // and with CPU 0 busy its memory stayed taken -- three programs
        // running on four CPUs kept a finished one's 20 MB, and nothing
        // moved up into it (PARALLEL=0 test-c4ix-movable).
        //
        // Shutdown (smp_stop) is looked for again once the park word is
        // clear. Its IPI says nothing a trap acts on: one that landed after
        // the loop's look above -- between the unlock below and the park,
        // where a trap sets no park word, or before the word is cleared
        // here -- was lost, and the CPU parked for good, smp_stop waiting
        // for it to count itself out (64-bit C4IX on four CPUs taking
        // turns, at some layouts and quanta: E0's TERM on the kernel task).
        // So smp_stop sets the park word too, after smp_stopping; the clear
        // here is an exchange, so the look comes after it, and the CPU
        // sees one or the other.
        if (sched_nzombies) task_reap_orphans();
        sched_lock();
        __c4_xchg((int)&smp_park[k], 0);
        if (smp_stopping) { sched_unlock(); break; }
        smp_settle();
        r = sched_ready_here();
        if (!r) SMP_IDLE(k, 1);
        sched_unlock();
        if (r) sched_yield();
        else {
            // parked: idle time that counts no cycles, as CPU 0's naps
            acct_park();
            __c4_wait((int)&smp_park[k], 0);
            acct_unpark();
        }
    }
    __c4_fadd((int)&smp_halted, 1);
    __c4_wake((int)&smp_halted, 0);
    __c4_cpu_halt();
}

void sched_init(int interval) {
    struct task *t;
    char name[TASK_NAME_MAX];
    int k;

    // The idle task first, so it is task 0, as NT's idle
    // is; then the context we are running in becomes the kernel task.
    // Both stand on the kernel arena (sched_offboot).
    sched_next_kstack = 1;
    idle_task = task_create("idle", (int)&sched_idle, 0, 0);
    sched_next_kstack = 0;
    if (!idle_task) {
        kputs("c4ix: panic: cannot create the idle task\n");
        exit(-1);
    }
    idle_task->cpuidle = 1;
    cpu_self->idle = idle_task;
    kernel_task = task_adopt("kernel");
    task_state(kernel_task, TS_RUNNING);
    idle_task->parent = kernel_task->id;
    // Processors: libjs's SMP, which has the window. Each other CPU's
    // idle task is in the list now, running, so nothing picks it, and
    // the CPU becomes it when it starts (smp_ap).
    smp_ncpu = sched_ncpus();
    kprintf("c4ix: %d processor%s\n", smp_ncpu, (smp_ncpu > 1) ? "s" : "");
    if (smp_ncpu > 1) {
        // The boot CPU's state moves into the window, where it is its
        // own: a word at a time, since memcpy is the host's and writes the
        // memory under the window, not this CPU's copy
        cpu_self = (struct cpu *)CPU_WINDOW;
        k = 0;
        while (k < sizeof(struct cpu) / sizeof(int)) {
            ((int *)cpu_self)[k] = ((int *)&cpu_boot)[k];
            ++k;
        }
        kernel_task->oncpu = 1;
        cpu_self->bkl_task = 1;
        bkl_take();               // the kernel task's: it runs, and holds the lock
        k = 1;
        while (k < smp_ncpu) {
            name[0] = 'i'; name[1] = 'd'; name[2] = 'l'; name[3] = 'e';
            name[4] = '0' + k % 10; name[5] = 0;
            if (k >= 10) { name[4] = '0' + k / 10; name[5] = '0' + k % 10; name[6] = 0; }
            if (!(t = task_adopt(name))) {
                kputs("c4ix: panic: cannot create an idle task\n");
                exit(-1);
            }
            t->cpuidle = k + 1;
            t->oncpu = k + 1;
            t->parent = kernel_task->id;
            smp_idle_t[k] = t;
            ++k;
        }
    }
    sched_nlive = 0;   // the ones that are always there are not still to finish
    sched_cur = kernel_task;
    acct_out = __c4_cycles();

    install_trap_handler((int)&sched_trap);
    // Ctrl-C arrives as a trap through the same handler, and so does the
    // host's SIGTERM: the power button (sched_halt)
    __c4_signal(__c4_sigint(), (int)&sched_trap);
    __c4_signal(CK_SIGTERM, (int)&sched_trap);
    if (interval) {
        // Ask c4m to treat the interrupt mask as part of the
        // trapped context, restored by TLEV. That is what lets
        // sched_trap set preemption for the incoming task through
        // its `interval` parameter instead of arming the machine
        // mid-switch -- and it also tells c4m that a zero interval
        // means "masked", so signals are deferred to the next
        // unmasked instruction rather than delivered into a
        // handler that cannot accept them.
        //
        // Only meaningful with preemption: without it the interval
        // is always zero and nothing would ever be delivered.
        __c4_configure(C4IX_CONF_TRAP_RESTORES_INTERVAL, 1);
        sched_interval = interval;
        __c4_configure(C4IX_CONF_HANDLER, (int)&sched_trap);
        __c4_configure(C4IX_CONF_INTERVAL, interval);
        kprintf("c4ix: cycle interval set to %dk\n", interval / 1024);
    }
    klog("sched: round robin by nice, a slice of %d cycles; idle task %d, kernel task %d\n",
        interval, idle_task->id, kernel_task->id);

    // and the other CPUs, each on a stack of its own, in the kernel arena
    k = 1;
    while (k < smp_ncpu) {
        if (!(smp_stack[k] = (int)kmem_alloc(SMP_STACK_BYTES))) {
            kputs("c4ix: panic: cannot start the other processors\n");
            exit(-1);
        }
        __c4_cpu_start(k, (int)&smp_ap, smp_stack[k] + SMP_STACK_BYTES);
        kprintf("c4ix: CPU %d stack allocated: 0x%08x, CPU booting\n", k, smp_stack[k]);
        klog("smp: CPU %d started, %d-byte stack at 0x%08x, idle task %d\n",
            k, SMP_STACK_BYTES, smp_stack[k], smp_idle_t[k]->id);
        ++k;
    }
    sched_banner();
}

// What the machine is, said once at boot, where libjs says it: the
// memory and its layout, and the processors -- which share all of it and
// the one heap, each with nothing of its own but its window (and its idle
// task's stack, in the kernel arena). From the bottom: the kernel image,
// the kernel arena (which starts where the heap does: the va area is the
// heap's first block, taken before main), the heap programs use, whatever
// the host keeps for itself (the mailbox), the boot stack, guarded, and
// the arguments above it, which are the rest.
static void sched_banner() {
    int hb, he, bb, bt;
    if (host_has(C4IX_I_C4MJS)) {
        hb = *(int *)C4IX_HEAP_BASE;
        he = *(int *)C4IX_HEAP_END;
        bb = *(int *)C4IX_BOOT_BASE;
        bt = *(int *)C4IX_BOOT_TOP;
        kprintf("c4ix: %d MB of memory:\n", (bt + 4096) / 1048576);
        kprintf("  [mem 0x%08x-0x%08x] Kernel image (%d KB)\n", 0, hb - 1, hb / 1024);
        kprintf("  [mem 0x%08x-0x%08x] Kernel arena - tasks, files, kernel stacks (%d KB)\n",
            hb, kmem_end - 1, (kmem_end - hb) / 1024);
        kprintf("  [mem 0x%08x-0x%08x] Heap - all your applications and memory (%d MB)\n",
            kmem_end, he - 1, ((he - kmem_end) / 1024) / 1024);
        if (bb > he)
            kprintf("  [mem 0x%08x-0x%08x] Reserved by the host - its mailbox (%d KB)\n", he, bb - 1, (bb - he) / 1024);
        kprintf("  [mem 0x%08x-0x%08x] Boot stack, guarded (%d KB)\n", bb, bt - 1, (bt - bb) / 1024);
        kprintf("  [mem 0x%08x-0x%08x] Arguments (%d KB)\n", bt, bt + 4095, 4);
    }

    if (smp_ncpu > 1) {
        kprintf("  %s\n  CPUs share all memory and the heap\n  each with a %d-byte window of its own at 0x%08x\n",
            host_has(C4IX_I_PAR) ? "a thread each, all at once" : "simulated, taking turns on one thread",
            256, CPU_WINDOW);
    }
}

// Shutdown, from the kernel task: the other CPUs halt. Each takes the
// lock on its way out, so the kernel task lets go of its own meanwhile,
// masked -- an IPI could still arrive, and must not switch it away.
static void smp_stop() {
    int k, h;
    if (smp_ncpu < 2) return;
    __c4_configure(C4IX_CONF_INTERVAL, 0);
    ++sched_lockdepth;
    ++cpu_self->lkop;
    if (cpu_self->bkl_task) { cpu_self->bkl_task = 0; bkl_drop(); }
    --cpu_self->lkop;
    // Each CPU's park word is set and woken as well as its IPI sent: an
    // IPI alone that landed in an idle loop's pass, after its look at
    // smp_stopping, was lost (smp_ap), and the CPU parked for good.
    __c4_xchg((int)&smp_stopping, 1);
    k = 1;
    while (k < smp_ncpu) {
        __c4_xchg((int)&smp_park[k], 1);
        __c4_wake((int)&smp_park[k], 0);
        __c4_ipi(k);
        ++k;
    }
    while ((h = smp_halted) < smp_ncpu - 1) __c4_wait((int)&smp_halted, h);
    ++cpu_self->lkop;
    bkl_take();
    cpu_self->bkl_task = 1;
    --cpu_self->lkop;
    --sched_lockdepth;
    if (sched_interval) __c4_configure(C4IX_CONF_INTERVAL, sched_interval);
    k = 1;
    while (k < smp_ncpu) { kmem_free((char *)smp_stack[k]); smp_stack[k] = 0; ++k; }
}

// Disarm the trap machinery: after this the scheduler is inert and
// the task list can be torn down. Without it the cycle interrupt
// would fire after main returns, into a freed task list.
// (No CPU is on any task's stack now: the others have halted.)
void sched_stop() {
    struct task *t;
    __c4_configure(C4IX_CONF_INTERVAL, 0);
    install_trap_handler(0);
    sched_interval = 0;
    sched_cur = 0;
    t = smp_ncpu > 1 ? task_head : 0;
    while (t) { t->oncpu = 0; t = t->next; }
}

// A task parked on console input: what a keystroke would wake.
static int sched_console_reader() {
    struct task *t;
    int r;
    r = 0;
    sched_lock();
    t = pl_head;
    while (t && !r) {
        r = sched_reading_console(t);
        t = t->qnext;
    }
    sched_unlock();
    return r;
}

// The idle task: what runs when nothing else can, which is to say
// almost always on an idle desktop. It returns -- and the machine shuts
// down -- once no task is left alive but the kernel, which waits on it.
static int sched_idle(int argc, int argv) {
    int nap, due, budget, ms, ready;

    nap = 0;
    while (sched_nlive > 0) {
        // Sweep zombies nobody is waiting on. This is where C4KE reaps
        // too, and it is the only thing that collects a child whose
        // parent never waits -- innerbench spawns several benches and
        // can only wait on one.
        if (sched_nzombies) task_reap_orphans();
        // writes held back (vfs.c's write-behind) go when their 5 s are up:
        // an idle machine's look, the nap below ending in time for it.
        // Here, CPU 0's idle task holds no lock (its own sched_lock is
        // further down), and vfs_wb_tick takes the kernel's lock as
        // task_reap_orphans above does, then under it what a syscall's
        // disk write takes: blk.c's blk_lk, around one synchronous command
        // to the machine at a time (disk_io; D2's queued ones are drained
        // by the machine, not waited for here). Nothing on that path
        // sleeps, yields or waits for another task: no ext2_awrite (a run
        // is never made while it is on), vfs_malloc's reclaim only frees,
        // and the cycle interrupt is off while the lock is held
        // (sched_lock_slow). The order is a syscall's, the kernel's lock
        // then blk_lk, and nothing holding blk_lk takes the kernel's lock,
        // so it adds no order another CPU could invert, at any count.
        if (vfs_wb_due && __time() - vfs_wb_due >= 0) vfs_wb_tick();
        if (ext2_commit_due && __time() - ext2_commit_due >= 0) vfs_e2_tick();
        // Under SMP the idle task looks at the kernel under its lock, as
        // the other CPUs' idle tasks do, and says it idles (smp_kick)
        // -- and does not nap when there is work after all: the IPI that
        // said so came while it held the lock, and changed nothing then
        ready = 0;
        if (smp_ncpu > 1) {
            sched_lock();
            // set again by an IPI that lands as the lock is let go below
            // (sched_trap): then it does not nap
            smp_park[0] = 0;
            smp_settle();
            ready = sched_ready_here();
            SMP_IDLE(0, !ready);
        }
        // The idle task runs only when nothing else can: everything alive
        // is parked on something that has not arrived, and nothing can
        // make progress until the clock or the outside world moves.
        //
        // A task reading the console is waiting for a keystroke, which
        // comes with no deadline to sleep to, so then the nap backs off
        // the way c4sh does: double it up to a ceiling well inside human
        // reaction time, so the prompt still feels immediate. (It used to
        // drop back to the floor when a pass found a task ready, which
        // since the idle task runs only when none is, it never does.)
        // Nobody reading it, the next thing that can happen is a
        // sleeper's deadline, and the nap goes straight there: one pass
        // where the backoff took seven to cover a desktop's 15 ms sleep.
        if (sched_console_reader()) {
            nap = nap ? nap * 2 : IDLE_NAP_MIN;
            if (nap > IDLE_NAP_MAX) nap = IDLE_NAP_MAX;
        } else nap = IDLE_NAP_LONG;
        // A sleeping task has a deadline, so the backoff must not
        // overshoot it: a 1ms sleep should not wait out a 20ms
        // nap. Milliseconds in, microseconds out.
        if (sched_sleep_due(&due)) {
            budget = (due - __time()) * 1000;
            if (budget < 0) budget = 0;
            if (budget < nap) nap = budget;
        }
        if (vfs_wb_due) {
            budget = (vfs_wb_due - __time()) * 1000;
            if (budget < 0) budget = 0;
            if (budget < nap) nap = budget;
        }
        if (ext2_commit_due) {
            budget = (ext2_commit_due - __time()) * 1000;
            if (budget < 0) budget = 0;
            if (budget < nap) nap = budget;
        }
        // (an IPI ends the nap early: another CPU left work for this one,
        // or put a task to sleep with a deadline before the nap's end)
        if (smp_ncpu > 1) {
            if (!ready) sched_napto = __time() + (nap + 999) / 1000;
            sched_unlock();
        }
        // the counter stands still meanwhile: idle time in ms instead
        ms = __time();
        if (smp_ncpu > 1) {
            if (!ready && !smp_park[0]) { acct_park(); __c4_usleep(nap); acct_unpark(); }
        } else {
            __c4_usleep(nap);
            acct_napms = acct_napms + (__time() - ms);
        }
        // The cycle counter stood still while we slept, so the
        // console's own rate limit has no way to know that real
        // time passed. Tell it.
        if (smp_ncpu > 1) { sched_lock(); sched_napto = 0; }
        con_wake();
        if (smp_ncpu > 1) sched_unlock();
        sched_yield();
    }
    return 0;
}

// The kernel task's part once everything is set up: wait for the idle
// task, which ends when nothing else is alive, then reap anything nobody
// waited for.
void sched_run() {
    struct task *t;
    int live;

    task_wait(idle_task);
    smp_stop();
    // The idle task was released while it ran, so it waits on the reap
    // list for a safe point -- and with nothing left there may not be
    // another trap. Here, on the kernel's own stack, is one. (Under SMP
    // the switch away from it left its mark: this CPU is off its stack.)
    smp_settle();
    task_reap();
    live = 1;
    while (live) {
        live = 0;
        t = task_head;
        while (t) {
            if (t->state == TS_ZOMBIE) { task_wait(t); live = 1; t = 0; }
            else t = t->next;
        }
    }
}
