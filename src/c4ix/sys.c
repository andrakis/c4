//
// C4IX syscalls: the kernel side of the userland boundary.
//
// Two doors lead here, and both end in sys_dispatch:
//
//   1. The syscall gateway. Userland executes custom opcode SYS_*
//      (>= 200), which c4m does not implement, so it raises
//      TRAP_ILLOP into sched.c's handler. On plain c4 there is no
//      trap machinery at all, so libc4ix calls sys_dispatch through
//      the systable the loader injected -- same function, same
//      numbers, different door.
//
//   2. A protected task executing a host syscall opcode directly.
//      c4m raises TRAP_PM_VIOLATION instead of running it, and
//      sys_pmviolation emulates the opcode ON TOP OF the syscall
//      layer. That is what makes redirection universal: a program
//      that never heard of C4IX and just calls printf still has its
//      output go through the fd its parent gave it.
//
// Everything below fd-level goes through vfs.c. A syscall that must
// block (reading an empty pipe) parks the task and asks the trap
// handler to rewind the pc by one word, so the task re-executes the
// syscall opcode when it wakes -- its arguments are untouched on its
// own stack, so the call simply happens again.
//

#include "c4ix.h"

int sys_restart;    // set when the current syscall must be re-issued
int sys_conwinsz = 1638480;   // the console's size for TIOCGWINSZ: 25 << 16 | 80 (SYS_WINSZ)

// ---- 32-bit programs' words (plan-compat32) ----
// A word of a 32-bit task's at A, sign-extended, and one stored there; and
// the words a stepped read or write keeps its progress in (sys_steps): the
// call's own two arguments on the task's stack, of its word
static int sys_w32(void) { struct task *t; return (t = sched_current()) && t->w32; }
static int sys_rd4(int a) {
    char *p;
    int v;
    p = (char *)a;
    v = (p[0] & 255) | ((p[1] & 255) << 8) | ((p[2] & 255) << 16) | ((p[3] & 255) << 24);
    if (v & 0x80000000L) v = v | (0 - 1 - 0xFFFFFFFFL);
    return v;
}
static void sys_wr4(int a, int v) { char *p; p = (char *)a; p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }
static int sys_ustep_ok(int *u) { return sys_w32() ? uaccess((int)u + 4, 8, 1) : uaccess((int)(u + 1), 2 * sizeof(int), 1); }
static void sys_ustep_put(int *u, int *args) {
    if (sys_w32()) { sys_wr4((int)u + 4, args[1]); sys_wr4((int)u + 8, args[2]); return; }
    u[1] = args[1]; u[2] = args[2];
}
// A 32-bit task's call's record, while the call runs, is the kernel's copy
// of it in these words (sys_dispatch32): the checks sys_argsin makes of the
// task's pointers pass it, and nothing else of the kernel's
static int sys_c32lo, sys_c32hi;
static int sys_uacc(int p, int n, int w) {
    if (sys_c32lo && p >= sys_c32lo && n >= 0 && p + n <= sys_c32hi) return 1;
    return uaccess(p, n, w);
}
static int sys_uaccn(int p, int count, int size, int w) {
    if (sys_c32lo && p >= sys_c32lo && count >= 0 && p + count * size <= sys_c32hi) return 1;
    return uaccessn(p, count, size, w);
}

// Park the running task on a vnode. In trap context the handler
// rewinds the pc; in kernel context the caller spins on yield, which
// costs one context switch rather than one syscall.
int sys_block(struct vnode *vn, int pos) {
    struct task *t;
    t = sched_current();
    t->block_vn = vn;
    t->block_pos = pos;
    task_state(t, TS_BLOCKED);
    if (sched_in_trap()) { sys_restart = 1; return 1; }
    while (t->state == TS_BLOCKED) sched_yield();
    return 0;
}

// Sleep MS ms and run the syscall again (TCP's waits for room to write
// and for a handshake, which nothing wakes a blocked task for)
int sys_nap(int ms) {
    struct task *t;
    int until;
    t = sched_current();
    if (sched_in_trap()) {
        t->ev_wait = 0;
        t->ck_wake = __time() + ms;
        task_state(t, TS_SLEEPING);
        sys_restart = 1;
        return 1;
    }
    until = __time() + ms;
    while (__time() - until < 0) sched_yield();
    return 0;
}

// ---- poll (SYS_POLL) ----
// What each task in poll waits for, kept in the kernel's memory for the
// scheduler's look each ms (sys_pollready): the task's own list is in its
// address space under the MMU, which another task's trap cannot read. A
// slot is a task's from its first look until its poll returns, or it ends
// (sys_pollgone); a restarted poll finds its slot, and with it its deadline.
// For each, the bits of its fds (FD_MAX, two words of 32) to read
// (POLL_IN), to write (POLL_OUT), and all it polls (for POLL_HUP and
// POLL_ERR, which nobody need ask for); when its time is up; and whether
// the console is among them, whose input nothing announces.
enum { NPOLLER = 64 };
static struct task *poll_who[NPOLLER];
static int poll_rd[NPOLLER * 2];
static int poll_wr[NPOLLER * 2];
static int poll_any[NPOLLER * 2];
static int poll_until[NPOLLER];
static int poll_ever[NPOLLER];         // no time limit
static int poll_con[NPOLLER];

// T's slot (0: a free one), or -1. Under the scheduler's lock
static int poll_slot(struct task *t) {
    int k;
    k = 0;
    while (k < NPOLLER) {
        if (poll_who[k] == t) return k;
        ++k;
    }
    return 0 - 1;
}

void sys_pollgone(struct task *t) {
    int k;
    sched_lock();
    if ((k = poll_slot(t)) >= 0) poll_who[k] = 0;
    sched_unlock();
}

// P's N entries {fd, events, revents}: each's revents, how many have some;
// with slot K (not -1), what they ask noted in it
static int poll_scan(struct task *t, int *p, int n, int k) {
    struct file *f;
    int i, fd, ev, r, got, w, b;
    if (k >= 0) {
        poll_rd[k * 2] = 0; poll_rd[k * 2 + 1] = 0;
        poll_wr[k * 2] = 0; poll_wr[k * 2 + 1] = 0;
        poll_any[k * 2] = 0; poll_any[k * 2 + 1] = 0;
        poll_con[k] = 0;
    }
    got = 0;
    i = 0;
    while (i < n) {
        fd = p[i * 3];
        ev = p[i * 3 + 1];
        r = 0;
        if (fd >= 0) {
            if (!(f = fd_get(t, fd))) r = POLL_NVAL;
            else {
                r = vfs_pollev(f) & (ev | POLL_ERR | POLL_HUP);
                if (k >= 0) {
                    w = k * 2 + (fd >> 5);
                    b = 1 << (fd & 31);
                    poll_any[w] = poll_any[w] | b;
                    if (ev & POLL_IN) poll_rd[w] = poll_rd[w] | b;
                    if (ev & POLL_OUT) poll_wr[w] = poll_wr[w] | b;
                    if (f->vn->type == VN_CONSOLE) poll_con[k] = 1;
                }
            }
        }
        p[i * 3 + 2] = r;
        if (r) ++got;
        ++i;
    }
    return got;
}

// Asked each ms of a task asleep in SYS_POLL, under the scheduler's lock:
// has something it polls for come? CHANGED, some pipe or socket has
// changed since it last looked; if none has, only the console can have.
// 1 also when there is nothing to look at: it runs, and its poll looks.
int sys_pollready(struct task *t, int changed) {
    struct file *f;
    int k, fd, w, b, ev;
    if ((k = poll_slot(t)) < 0) return 1;
    if (!changed && !poll_con[k]) return 0;
    fd = 0;
    while (fd < FDT(t)->fdtop && fd < FD_MAX) {
        w = k * 2 + (fd >> 5);
        b = 1 << (fd & 31);
        if (poll_any[w] & b) {
            if (!(f = (struct file *)FDT(t)->fds[fd])) return 1;
            ev = POLL_ERR | POLL_HUP;
            if (poll_rd[w] & b) ev = ev | POLL_IN;
            if (poll_wr[w] & b) ev = ev | POLL_OUT;
            if (vfs_pollev(f) & ev) return 1;
        }
        ++fd;
    }
    return 0;
}

// poll: P's N entries looked at; if none has what it asks, a sleep until one
// does or MS have passed (-1: no limit), and the call again (sys_restart)
static int sys_poll(struct task *t, int *p, int n, int ms) {
    int k, r, now;
    now = __time();
    if (!sched_in_trap()) {
        // a kernel task's, looked at between yields
        while (!(r = poll_scan(t, p, n, 0 - 1)) && ms) {
            if (ms > 0 && __time() - now >= ms) return 0;
            sched_yield();
        }
        return r;
    }
    sched_lock();
    k = poll_slot(t);
    if (k < 0 && ms) {
        if ((k = poll_slot(0)) < 0) { sched_unlock(); return 0 - 1; }    // NPOLLER polling already
        poll_who[k] = t;
        poll_ever[k] = ms < 0;
        poll_until[k] = now + ms;
    }
    sched_evmark(t);
    r = poll_scan(t, p, n, k);
    if (r || !ms || (!poll_ever[k] && now - poll_until[k] >= 0)) {
        if (k >= 0) poll_who[k] = 0;
        sched_unlock();
        return r;
    }
    // with no limit, a look a minute anyway: a wake missed costs that
    t->ev_wait = 4;
    t->ck_wake = poll_ever[k] ? now + 60000 : poll_until[k];
    sched_unlock();
    task_state(t, TS_SLEEPING);
    sys_restart = 1;
    return 0;
}

// A pipe's write outside sys_steps' chain (sys_pipesteps). A kernel task's
// takes as long as it takes, a piece at a time, yielding while it waits. A
// host opcode's (PUTC, PUTS and PRTF's pieces) waited for room before the
// opcode began (sys_outroom), and goes in whole, past PIPE_CAP if it must:
// the opcode run again for a wait would write its first part twice. What
// one opcode writes is all a pipe can hold past PIPE_CAP, as each waits for
// PIPE_ATOM of room before it starts.
static int sys_pipewrite(struct task *t, int fd, struct file *f, char *buf, int len) {
    int r, done;
    if (sched_in_trap()) return vfs_pipewrite(f, buf, len, 1);
    done = 0;
    while (1) {
        r = vfs_pipewrite(f, buf + done, len - done, 0);
        if (r < 0) return done ? done : 0 - 1;
        done = done + r;
        if (done >= len) return done;
        if (f->flags & C4IX_O_NONBLOCK) return done ? done : 0 - 1;
        sys_block(F_WVN(f), PIPE_WRITER);
        if (!(f = fd_get(t, fd))) return done ? done : 0 - 1;
    }
}

// A terminal's write: it waits while the reader has TTY_QMAX unread, a ms
// at a time, and when the queue had no memory for all of it (tty_write).
// Waiting again once a part is in would put that part twice on the trap
// path, where the call runs again from its start: there what went is said
static int sys_ttywrite(struct task *t, int fd, struct file *f, char *buf, int len) {
    int r, done;
    done = 0;
    while (1) {
        while (!tty_room(f->vn)) {
            if (f->flags & C4IX_O_NONBLOCK) return done ? done : 0 - 1;
            if (done && sched_in_trap()) return done;
            if (sys_nap(1)) return 0;             // trap path: restarting
            if (!(f = fd_get(t, fd)) || (f->vn->type != VN_PTM && f->vn->type != VN_PTS)) return done ? done : 0 - 1;
        }
        r = vfs_write(f, buf + done, len - done);
        if (r < 0) return done ? done : 0 - 1;
        done = done + r;
        if (done >= len) return done;
        if (f->flags & C4IX_O_NONBLOCK) return done ? done : 0 - 1;
        if (done && sched_in_trap()) return done;
        if (sys_nap(1)) return 0;                 // trap path: nothing went, restarting
        if (!(f = fd_get(t, fd)) || (f->vn->type != VN_PTM && f->vn->type != VN_PTS)) return done ? done : 0 - 1;
    }
}

int sys_write(int fd, char *buf, int len) {
    struct file *f;
    struct task *t;
    int r;
    t = sched_current();
    if (!(f = fd_get(t, fd)) || !vfs_fmay(f, 1)) return -1;
    if (f->vn->type == VN_PIPE) return sys_pipewrite(t, fd, f, buf, len);
    // a terminal's reader that has TTY_QMAX unread: the writer waits, a ms at a time
    if (f->vn->type == VN_PTM || f->vn->type == VN_PTS) return sys_ttywrite(t, fd, f, buf, len);
    if (f->vn->type != VN_SOCK) return vfs_write(f, buf, len);
    // a TCP connection's send ring full: the writer waits for room, a ms at a time
    while ((r = net_write(f->vn->host, buf, len)) == NET_AGAIN) {
        // O_NONBLOCK: as much as there is room for (POLL_OUT says some)
        if (f->flags & C4IX_O_NONBLOCK) {
            if ((r = net_room(f->vn->host)) <= 0) return -1;
            return net_write(f->vn->host, buf, r);
        }
        if (sys_nap(1)) return 0;                 // trap path: restarting
        if (!(f = fd_get(t, fd)) || f->vn->type != VN_SOCK) return -1;
    }
    return r;
}

int sys_read(int fd, char *buf, int len) {
    struct file *f;
    struct task *t;

    t = sched_current();
    if (!(f = fd_get(t, fd)) || !vfs_fmay(f, 0)) return -1;
    if (f->vn->type == VN_PTM || f->vn->type == VN_PTS) return tty_sysread(t, fd, buf, len);
    while (!vfs_readable(f->vn, f->pos)) {
        // non-blocking: nothing yet is -1 (EAGAIN), and the caller polls
        if (f->flags & C4IX_O_NONBLOCK) return -1;
        if (sys_block(f->vn, f->pos)) return 0;   // trap path: restarting
        if (!(f = fd_get(t, fd))) return -1;      // table may have moved on
    }
    return vfs_read(f, buf, len);
}

enum { SYS_STEP = 131072 };

// The call again, for what is left of it: where its bytes go on, and how many,
// put in the task's own arguments at U, which are what it runs with then
// (sys_steps has seen that it may write them). ARGS is U itself where the
// arguments were not copied.
static int sys_again(struct task *t, int *args, int *u) {
    if (u != args) sys_ustep_put(u, args);
    t->stepnext = args[1];
    sys_restart = 1;
    return 0;
}

// A chain let go of (its call done, left, or its task gone): the disk's
// commands for it waited for, its read's buffer freed
void sys_steps_end(struct task *t) {
    int fail;
    blk_aheld((int)t, 1, &fail);
    if (t->stepbuf) { free(t->stepbuf); t->stepbuf = 0; }
    t->stepdone = 0;
    t->stepfail = 0;
}

// A read's steps where the disk has commands that do not wait (c4pc): two
// runs of the file in flight at a time, into the halves of the task's own
// buffer (t->stepbuf, after a header), while it naps a ms at a time and
// the CPU and the kernel's lock are the rest's; each given to the
// program's buffer in order as it comes, and the next started. Its
// position is past what is in flight; a run the disk refused ends the
// call where the bytes given end, and the position goes back to there.
enum { SB_LEN = 0, SB_SLOT = 2, SB_HEAD = 4, SB_CNT = 5, SB_END = 6, SB_FAIL = 7, SB_INFL = 8, SB_HDR = 128 };   // the header: 16 words, at 8 bytes too
static int sys_rsteps(struct task *t, struct file *f, int *args, int *u) {
    int *h;
    int i, k, s, r, want, d, moved, given;
    if (!t->stepbuf) {
        if (!(t->stepbuf = vfs_malloc(SB_HDR + 2 * SYS_STEP))) return vfs_read(f, (char *)args[1], args[2] > SYS_STEP ? SYS_STEP : args[2]);
        memset(t->stepbuf, 0, SB_HDR);
        h = (int *)t->stepbuf;
        h[SB_SLOT] = 0 - 1;
        h[SB_SLOT + 1] = 0 - 1;
        t->stepdone = 0;
        t->stepfail = 0;
    }
    h = (int *)t->stepbuf;
    given = 0;
    while (1) {
        moved = 0;
        // what has come, given in order
        while (h[SB_CNT]) {
            i = h[SB_HEAD];
            if ((s = h[SB_SLOT + i]) >= 0) {
                if (!(r = blk_adone(s, h[SB_FAIL]))) break;
                h[SB_SLOT + i] = 0 - 1;
                if (r < 0) h[SB_FAIL] = 1;
            }
            k = h[SB_LEN + i];
            if (!h[SB_FAIL] && !uaccess(args[1], k, 1)) h[SB_FAIL] = 1;
            if (!h[SB_FAIL]) {
                memcpy((char *)args[1], t->stepbuf + SB_HDR + i * SYS_STEP, k);
                t->stepdone = t->stepdone + k;
                args[1] = args[1] + k;
                args[2] = args[2] - k;
                h[SB_INFL] = h[SB_INFL] - k;
                given = given + k;
            }
            h[SB_HEAD] = i ^ 1;
            h[SB_CNT] = h[SB_CNT] - 1;
            moved = 1;
        }
        // the next runs started, while there is room and it wants more
        while (!h[SB_FAIL] && !h[SB_END] && h[SB_CNT] < 2 && (want = args[2] - h[SB_INFL]) > 0) {
            i = (h[SB_HEAD] + h[SB_CNT]) & 1;
            r = vfs_aread(f, t->stepbuf + SB_HDR + i * SYS_STEP, want < SYS_STEP ? want : SYS_STEP, &s);
            if (r <= 0) { h[SB_END] = 1; if (r < 0) h[SB_FAIL] = 1; break; }
            h[SB_LEN + i] = r;
            h[SB_SLOT + i] = s;
            h[SB_CNT] = h[SB_CNT] + 1;
            h[SB_INFL] = h[SB_INFL] + r;
            moved = 1;
        }
        if (!h[SB_CNT]) break;
        // a step's worth given: the turns go round, the next runs in
        // flight meanwhile (the disk keeps up with a look straight after:
        // QEMU's 128 KB came in before it, and the whole of a 53 MB read
        // was one trap, the shell on the other CPU kept waiting for it)
        if (given >= SYS_STEP) {
            return sys_again(t, args, u);
        }
        // something given or started: looked at again before a nap (a
        // file's, a guest's disk's: done as they start)
        if (moved) continue;
        sys_nap(1);
        return sys_again(t, args, u);
    }
    // the bytes started but not given: the position back to the end of those given
    if (h[SB_INFL]) f->pos = f->pos - h[SB_INFL];
    r = h[SB_FAIL];
    d = t->stepdone;
    sys_steps_end(t);
    if (d) return d;
    return r ? 0 - 1 : 0;
}

// A task's write to a pipe (SYS_WRITE): what there is room for; and for the
// rest the task waits on the pipe (PIPE_WRITER, vfs.c "a pipe's bytes") and
// makes the call again for what is left, its buffer and length moved on in
// its own arguments at U, as the chains below are, the bytes so far counted
// in t->stepdone and given with the last. A write of PIPE_ATOM or fewer
// goes in whole, so it waits for room for all of it. With O_NONBLOCK: what
// there was room for, or -1 (EAGAIN) for none. No reader left: -1 (EPIPE),
// or what went before. Nothing here is more than PIPE_CAP, so it is within
// the SYS_STEP of its buffer sys_argsin has checked.
static int sys_pipesteps(struct task *t, struct file *f, int *args, int *u) {
    int n, r, d;
    n = args[2];
    d = t->stepdone;
    r = vfs_pipewrite(f, (char *)args[1], n, 0);
    if (r < 0 || r == n || (f->flags & C4IX_O_NONBLOCK) || (u != args && !sys_ustep_ok(u))) {
        t->stepdone = 0;
        if (r < 0) return d ? d : 0 - 1;
        if (d + r) return d + r;
        return n ? 0 - 1 : 0;
    }
    t->stepdone = d + r;
    args[1] = args[1] + r;
    args[2] = n - r;
    if (u != args) sys_ustep_put(u, args);
    t->stepnext = args[1];
    sys_block(F_WVN(f), PIPE_WRITER);    // trap path: restarting
    return 0;
}

// A read or write of a disk's file, a step of SYS_STEP bytes a trap. The
// kernel serves a trap start to finish, holding the kernel lock, and
// nothing else runs on its CPU meanwhile -- nor anything that needs the
// lock, on any: vm mkdisk's writes of a MB were 2.6M cycles of ext2 and the
// disk's time each, against a slice of 50K, so it had nearly all of the
// machine while it wrote 1.5 GB, and the desktop and the shells froze. So
// a call for more is the same syscall again for what is left (sys_restart,
// its buffer and length moved on in the task's own arguments), and the
// turns go round between its steps. The program sees one call for the
// whole: the steps' bytes are counted (t->stepdone) and given at the last,
// or where a step falls short (a read at the end of its file). A write's
// metadata is committed once, at the last (vfs_nocommit: write-through
// files). Writes step on an ext2 file (vfs_on_disk); reads on one still on
// a disk or a drive (vfs_from_device), whose bytes the device brings.
// Where the disk has commands that do not wait (c4pc, blk_async), a
// write's runs are those (ext2_awrite), two in flight at a time while the
// next step is made, the step napping for room; the last waits for them,
// and a failed one fails the call. A read's go as sys_rsteps says.
// U: the task's own arguments, which ARGS are a copy of (sys_argsin). They are
// on its stack, or should be: a stack pointer put at memory the task may only
// read -- a library's code, which is every program's -- has its call refused,
// not its steps written there.
static int sys_steps(struct task *t, int *args, int *u, int wr) {
    struct file *f;
    int n, r, d, fail;
    if ((n = args[2]) < 0) return 0 - 1;
    if (u != args && (n > SYS_STEP || (t && t->stepbuf)) && !sys_ustep_ok(u)) return 0 - 1;
    // a chain left over from a call that did not come back for the rest
    // (killed, or a signal's handler in between): not this one's
    if (t && (t->stepdone || t->stepbuf) && t->stepnext != args[1]) sys_steps_end(t);
    if (wr && t && sched_in_trap() && (f = fd_get(t, args[0])) && f->vn->type == VN_PIPE) return sys_pipesteps(t, f, args, u);
    if (!wr && t && (n > SYS_STEP || t->stepbuf) && sched_in_trap() && (f = fd_get(t, args[0])) && vfs_aread_ok(f) && blk_async())
        return sys_rsteps(t, f, args, u);
    if (n > SYS_STEP && t && sched_in_trap() && (f = fd_get(t, args[0])) && (wr ? vfs_on_disk(f) : vfs_from_device(f))) {
        if (wr) {
            if (blk_aheld((int)t, 0, &fail) >= 8) {
                // the disk has eight of this one's still (which c4pc's queue
                // merges, plan-fastdisk D5): a ms, and again
                if (fail) t->stepfail = 1;
                sys_nap(1);
                return sys_again(t, args, u);
            }
            if (fail) t->stepfail = 1;
            ext2_awrite = 1;
            vfs_nocommit = 1;
            r = vfs_write(f, (char *)args[1], SYS_STEP);
            vfs_nocommit = 0;
            ext2_awrite = 0;
        } else r = vfs_read(f, (char *)args[1], SYS_STEP);
        if (r == SYS_STEP) {
            t->stepdone = t->stepdone + r;
            args[1] = args[1] + r;
            args[2] = n - r;
            return sys_again(t, args, u);
        }
        if (wr) {
            vfs_commit_file(f);
            blk_aheld((int)t, 1, &fail);
            if (fail) t->stepfail = 1;
        }
        d = t->stepdone;
        fail = t->stepfail;
        t->stepdone = 0;
        t->stepfail = 0;
        if (fail) return 0 - 1;                 // the disk refused some of it
        if (r < 0) return d ? d : (r == 0 - 27 ? r : 0 - 1);    // EFBIG (ext2: past the longest file) said so
        return d + r;
    }
    // served whole: the rest of the buffer checked too (sys_argsin checked a step's)
    if (n > SYS_STEP && !uaccess(args[1] + SYS_STEP, n - SYS_STEP, !wr)) r = 0 - 14;
    else r = wr ? sys_write(args[0], (char *)args[1], n) : sys_read(args[0], (char *)args[1], n);
    if (t && t->stepdone) {
        // a chain's last: its commands waited for
        if (wr) {
            blk_aheld((int)t, 1, &fail);
            if (fail) t->stepfail = 1;
        }
        d = t->stepdone;
        fail = t->stepfail;
        t->stepdone = 0;
        t->stepfail = 0;
        if (fail) return 0 - 1;
        r = r < 0 ? d : d + r;
    }
    return r;
}

static int sys_same(char *a, char *b) {
    while (*a && *a == *b) { ++a; ++b; }
    return *a == *b;
}

// PATH from the caller's working directory, in the kernel's heap (a
// task's image, sys_exe), or 0 with no memory
char *sys_abspath(char *path) {
    char cwd[PATH_MAX];
    char *s;
    int n, k, i;
    if (path[0] == '.' && path[1] == '/') path = path + 2;
    n = 0;
    while (path[n]) ++n;
    k = 0;
    if (path[0] != '/') {
        k = sys_getcwd(cwd, PATH_MAX);
        if (k <= 1) k = 0;          // "/" itself: the path's own / follows
    }
    if (!(s = (char *)malloc(k + n + 2))) return 0;
    i = 0;
    while (i < k) { s[i] = cwd[i]; ++i; }
    if (path[0] != '/') { s[i] = '/'; ++i; }
    k = 0;
    while (k < n) { s[i] = path[k]; ++i; ++k; }
    s[i] = 0;
    return s;
}

// /proc/self/exe and /proc/N/exe: the path of the image the task runs,
// which open, execve, spawn and readlink use in their place. A vfork
// child that has not exec'd, and a thread, run their parent's image, so
// it is the parent's (Busybox's NOMMU re_exec, a vfork child's execv of
// /proc/self/exe). 0 for any other path.
char *sys_exe(char *path) {
    char *p;
    struct task *t;
    int id;
    p = "/proc/";
    while (*p && *p == *path) { ++p; ++path; }
    if (*p) return 0;
    if (sys_same(path, "self/exe")) t = sched_current();
    else {
        if (*path < '0' || *path > '9') return 0;
        id = 0;
        while (*path >= '0' && *path <= '9') { id = id * 10 + *path - '0'; ++path; }
        if (!sys_same(path, "/exe") || !(t = task_get(id))) return 0;
    }
    while (t && !t->exe && t->vfparent) t = t->vfparent;
    return t ? (char *)t->exe : 0;
}

// readlink: a symbolic link's target (vfs_readlink), else sys_exe's paths,
// which read as links. The bytes put, no 0 after; or -errno
static int sys_readlink(char *path, char *buf, int len) {
    char *e;
    int n, id;
    if (!(e = sys_exe(path))) return vfs_readlink(path, buf, len);
    // another user's program is his to know (U3: EACCES)
    if (path[6] >= '0' && path[6] <= '9') {
        n = 6; id = 0;
        while (path[n] >= '0' && path[n] <= '9') { id = id * 10 + path[n] - '0'; ++n; }
        if (!vfs_procok(task_get(id))) return -13;
    }
    n = 0;
    while (e[n] && n < len) { buf[n] = e[n]; ++n; }
    return n;
}

// RAM files first, host files second -- the same precedence C4KE's
// loader uses, and the reason a program can be handed a "file" that
// only ever existed in memory.
//
// /dev/stdin and /dev/tty are how a C4KE program reads its keyboard
// without stopping the machine: c4sh, raycast and type open one
// non-blocking and poll it. The host's answer is the machine's console,
// which is right for a task whose stdin is the console. A task whose
// stdin is a pipe -- anything run in a Terminal, c4m booting C4KE
// there among them -- means that pipe: nobody types at the console for
// it, and C4KE's shell would wait for ever. So for such a task /dev/stdin
// names its own stdin, opened again read-only with the caller's O_NONBLOCK.
//
// /dev/tty is the controlling terminal: a pty's (console.c), or the
// console for a task on it (one of its fds 0, 1 and 2 the console, which
// has no sessions: it is the terminal of whatever runs there). With
// neither it is no terminal at all, ENXIO, as Linux says -- never stdin,
// which anyone may feed through a pipe (doas reads its password from
// /dev/tty alone; plan-nonroot.md). C4KE's programs then take /dev/stdin.
static int sys_devfd(char *path);
static int sys_fdreopen(struct task *t, int n, int flags);
static int sys_hostopen(struct task *t, char *path, int flags);
int sys_open(char *path, int flags) { return sys_open2(path, flags, 0 - 1); }
// T on the console: one of its fds 0, 1 and 2 is (/dev/tty, above)
static int sys_onconsole(struct task *t) {
    struct file *in;
    int k;
    k = 0;
    while (k < 3) {
        if ((in = fd_get(t, k)) && in->vn->type == VN_CONSOLE) return 1;
        ++k;
    }
    return 0;
}

// "/dev/fd/N": N, else -1 (F5)
static int sys_devfd(char *path) {
    char *p;
    int n;
    p = "/dev/fd/";
    while (*p && *p == *path) { ++p; ++path; }
    if (*p || *path < '0' || *path > '9') return 0 - 1;
    n = 0;
    while (*path >= '0' && *path <= '9' && n < FD_MAX) { n = n * 10 + *path - '0'; ++path; }
    return *path ? 0 - 1 : n;
}
// the task's fd N opened again, as Linux's /dev/fd/N is: a new description
// of what N is open on (its file at its start, or the same pipe, terminal or
// socket), the access FLAGS ask for. -1 if N is not open (EBADF); -13 where
// that is more than it may have (EACCES): of a file, what its mode gives the
// caller now, whatever N was opened for; of a pipe, a terminal, a socket,
// the console or a host file, no more than N has, and of a FIFO or a
// terminal, which have modes as well, what that gives too.
static int sys_fdreopen(struct task *t, int n, int flags) {
    struct file *in;
    struct vnode *vn;
    int r;
    if (!t || !(in = fd_get(t, n))) return -1;
    vn = in->vn;
    if (vn->type == VN_PIPE || vn->type == VN_PTM || vn->type == VN_PTS || vn->type == VN_SOCK ||
        vn->type == VN_CONSOLE || vn->type == VN_HOSTFILE) {
        if ((flags & 3) != C4IX_O_WRONLY && !vfs_fmay(in, 0)) return 0 - 13;
        if ((flags & 3) != C4IX_O_RDONLY && !vfs_fmay(in, 1)) return 0 - 13;
        // the FIFO the pipe is of, if it is one's
        // (its own controlling terminal is as /dev/tty is, everybody's:
        // after su it is still the other user's by its mode)
        vn = vn->type == VN_PIPE ? vn->target : vn->type == VN_PTS && vn != tty_cttyvn(t) ? vn : 0;
    }
    if (vn && (r = vfs_open_ok(vn, flags & 3)) < 0) return r;
    return fd_open_vnode(t, in->vn, flags & (3 | C4IX_O_NONBLOCK | C4IX_O_APPEND));
}
// PATH on the host, where the VFS has nothing of that name: a host file's fd
// Host drives but the boot disk, "1:NAME" or "B:NAME", are root's to open
// (U3): drive 1 has what persist saved, /etc/shadow in it, and the others a
// PC's discs and shared folders, which mount gives to everyone or does not.
// What each is, N:.c4pc-drive, anyone may ask.
static int sys_drivename(char *path) {
    int n;
    char *e;
    if (!path[0] || path[1] != ':' || path[0] == '0' || path[0] == 'a' || path[0] == 'A') return 0;
    n = 2; e = ".c4pc-drive";
    while (*e && path[n] == *e) { ++n; ++e; }
    return *e || path[n];
}
static int sys_hostopen(struct task *t, char *path, int flags) {
    struct vnode *vn;
    int h, fd;
    if (vfs_troot() != vfs_root()) return -1;
    if (!task_isroot(t) && sys_drivename(path)) return -13;
    if ((h = open(path, (flags & 3) | (flags & C4IX_O_NONBLOCK))) < 0) return -1;
    if (!(vn = vn_hostfile(h))) { close(h); return -1; }
    if ((fd = fd_open_vnode(t, vn, flags)) < 0) { close(h); return -1; }
    return fd;
}
// ... with MODE (F3: SYS_OPEN's args[2], the umask off already) for a file
// O_CREAT makes, or -1 for the mode as it was before modes were kept
int sys_open2(char *path, int flags, int mode) {
    struct vnode *vn;
    struct task *t;
    struct file *in;
    char *e;
    int h, fd;

    t = sched_current();
    if ((e = sys_exe(path))) path = e;
    // /dev/fd/N, and /dev/stdout and /dev/stderr (below, VN_FDREF): the
    // task's fd N opened again, on the same file, terminal or pipe (F5)
    if ((h = sys_devfd(path)) >= 0) return sys_fdreopen(t, h, flags);
    // a task with a controlling terminal (a pty's, console.c): /dev/tty is it
    if (sys_same(path, "/dev/tty") && (vn = tty_cttyvn(t))) return tty_openslave(t, vn, flags | C4IX_O_NOCTTY);
    // ... none, and not on the console: no terminal (ENXIO), never stdin
    if (sys_same(path, "/dev/tty") && !sys_onconsole(t)) return 0 - 6;
    if (sys_same(path, "/dev/stdin") && (in = fd_get(t, FD_STDIN)) && in->vn->type != VN_CONSOLE)
        return sys_fdreopen(t, FD_STDIN, C4IX_O_RDONLY | (flags & C4IX_O_NONBLOCK));
    // O_CREAT with O_EXCL: only a file made now. One trap, so nothing can
    // make it between the look and the create.
    if ((flags & C4IX_O_EXCL) && (flags & C4IX_O_CREAT)) {
        if (vfs_lookup2(path)) return -1;        // a symbolic link there too, whatever it names
        if ((h = open(path, 0)) >= 0) { close(h); return -1; }
    }
    // /dev/stdin on the console: the host's, as it was (C4KE's programs read
    // their keys there without waiting), not the console's fd again
    if (sys_same(path, "/dev/stdin")) return sys_hostopen(t, path, flags);
    // O_NOFOLLOW: a symbolic link as the LAST path component is refused with
    // ELOOP (40), as Linux does -- intermediate links are still followed.
    // vfs_lookup2 resolves the path without following a final link, so a
    // trailing link (even a dangling one) comes back as a VN_SYMLINK; this
    // look and the open below are one trap with no blocking call between, so
    // nothing can swap the entry in the meantime (the guarantee O_EXCL above
    // relies on). This closes the lstat-then-open race a caller would run.
    if ((flags & C4IX_O_NOFOLLOW) && (vn = vfs_lookup2(path)) && vn->type == VN_SYMLINK) return 0 - 40;
    if ((vn = vfs_lookup(path))) {
        if (vn->type == VN_FDREF) return sys_fdreopen(t, vn->host, flags);
        // the task may read or write it (U2): EACCES
        if ((h = vfs_open_ok(vn, flags)) < 0) return h;
        if (vn->type == VN_FIFO) return vfs_fifo_open(t, vn, flags);       // F6
        if (vn->type == VN_PROC && (flags & 3)) return -1;   // /proc/uptime is read-only
        if (vn->type == VN_PTMX) return tty_openpt(t, flags);
        if (vn->type == VN_PTS) return tty_openslave(t, vn, flags);
        if ((flags & C4IX_O_TRUNC) && vn->type == VN_RAMFILE) vfs_truncate(vn, 0);   // the host bytes are not wanted
        return fd_open_vnode(t, vn, flags);
    }
    if (flags & C4IX_O_CREAT) {
        // not made: -13 where the directory may not be written or searched (U2)
        if (!(vn = mode >= 0 ? vfs_ramfile_mode(path, mode) : vfs_ramfile(path))) return vfs_walkerr() == 13 ? -13 : -1;
        return fd_open_vnode(t, vn, flags);
    }
    // a walk that went wrong in the VFS (a loop of symbolic links, a file
    // where a directory should be, one that may not be searched) is not a
    // host file's name
    if ((h = vfs_lookup_err(path)) != 2) return h == 13 ? -13 : -1;   // ENOENT
    // the host's files are root's, 0644 (U2): nobody else writes them. A
    // name that is not a host file either is ENOENT, as Linux's open says
    // (PostgreSQL's WAL setup opens a segment for writing to learn whether
    // it is there yet, and takes only ENOENT for no). A drive's names ("1:",
    // "b:") are root's alone: EACCES whether the file is there or not, as
    // before, and not looked for (privtest)
    if (!task_isroot(t) && ((flags & 3) != C4IX_O_RDONLY || sys_drivename(path))) {
        if (!sys_drivename(path)) {
            if ((h = open(path, 0)) < 0) return -1;
            close(h);
        }
        return -13;
    }
    // Mask to the flags the host may see, but O_NONBLOCK must survive:
    // dropping it silently turns a caller's non-blocking descriptor
    // into a blocking one, and vfs_read on a VN_HOSTFILE goes straight
    // to the host read(), which halts every task in the system rather
    // than parking one. vfs_readable already answers 1 unconditionally
    // for host files, so nothing parks on this path either way, and a
    // -1/EAGAIN return is what a non-blocking reader already expects.
    // a task in a jail (chroot) has the VFS beneath its root, no host file
    if (vfs_troot() != vfs_root()) return -1;
    if ((h = open(path, (flags & 3) | (flags & C4IX_O_NONBLOCK))) < 0) return -1;
    if (!(vn = vn_hostfile(h))) { close(h); return -1; }
    if ((fd = fd_open_vnode(t, vn, flags)) < 0) { close(h); return -1; }
    return fd;
}

int sys_close(int fd) {
    return fd_close(sched_current(), fd);
}

int sys_dup(int fd) {
    struct task *t;
    int n;
    t = sched_current();
    if (!fd_get(t, fd)) return -1;
    n = 0;
    while (n < FD_MAX) {
        if (!fd_get(t, n)) return fd_dup2(t, fd, n);
        ++n;
    }
    return -1;
}

int sys_dup2(int oldfd, int newfd) {
    return fd_dup2(sched_current(), oldfd, newfd);
}

// SYS_FDGIVE: give task PID -- one T started, or one its tasks did, as
// for SYS_MAPFROM -- T's descriptor FD as its descriptor TO, as dup2 would
// there: what TO was is closed. The desktop's Terminal gives a program
// that ran in the background from it the pipes of a window of its own
// (term.c, term_adopt; window.c, win_open). Every syscall holds the
// kernel lock, so the table is not in use; a task parked reading what TO
// was is woken, and its read, which starts again, takes what TO is now.
// TO, or -1.
static int sys_fdgive(struct task *t, int pid, int fd, int to) {
    struct task *c, *p;
    int n;
    if (!t || !(c = task_get(pid)) || c == t || c->state == TS_ZOMBIE || c->privs != PRIV_USER) return -1;
    p = c; n = 0;
    while (p && p != t && n < 64) { p = p->parent ? task_get(p->parent) : 0; ++n; }
    if (p != t || !task_mayinto(t, c)) return -1;         // (U3: not into a setuid program)
    if (fd_give(t, fd, c, to) < 0) return -1;
    if (c->state == TS_BLOCKED) { task_state(c, TS_READY); sched_wake = 1; }
    return to;
}

int sys_pipe(int *fds) { return sys_pipe2(fds, 0); }
// ... with FLAGS (F4: pipe2): C4IX_O_NONBLOCK on both ends, C4IX_O_CLOEXEC
int sys_pipe2(int *fds, int flags) {
    struct vnode *vn;
    struct task *t;
    int r, w, nb;

    t = sched_current();
    nb = flags & C4IX_O_NONBLOCK;
    if (!(vn = vfs_pipe())) return -1;
    if ((r = fd_open_vnode(t, vn, C4IX_O_RDONLY | nb)) < 0) return -1;
    if ((w = fd_open_vnode(t, vn, C4IX_O_WRONLY | nb)) < 0) { fd_close(t, r); return -1; }
    if (flags & C4IX_O_CLOEXEC) { FDT(t)->fdcloexec[r] = 1; FDT(t)->fdcloexec[w] = 1; }
    fds[0] = r;
    fds[1] = w;
    return 0;
}

// Snapshot of the index'th task, for a userland `ps`. Walking the
// list from userland is not an option -- that is kernel memory --
// so the kernel copies out a fixed-shape record instead.
int sys_taskinfo(int index, int *out) {
    struct task *t;
    char *dst;
    int i;
    long long c;

    t = task_first();
    i = 0;
    while (t && i < index) { t = t->next; ++i; }
    if (!t) return 0;

    out[0] = t->id;
    out[1] = t->parent;
    out[2] = t->state;
    out[3] = t->privs;
    out[4] = t->nsyscalls;
    out[5] = t->ntraps;
    // Cycles, in the two words this record has always had: billions,
    // and the rest. (The caller's own run up to this syscall is in it:
    // the trap charged that on the way in.)
    c = task_cycles(t);
    out[7] = (int)(c / 1000000000);
    out[6] = (int)(c - (long long)out[7] * 1000000000);
    dst = (char *)(out + 8);
    i = 0;
    while (i < TASK_NAME_MAX) { dst[i] = t->name[i]; ++i; }
    out[TI_CPU] = task_cpu(t);
    out[TI_NCPU] = smp_ncpu > 1 ? smp_ncpu : 1;
    out[TI_UID] = CRED(t)->ruid;
    out[TI_EUID] = CRED(t)->euid;
    out[TI_BITS] = t->w32 ? 32 : sizeof(int) * 8;
    return 1;
}

int sys_chdir(char *path) { return vfs_chdir(path); }

int sys_mkdir(char *path) {
    if (!vfs_mkdir(path)) return vfs_walkerr() == 13 ? -13 : -1;
    return 0;
}
// ... with MODE (F3: SYS_MKDIR's args[1], with C4IX_MODE_GIVEN), the umask off
static int sys_mkdir2(char *path, int mode) {
    if (!(mode & C4IX_MODE_GIVEN)) return sys_mkdir(path);
    if (!vfs_mkdir_mode(path, mode & 4095 & ~task_umask(sched_current()))) return vfs_walkerr() == 13 ? -13 : -1;
    return 0;
}

// Build the absolute path of the working directory by walking
// parents to the root and then emitting the components in reverse.
int sys_getcwd(char *buf, int len) {
    struct vnode *chain[16];
    struct vnode *vn;
    int n, i, j, k;

    if (len <= 0) return -1;
    vn = vfs_cwd();
    n = 0;
    // from the task's "/" (chroot): a cwd above it counts from the system's
    while (vn != vfs_root() && vn != vfs_troot() && n < 16) { chain[n] = vn; ++n; vn = vn->parent; }
    if (!n) {
        if (len < 2) return -1;
        buf[0] = '/'; buf[1] = 0;
        return 1;
    }
    k = 0;
    i = n;
    while (i) {
        --i;
        if (k < len - 1) { buf[k] = '/'; ++k; }
        j = 0;
        while (chain[i]->name[j]) {
            if (k < len - 1) { buf[k] = chain[i]->name[j]; ++k; }
            ++j;
        }
    }
    buf[k] = 0;
    return k;
}

// One directory entry per call: returns 1 for a directory, 0 for a
// file, -1 past the end -- so userland never sees a kernel pointer.
// INDEX with RD_KINDS set: 2 for a symbolic link too (libc's opendir, for
// d_type); without, a link is a 0, as programs from before links expect.
enum { RD_KINDS = 0x40000000 };
int sys_readdir(char *path, int index, char *name) {
    struct vnode *dir;
    int isdir, kinds;
    kinds = index & RD_KINDS;
    index = index & ~RD_KINDS;
    if (!(dir = vfs_lookup(path))) return vfs_walkerr() == 13 ? -13 : -1;
    // its names are the task's to read (U2): r on the directory
    if (vfs_isdir(dir) && !vfs_may(dir, ACC_R)) return -13;
    if (!vfs_direntry(dir, index, name, &isdir, VN_OLDNAME)) return -1;
    if (isdir == 2 && !kinds) isdir = 0;
    return isdir;
}
// PATH's entries from INDEX, many and whole, packed into BUF (LEN bytes):
// SYS_READDIR2 (c4ix.h; plan-longnames M2)
int sys_readdir2(char *path, int index, char *buf, int len) {
    struct vnode *dir;
    int e;
    if (index < 0 || len <= 0) return -22;                   // EINVAL
    if (!(dir = vfs_lookup(path))) { e = vfs_walkerr(); return 0 - (e ? e : 2); }
    if (!vfs_isdir(dir)) return -20;                          // ENOTDIR
    if (!vfs_may(dir, ACC_R)) return -13;
    return vfs_direntries(dir, index, buf, len);
}

// ---- execve and waitpid ----

// Replace the calling task's program: PATH's image, with ARGV and ENVP
// copied into the kernel, a fresh stack, the same id, descriptors and
// directory (less the close-on-exec ones), and the default signal
// handling. The trap then returns into the new image's task_shim, not
// to the caller (sched_reload). A vfork child that execs gives its
// parent its memory back. -1, with nothing changed, if the image will
// not load.
//
// Everything the call names is the old image's memory, or the vfork
// parent's, so it is all copied, and the task renamed, before any of
// that is freed. The old stack is the one this handler runs on, so it
// goes at the next trap.
// execve in a program with threads (docs/c4ix-threads.md): every thread
// of leader L but KEEP ended, and released once off its CPU -- its stack
// is in L's space, which the new image may replace. 1 when none is left,
// 0 while one is still on a CPU.
static int sys_threads_end(struct task *l, struct task *keep) {
    struct task *w;
    int busy, again;
    busy = 0;
    again = 1;
    while (again) {
        again = 0;
        w = task_head;
        while (w && !again) {
            if (w != keep && (w->tflags & TF_THREAD) && w->vfparent == l) {
                if (w->state != TS_ZOMBIE) {
                    w->thread_alone = 1;          // ended alone: not taking the program with it
                    task_zombify(w, 0);
                    again = 1;
                } else if (!task_busy(w)) {
                    task_release(w);
                    again = 1;
                } else busy = 1;
            }
            if (!again) w = w->next;
        }
    }
    return !busy;
}

// Thread T, execve'ing, takes its program over from leader L (Linux's
// way): L's id, parent, descriptors and cwd become T's, T leaves the
// group (the new image is in a space of its own, mmu_adopt), and L ends
// with no parent, its memory kept until T's old stack in it is freed
// (stale_leader, at this CPU's next trap).
static void sys_exec_takeover(struct task *t, struct task *l) {
    int id, k;
    id = t->id; t->id = l->id; l->id = id;
    t->parent = l->parent;
    t->sid = l->sid;
    t->pgid = l->pgid;
    l->parent = 0 - 1;
    k = 0;
    while (k < FD_MAX) {
        t->fds[k] = l->fds[k]; l->fds[k] = 0;
        t->fdcloexec[k] = l->fdcloexec[k]; l->fdcloexec[k] = 0;
        ++k;
    }
    t->fdtop = l->fdtop; l->fdtop = 0;
    t->cwd = l->cwd;
    t->root = l->root;
    TF_CLR(t, TF_THREAD);
    t->vfparent = 0;
    t->img_libs = 0; t->img_nlibs = 0;
    t->thread_alone = 0;
    sched_stale_leader = l;              // its nthreads still counts T, for the old stack
    task_zombify(l, 0);
}

// SYS_ENVIRON's set: ENVP's strings, copied as execve copies them, T's
// environment from now on (what its spawns are given); the old copy freed
static int sys_setenv(struct task *t, char **envp) {
    int ev, ed;
    if (task_strvec(envp, -1, &ev, &ed) < 0) return -1;
    mmu_adopt_env(t, &ev, &ed);
    // a vfork child's is its parent's, borrowed (task_vchild): kept
    if (!((t->tflags & TF_VFCHILD) && t->vfparent && t->env_vec == ((struct task *)t->vfparent)->env_vec)) {
        task_env32_drop(t);
        if (t->env_vec) utfree(t, t->env_vec);
        if (t->env_data) utfree(t, t->env_data);
    }
    t->env_vec = ev; t->env_data = ed;
    return 0;
}

// SYS_TASKARGS: task ID's command line (task_set_cmdline), or its name if
// it has none, into BUF, at most LEN bytes with the 0; its length, -1 if no
// task has ID
static int sys_taskargs(int id, char *buf, int len) {
    struct task *t;
    char *s;
    int n;
    if (!(t = task_get(id)) || len <= 0) return 0 - 1;
    s = t->cmdline ? (char *)t->cmdline : t->name;
    n = 0;
    while (s[n] && n < len - 1) { buf[n] = s[n]; ++n; }
    buf[n] = 0;
    return n;
}

// T's name: the last part of PATH, as much as there is room for
static void sys_task_name(struct task *t, char *path) {
    char *name;
    int i;
    name = path;
    i = 0;
    while (path[i]) { if (path[i] == '/') name = path + i + 1; ++i; }
    i = 0;
    while (name[i] && i < TASK_NAME_MAX - 1) { t->name[i] = name[i]; ++i; }
    t->name[i] = 0;
}

// sys_execve's, once PATH is the program to load (a #! script's
// interpreter, loader_shebang): the task L's program T takes over is
// PATH's, named for NAMED (the script, as Linux names it)
static int sys_execimg(struct task *t, struct task *l, char *path, char *named, char **argv, char **envp);

static int sys_execve(char *path, char **argv, char **envp) {
    struct task *t;
    char *name, *script, *sb;
    int argc, r;
    struct task *l;

    t = sched_current();
    if (!t || !sched_in_trap() || t->privs != PRIV_USER) return -1;
    if ((name = sys_exe(path))) path = name;
    // a program with threads: the others end first, and are off their CPUs
    // before the image they run goes (a millisecond's sleep at a time,
    // the call run again)
    l = (t->tflags & TF_THREAD) ? (struct task *)t->vfparent : t;
    if (l->nthreads && !sys_threads_end(l, t)) {
        t->ev_wait = 0;
        t->ck_wake = __time() + 1;
        task_state(t, TS_SLEEPING);
        sys_restart = 1;
        return 0;
    }
    // a #! script: its interpreter loads, given the script's path
    // (loader.c); ENOENT, ENOEXEC, ELOOP ... as Linux's execve says them
    script = path;
    argc = 0;
    while (argv && argv[argc]) ++argc;
    if ((r = loader_shebang(&path, &argc, &argv, &sb)) < 0) return r;
    r = sys_execimg(t, l, path, script, argv, envp);
    if (sb) free(sb);
    return r;
}

static int sys_execimg(struct task *t, struct task *l, char *path, char *named, char **argv, char **envp) {
    struct c4r_image img;
    char *name;
    int argc, av, ad, ev, ed, ostack, ok, uva, xm, xu, xg, vs, ol;

    // the new image in a new space (X5), made before it is the task's: the
    // old one goes whole once it is (mmu_space_take)
    vs = mmu_space_new();
    ol = vs ? mmu_load_into(vs) : 0;
    uva = loader_uva;              // (loader.c: a load may be inside another)
    loader_uva = mmu_on;
    ok = c4r_load(path, &img);
    loader_uva = uva;
    // not the caller's to run (U2): EACCES
    if (!ok) {
        if (vs) { mmu_load_into(ol); mmu_space_take(0, vs); }
        return loader_err == SPAWN_ACCES ? -13 : -1;
    }
    xm = loader_xmode; xu = loader_xuid; xg = loader_xgid;
    if ((argc = task_strvec(argv, -1, &av, &ad)) < 0) {
        c4r_unload(&img);
        if (vs) { mmu_load_into(ol); mmu_space_take(0, vs); }
        return -1;
    }
    task_set_cmdline(t, argc, argv);
    if (task_strvec(envp, -1, &ev, &ed) < 0) {
        if (av) { ufree(av); ufree(ad); }
        c4r_unload(&img);
        if (vs) { mmu_load_into(ol); mmu_space_take(0, vs); }
        return -1;
    }
    // a thread's: the image loads, so the program is its now
    if (t != l) sys_exec_takeover(t, l);
    // The stack the task asked for its spawns, when it asked (setrlimit's
    // RLIMIT_STACK, which a fork's child has of its parent: a shell's
    // `ulimit -s` before a program it forks and execs, K9), as Linux's exec
    // takes RLIMIT_STACK; else a vfork child's is the default, and any other
    // task keeps the size it has
    ostack = t->stack;
    if (t->spawn_stack) sched_next_stack_words = t->spawn_stack / sizeof(int);
    else if (t->vfparent) sched_next_stack_words = 0;
    else sched_next_stack_words = t->stack_words;
    ok = sched_forge(t, img.entry, argc, av);
    sched_next_stack_words = 0;
    if (vs) mmu_load_into(ol);
    if (!ok) {
        if (av) { ufree(av); ufree(ad); }
        if (ev) { ufree(ev); ufree(ed); }
        c4r_unload(&img);
        if (vs) mmu_space_take(0, vs);
        return -1;
    }
    sys_task_name(t, named);
    // its image now, for /proc/self/exe (copied before the old goes: PATH
    // may be it)
    if ((name = sys_abspath(path))) {
        if (t->exe) free((char *)t->exe);
        t->exe = (int)name;
    }

    // setuid and setgid (U2): the ids the program's file gives
    task_execids(t, xm, xu, xg);
    mmu_iopm(t);
    task_drop_image(t);
    ck_exec_reset(t);
    if (t->argv_vec) utfree(t, t->argv_vec);
    if (t->argv_data) utfree(t, t->argv_data);
    task_env32_drop(t);
        if (t->env_vec) utfree(t, t->env_vec);
    if (t->env_data) utfree(t, t->env_data);
    t->argv_vec = av; t->argv_data = ad;
    t->env_vec = ev; t->env_data = ed;
    fd_close_on_exec(t);
    t->entry = img.entry;
    t->img_code = img.code;
    t->img_data = img.data;
    t->img_cons = img.cons;
    t->img_ncons = img.ncons;
    t->img_des = img.des;
    t->img_ndes = img.ndes;
    t->img_libs = img.libs;
    t->img_nlibs = img.nlibs;
    t->img_bytes = img.bytes;
    // (in a new space, the old stack goes with the old space's last: mmu_retired)
    if (ostack && !vs) { sched_stale_stack = ostack; sched_stale_owner = t->id; }
    // the new image, stack and arguments are its own, and it starts in
    // a page of its own (mmu.c)
    // the new image's word, which may not be the old one's (plan-compat32)
    t->w32 = img.w32;
    mmu_wmode(t);
    mmu_space_take(t, vs);
    mmu_adopt(t);
    // no memory for the page it starts in: the old image is gone, so it ends
    if (!mmu_user_entry(t) || (t->w32 && !mmu_compat_start(t))) {
        kprintf("c4ix: out of memory starting %s\n", t->name);
        task_exit(-1);
        return 0;
    }
    sched_reload = 1;
    sched_new_slice();
    c4ix_dbg_loaded(t);
    return 0;
}

// T waits for task ID: SYS_WAIT, and C4KE's CK_AWAIT_PID (c4ke.c), which
// were two copies of this until 2026-12-24 (the review of 2026-12-17: the
// cross-owner wait had to be closed in both). ID's exit code if it has
// ended -- also when the idle reaper swept it before anyone asked, its code
// outliving it -- and -1 if there is no such task, or it is not T's to wait
// for: another user's child, whose ending would be taken from its parent.
// Otherwise, in a trap, blocking is a state change, not a spin: T parks,
// and task_zombify completes the wait when ID dies, writing the exit code
// into the saved accumulator, which is the call's return value. Outside a
// trap it blocks here.
int sys_waittask(struct task *t, int id) {
    struct task *s;
    int code;
    if (!(s = task_get(id))) {
        if (task_ghost(id, &code)) return code;
        return -1;
    }
    if (t && !task_maywait(t, s)) return -1;
    if (!sched_in_trap()) return task_wait(s);
    if (s->state == TS_ZOMBIE) {
        code = s->exitcode;
        task_release(s);
        return code;
    }
    t->wait_for = s->id;
    t->wait_posix = 0;
    task_state(t, TS_WAITING);
    return 0;
}

// waitpid(PID, ST, OPTIONS): a child that has exited, PID or (-1) any,
// is reaped, and its id returned with ST[0] its exit code and ST[1] the
// signal that killed it (0 if none). With C4IX_WNOHANG, 0 while none
// has; -1 if the caller has no such child. Otherwise the caller parks
// until one exits, and runs the call again then (task_zombify wakes it
// without reaping, and sys_restart re-executes the syscall). There are
// no process groups, so 0 and below -1 mean any child.
static int sys_waitpid(int pid, int *st, int opts) {
    struct task *t, *c;
    int any, id, code, sig;

    if (!(t = sched_current())) return -1;
    t->posix = 1;
    if (pid < -1 || pid == 0) pid = -1;
    any = 0;
    c = task_head;
    while (c) {
        if (c->parent == t->id && c != t && !(c->tflags & TF_THREAD) && (pid == -1 || c->id == pid)) {
            if (c->state == TS_ZOMBIE) {
                if (st) { st[0] = c->exitcode; st[1] = c->killsig; }
                id = c->id;
                task_release(c);
                return id;
            }
            any = 1;
        }
        c = c->next;
    }
    // reaped by the idle sweep before this parent asked
    if ((id = task_ghost_child(t->id, pid, &code, &sig))) {
        if (st) { st[0] = code; st[1] = sig; }
        return id;
    }
    if (!any) return -1;
    if ((opts & C4IX_WNOHANG) || !sched_in_trap()) return 0;
    t->wait_for = pid;
    t->wait_posix = 1;
    task_state(t, TS_WAITING);
    sys_restart = 1;
    return 0;
}

// ---- the dispatcher ----
//
// args[0] is the first argument, args[1] the second, and so on.
// Both doors normalize into that shape before calling.
//
// ---- The display, taken and given back ------------------------------------
//
// libjs's display (libjs/guest/gui.h) serves one ring at a time: the
// program that writes ATTACH last has it, and nothing in the machine stops
// a second one doing so while the first still draws. So a program that
// wants the whole display asks here first (include/display.h), and the
// kernel keeps who has it -- the way Windows 3 to 98 let a DOS game have
// the whole screen, the desktop waiting until it was done.
//
// The holder may agree to give way (DISP_YIELDS): the desktop does. A
// program that asks then waits, asking again, while the holder is told
// (DISP_STATE answers 1) and woken; at its next turn it yields, and runs
// on without drawing. It has the display back when the new holder gives
// it up or dies (task_zombify), and DISP_STATE answers 0 again. A holder
// that has not given way after DISP_GRACE is passed over, so a stuck
// desktop cannot keep a game off the screen; one that did not agree to
// give way is never asked, and a second program is told no. One level
// deep: the desktop under a game, never a game under a game.
//
// Alt+Tab, where the display keeps screens (its CAPS' GUI_CAP_SCREENS:
// libjs/gui-device.js, c4pc's gui.c). Each program that has the whole
// display draws on a screen of its own: its rings, its canvas, its
// pictures and pointer, which the display puts away whole when another is
// shown and brings back as they were (GUI_SCREEN). The kernel picks the
// screens: the first holder's is the one shown, and a program the holder
// gives way to gets one nobody has. While a game has the display over the
// desktop, the display watches for Alt+Tab (GUI_SWITCH armed) and does not
// give it to the game; each ms (sched_tick, sys_display_tick) the kernel
// looks, and when it was pressed, parks the game: it is held (TF_PARKED,
// not run, as a DOS game Windows 3 put in the background was suspended),
// its screen put away, and the desktop has the display back as if the game
// had given it up. The desktop lists the parked (DISP_PARKED) beside its
// windows, and brings one back (DISP_RESUME), giving way to it as to a
// game that asks: the game's screen is shown again as it left it, and the
// game runs on from where it stopped, never having known. A parked game
// that dies, or is killed, has its screen forgotten (GUI_SCRDROP).
// DISP_NPARK at once; a fourth game's Alt+Tab does nothing. While a game
// is parked the sound card is muted (its master's bit 8): a game stopped
// mid-tune leaves the AdLib's notes held, a drone under the desktop (Doom
// measured so); resumed, it is unmuted, unless the desktop's volume
// control set the master meanwhile.
enum { DISP_GRACE = 1000, DISP_NPARK = 3, DISP_NSCR = 4 };
static int disp_holder, disp_hyields, disp_hscr;    // who has it; gives way?; its screen
static int disp_prev, disp_pyields, disp_pscr;      // who gave way to it
static int disp_want, disp_wyields, disp_want_at;   // who asks, and since when
static int disp_park[DISP_NPARK], disp_kyields[DISP_NPARK], disp_kscr[DISP_NPARK];   // parked,
static int disp_npark;                              // the last parked first
static int disp_shown;                              // the screen the display shows
static int disp_caps;                               // 1 it keeps screens, -1 not, 0 not yet asked
int disp_armed;                                     // GUI_SWITCH armed: sched_tick looks
static int disp_snd = 0 - 1;                        // the master before a park muted it, or -1
// The event ring each screen put away had, and whether its block has been
// freed since (sys_display_freed). With the MMU the display looks for
// itself, as it brings a screen back, that the ring is still its program's
// where it was (gui.c, gui-device.js); without it, it cannot, and a
// program that freed its ring while its screen was away -- the desktop
// under a game -- had events written into memory that was somebody
// else's. Such a ring is dropped as its screen is shown again.
static int disp_sring[DISP_NSCR];
static int disp_sgone[DISP_NSCR];

static int disp_screens() {
    if (!disp_caps) disp_caps = host_has(C4IX_I_GUI) && (*(int *)C4IX_GUI_CAPS & C4IX_GUI_CAP_SCREENS) ? 1 : 0 - 1;
    return disp_caps > 0;
}
// screen S on the display, and S forgotten (not the one shown)
static void disp_show(int s) {
    if (!disp_screens() || s == disp_shown || s < 0 || s >= DISP_NSCR) return;
    disp_sring[disp_shown] = *(int *)C4IX_GUI_RING;
    disp_sgone[disp_shown] = 0;
    *(int *)C4IX_GUI_SCREEN = s;
    disp_shown = s;
    if (disp_sgone[s]) *(int *)C4IX_GUI_RING = 0;
    disp_sring[s] = 0;
    disp_sgone[s] = 0;
}
static void disp_forget(int s) {
    if (disp_screens() && s != disp_shown) {
        *(int *)C4IX_GUI_SCRDROP = s;
        if (s >= 0 && s < DISP_NSCR) { disp_sring[s] = 0; disp_sgone[s] = 0; }
    }
}
// Without the MMU, a task's block at LO, below HI, was freed (task.c): a
// screen put away whose ring was in it has it dropped when shown again
void sys_display_freed(int lo, int hi) {
    int s;
    s = 0;
    while (s < DISP_NSCR) {
        if (s != disp_shown && disp_sring[s] && disp_sring[s] >= lo && disp_sring[s] < hi) disp_sgone[s] = 1;
        ++s;
    }
}
// The sound muted while a game is parked; back as it was when none is,
// unless something else set the master since
static void disp_quiet() {
    int v;
    if (!host_has(C4IX_I_SND)) return;
    if (disp_npark && disp_snd < 0 && disp_holder && !disp_prev) {
        disp_snd = *(int *)C4IX_SND_MASTER;
        *(int *)C4IX_SND_MASTER = disp_snd | C4IX_SND_MUTE;
    } else if (disp_snd >= 0 && !(disp_npark && !disp_prev)) {
        v = *(int *)C4IX_SND_MASTER;
        if (v == (disp_snd | C4IX_SND_MUTE)) *(int *)C4IX_SND_MASTER = disp_snd;
        disp_snd = 0 - 1;
    }
}

// Alt+Tab watched for while a game has the display over one who gave way
static void disp_arm() {
    int on;
    if (!disp_screens()) return;
    on = disp_holder && disp_prev ? 1 : 0;
    if (on != disp_armed) { disp_armed = on; *(int *)C4IX_GUI_SWITCH = on; }
    disp_quiet();
}
// a screen nobody has: not the holder's, nor who gave way's, nor a parked game's
static int disp_free_screen() {
    int s, k, used;
    s = 0;
    while (s < DISP_NSCR) {
        used = (disp_holder && s == disp_hscr) || (disp_prev && s == disp_pscr);
        k = 0;
        while (k < disp_npark) { if (disp_kscr[k] == s) used = 1; ++k; }
        if (!used) return s;
        ++s;
    }
    return 0;
}

// the K'th parked off the list
static void disp_unpark(int k) {
    --disp_npark;
    while (k < disp_npark) {
        disp_park[k] = disp_park[k + 1]; disp_kyields[k] = disp_kyields[k + 1]; disp_kscr[k] = disp_kscr[k + 1];
        ++k;
    }
}

// A holder asleep on the clock or its event ring looks now
static void disp_nudge(int id) {
    struct task *w;
    // (again on its queue: the clock's is in order of deadline)
    if ((w = task_get(id)) && w->state == TS_SLEEPING) { w->ck_wake = __time(); task_state(w, TS_SLEEPING); }
}

static void disp_pass() {
    int s;
    s = disp_free_screen();
    disp_prev = disp_holder; disp_pyields = disp_hyields; disp_pscr = disp_hscr;
    disp_holder = disp_want; disp_hyields = disp_wyields; disp_hscr = s;
    disp_want = 0;
    disp_show(s);
    disp_arm();
}

// A task gives the display up, or dies having it, waiting under a game
// for it, parked, or asking for it. The holder's screen is forgotten once
// another is shown; with nobody under it, a parked game has the display.
void sys_display_drop(int id) {
    struct task *t;
    int k, s;
    if (!id) return;
    if (disp_want == id) disp_want = 0;
    if (disp_prev == id) { disp_prev = 0; disp_forget(disp_pscr); }
    k = 0;
    while (k < disp_npark) { if (disp_park[k] == id) { disp_forget(disp_kscr[k]); disp_unpark(k); } else ++k; }
    if (disp_holder == id) {
        s = disp_hscr;
        if (disp_prev) { disp_holder = disp_prev; disp_hyields = disp_pyields; disp_hscr = disp_pscr; disp_prev = 0; }
        else {
            disp_holder = 0;
            if (disp_npark && (t = task_get(disp_park[0]))) {
                disp_holder = disp_park[0]; disp_hyields = disp_kyields[0]; disp_hscr = disp_kscr[0];
                disp_unpark(0);
                TF_CLR(t, TF_PARKED);
                sched_wake = 1;
            }
        }
        if (disp_holder) { disp_show(disp_hscr); disp_forget(s); disp_nudge(disp_holder); }
    }
    disp_arm();
}

// Each ms, while Alt+Tab is watched for (sched_tick): pressed, the game
// parked and the display the desktop's again
void sys_display_tick() {
    struct task *t;
    int k;
    if (!disp_armed || !*(int *)C4IX_GUI_SWITCH) return;
    *(int *)C4IX_GUI_SWITCH = 1;                    // taken: still watched for
    if (disp_npark == DISP_NPARK || !disp_prev || !(t = task_get(disp_holder))) return;
    k = disp_npark;
    while (k > 0) {
        disp_park[k] = disp_park[k - 1]; disp_kyields[k] = disp_kyields[k - 1]; disp_kscr[k] = disp_kscr[k - 1];
        --k;
    }
    ++disp_npark;
    disp_park[0] = disp_holder; disp_kyields[0] = disp_hyields; disp_kscr[0] = disp_hscr;
    TF_SET(t, TF_PARKED);
    disp_holder = disp_prev; disp_hyields = disp_pyields; disp_hscr = disp_pscr;
    disp_prev = 0;
    disp_show(disp_hscr);
    disp_arm();
    disp_nudge(disp_holder);
    sched_wake = 1;
}

// RESUME: the holder, who gives way, gives way to parked game ID: 1 if it did
static int disp_resume(int me, int id) {
    struct task *t;
    int k;
    if (!id || disp_holder != me || disp_prev || !disp_hyields) return 0;
    k = 0;
    while (k < disp_npark && disp_park[k] != id) ++k;
    if (k == disp_npark || !(t = task_get(id))) return 0;
    disp_prev = disp_holder; disp_pyields = disp_hyields; disp_pscr = disp_hscr;
    disp_holder = id; disp_hyields = disp_kyields[k]; disp_hscr = disp_kscr[k];
    disp_unpark(k);
    TF_CLR(t, TF_PARKED);
    sched_wake = 1;
    disp_show(disp_hscr);
    disp_arm();
    return 1;
}

// a live task: there, and not dead
static int disp_live(int id) {
    struct task *w;
    return id && (w = task_get(id)) && w->state != TS_ZOMBIE;
}
// the hand-over's state, on the kernel's log (WHO, WHAT: the occasion)
static void disp_say(char *who, int id, char *what) {
    klog("display: %s (task %d) %s: holder %d%s, gave way %d, asks %d, parked %d\n", who, id, what,
         disp_holder, disp_holder && !disp_live(disp_holder) ? " (gone)" : "", disp_prev, disp_want, disp_npark);
}

// TAKE: 1 it is the caller's, 0 ask again soon, -1 no. STATE: 0 the
// caller has it, 1 it has it and another asks, 2 it has not. YIELD: 1 it
// passed to the one asking. GIVE: it goes back to who gave way, if anyone.
// PARKED: the id of the FLAGS'th parked game (the last parked first), 0
// past the last. RESUME:
// 1 the display passed to parked game FLAGS.
static int sys_display(struct task *t, int op, int flags) {
    int me;
    if (!t) return -1;
    me = t->id;
    if (op == DISP_PIN) { sched_softpin(t); return 0; }
    if (op == DISP_TAKE) {
        // root's, and the seat's user's (U3)
        if (!task_isroot(t) && CRED(t)->ruid != seat_uid) return -1;
        sched_softpin(t);
        if (!disp_holder || disp_holder == me) {
            if (!disp_holder) disp_hscr = disp_shown;
            disp_holder = me; disp_hyields = flags & DISP_YIELDS;
            if (disp_want == me) disp_want = 0;
            return 1;
        }
        if (!disp_hyields || disp_prev) return -1;
        if (disp_want && disp_want != me) return -1;
        if (disp_want != me) { disp_want = me; disp_wyields = flags & DISP_YIELDS; disp_want_at = __time(); }
        if (__time() - disp_want_at >= DISP_GRACE) { disp_pass(); return 1; }
        disp_nudge(disp_holder);
        return 0;
    }
    if (op == DISP_STATE) {
        if (disp_holder != me) return 2;
        return disp_want ? 1 : 0;
    }
    if (op == DISP_YIELD) {
        if (disp_holder != me || !disp_want) return 0;
        disp_pass();
        return 1;
    }
    if (op == DISP_GIVE) { sys_display_drop(me); return 0; }
    if (op == DISP_PARKED) return flags >= 0 && flags < disp_npark ? disp_park[flags] : 0;
    if (op == DISP_RESUME) return disp_resume(me, flags);
    // INFO: the state, read from outside (vm info 0); NOTE and RECLAIM: the
    // desktop standing aside, on the log, and taking back a display its
    // holder left without giving it up (include/display.h)
    if (op == DISP_INFO) {
        if (flags == 0) return disp_holder;
        if (flags == 1) return disp_prev;
        if (flags == 2) return disp_want;
        if (flags == 3) return disp_npark;
        if (flags == 4) return disp_shown;
        if (flags == 5) return !disp_holder || disp_live(disp_holder);
        return -1;
    }
    if (op == DISP_NOTE) { disp_say(t->name, me, flags == 1 ? "stands aside" : flags == 0 ? "has the display back" : "notes"); return 0; }
    if (op == DISP_RECLAIM) {
        if (!task_isroot(t) && CRED(t)->ruid != seat_uid) return -1;
        if (disp_holder == me) return 1;
        if (disp_holder && disp_live(disp_holder)) return 0;
        disp_say(t->name, me, disp_holder ? "takes the display back from a task that is gone" : "takes the display back: nobody has it");
        if (disp_holder) sys_display_drop(disp_holder);
        if (disp_holder != me) {
            if (disp_prev == me) { disp_prev = 0; }
            if (disp_holder && !disp_live(disp_holder)) disp_holder = 0;
            if (!disp_holder) { disp_holder = me; disp_hyields = DISP_YIELDS; disp_hscr = disp_shown; }
        }
        disp_arm();
        disp_say(t->name, me, "after");
        return disp_holder == me;
    }
    return -1;
}

// A switch: c4lc compiles one to a jump table, a fixed cost, where a
// ladder of ifs cost six instructions a rung -- SYS_SLEEP, the desktop's
// most frequent call, was the twenty-fourth.
// Under the MMU, whatever a syscall is given to read or write must be
// the caller's (mmu.c, "checking what a task hands the kernel"): a bad
// pointer is -1, Linux's EFAULT, never a read or a write of someone else's
// memory by the kernel. (The kernel's own calls to sys_write and the rest
// pass its own buffers, so the checks are at the doors -- sys_argsin,
// sys_pmviolation and c4ke.c's ck_dispatch -- not in them.)
// A futex (SYS_FUTEX, docs/c4ix-threads.md): 1 ADDR VAL, wait while the
// word at ADDR is VAL -- 0 once woken, 1 if it already was not; 2 ADDR N,
// wake N of the tasks waiting on ADDR (N < 1: all) -- how many. ADDR is
// a user address, which names one word on the machine (one user window,
// docs/c4ix-mmu.md 13). The test and the wait are one, under the lock,
// so a wake between a thread's look and its wait is not lost: the word
// has changed, and the wait returns at once. 3 + MS * 16 ADDR VAL is 1 for
// at most MS milliseconds, asleep on the clock with EV_FUTEX in ev_wait,
// which tells it from any other sleep when a wake looks for it: 0 however it
// ended, and the caller looks at its word and its clock.
static int sys_futex(struct task *t, int op, int addr, int val) {
    struct task *w;
    int n;
    if (op == 1 || (op & 15) == 3) {
        // a 32-bit program's word is 4 bytes (plan-compat32)
        if ((t->w32 ? sys_rd4(addr) : *(int *)addr) != val || !sched_in_trap()) return 1;
        if (op != 1 && op >> 4 <= 0) return 0;
        t->fx_addr = addr;
        t->wait_for = FX_WAIT;
        t->wait_posix = 0;
        if (op == 1) { task_state(t, TS_WAITING); return 0; }
        t->ev_wait = EV_FUTEX;
        t->ck_wake = __time() + (op >> 4);
        task_state(t, TS_SLEEPING);
        return 0;
    }
    if (op != 2) return -1;
    n = 0;
    w = task_head;
    while (w && (val < 1 || n < val)) {
        if ((w->state == TS_WAITING || (w->state == TS_SLEEPING && w->ev_wait == EV_FUTEX))
            && w->wait_for == FX_WAIT && w->fx_addr == addr) {
            w->wait_for = 0;
            w->ev_wait = 0;
            w->sv_a = 0;
            task_state(w, TS_READY);
            sched_wake = 1;
            w->woke = 1;
            ++n;
        }
        w = w->next;
    }
    return n;
}

// ---- the machine's name (SYS_HOSTNAME) ----
//
// What sh's prompt and libc's gethostname say. At boot (init, once / is
// there): /etc/hostname's first word, or else the name the hypervisor
// gives this machine (vm create's; "control" for VM 0), or else c4ix.
// `hostname NAME` sets it while the machine runs; /etc/hostname keeps it.
// A console boot unpacks the root archive behind the shell, so persist
// asks for the file again once it has (op 2). Under a hypervisor, the
// name is told to it (its DHCP lease asks by it); and a name that was the
// hypervisor's is asked for again when the card changes (vm rename).
enum { HOSTNAME_MAX = 64 };
// c4pc's hypervisor and libjs's (docs/c4pc-hypervisor.md): the window at
// 0x560, whose MYNAME and SETHOST any machine may use, VM 0 or a guest
enum { C4IX_I_HV = 0x400000, C4IX_I_HVG = 0x800000,
       HV_A0 = 0x564, HV_A1 = 0x568, HV_CMD = 0x574, HV_MYNAME = 30, HV_SETHOST = 32 };
static char hostname_now[HOSTNAME_MAX + 1];
static char hostname_buf[256];
static char hostname_hvbuf[HOSTNAME_MAX + 1];
static int  hostname_set;          // by a task: /etc/hostname no longer wins
static int  hostname_from_hv;      // the name is the hypervisor's own for us

static void hostname_put(char *s, int n) {
    if (n > HOSTNAME_MAX) n = HOSTNAME_MAX;
    memcpy(hostname_now, s, n);
    hostname_now[n] = 0;
}
// a byte a name may have: a printed one, not a blank
static int hostname_char(int c) { return c > 32 && c < 127; }

// /etc/hostname's first word, lines starting # skipped: 1 if it had one
static int hostname_file() {
    struct vnode *vn;
    int n, i, k;

    n = 0;
    sched_lock();
    if ((vn = vfs_lookup("/etc/hostname")) && vn->type == VN_RAMFILE) n = vfs_pread(vn, hostname_buf, 0, 255);
    sched_unlock();
    i = 0;
    while (i < n && (!hostname_char(hostname_buf[i]) || hostname_buf[i] == '#')) {
        if (hostname_buf[i] == '#') while (i < n && hostname_buf[i] != 10) ++i;
        else ++i;
    }
    k = 0;
    while (i + k < n && hostname_char(hostname_buf[i + k])) ++k;
    if (!k) return 0;
    hostname_put(hostname_buf + i, k);
    return 1;
}

static int hostname_hosted() { return (__c4_info() & (C4IX_I_HV | C4IX_I_HVG)) != 0; }

// A hypervisor call of the kernel's, which can come while a task is halfway
// through one of its own (vm, Machines) on this CPU: A0 and A1 are put back,
// and the two commands used leave RES alone
static void hostname_hvcall(int cmd, char *buf, int len) {
    int a0, a1;
    a0 = *(int *)HV_A0;
    a1 = *(int *)HV_A1;
    *(int *)HV_A0 = (int)buf;
    *(int *)HV_A1 = len;
    *(int *)HV_CMD = cmd;
    *(int *)HV_A0 = a0;
    *(int *)HV_A1 = a1;
}

// this machine's name as the hypervisor has it: 1 if there is one (an
// older hypervisor writes nothing)
static int hostname_hv() {
    int n;
    if (!hostname_hosted()) return 0;
    memset(hostname_hvbuf, 0, HOSTNAME_MAX + 1);
    hostname_hvcall(HV_MYNAME, hostname_hvbuf, HOSTNAME_MAX + 1);
    n = 0;
    while (n < HOSTNAME_MAX && hostname_hvbuf[n]) ++n;
    if (!n) return 0;
    hostname_put(hostname_hvbuf, n);
    return 1;
}

// the hypervisor told what this machine calls itself
static void hostname_tell() {
    int n;
    if (!hostname_hosted()) return;
    n = 0;
    while (hostname_now[n]) ++n;
    if (n) hostname_hvcall(HV_SETHOST, hostname_now, n);
}

void hostname_boot() {
    hostname_from_hv = 0;
    if (!hostname_file()) {
        if (hostname_hv()) hostname_from_hv = 1;
        else hostname_put("c4ix", 4);
    }
    hostname_tell();
}

// the card changed (net.c), which vm rename does too: a name that is the
// hypervisor's is asked for again
void hostname_changed() {
    if (hostname_from_hv && hostname_hv()) hostname_tell();
}

static int sys_hostname(int op, char *buf, int len) {
    char *s;
    int n;

    if (op == 0) {
        s = hostname_now[0] ? hostname_now : "c4ix";   // --demo: never booted a name
        n = 0;
        while (s[n]) ++n;
        if (len <= n) return -1;
        memcpy(buf, s, n + 1);
        return n;
    }
    if (op == 1) {
        if (len < 1 || len > HOSTNAME_MAX) return -1;
        n = 0;
        while (n < len) { if (!hostname_char(buf[n])) return -1; ++n; }
        hostname_put(buf, len);
        hostname_set = 1;
        hostname_from_hv = 0;
        hostname_tell();
        return 0;
    }
    if (op != 2) return -1;
    if (!hostname_set && hostname_file()) { hostname_from_hv = 0; hostname_tell(); }
    return 0;
}

// ---- the date and random numbers (SYS_CLOCK, SYS_GETRANDOM, /dev/urandom) ----
//
// docs/c4ix-tls.md, TLS0: what TLS needs first, a certificate's dates
// checked against the real one and keys no one can guess.
//
// The date is the machine's world window's (libjs/world.js, c4pc's dev.c
// world_rd): the host's time, read once, when it is first asked for, and
// carried on from there by the machine's own clock (TIME), so that every
// clock here runs at one rate: a timeout (TIME's) measured with
// gettimeofday (the date's) is the time it took, in a run slower than the
// host's clock as in one that keeps up with it. There is no window under
// native c4m and older machines: no date there (SYS_CLOCK's realtime is
// -1, and libc's time() counts from the boot as before).
//
// Random numbers are the kernel's own generator's: ChaCha20's block
// function (RFC 8439), its key taken from the window's RANDOM at boot and
// replaced after every request by the next block's first words ("fast key
// erasure": what a request was made with cannot be had back), with the
// window's numbers and the cycle counter mixed into the key again every
// 64 requests. Without the window the key is the cycle counter's and the
// clock's, which anyone can guess: the kernel says so once in its log.
//
// Words here are 32 bits in a C4IX built for either word size: the sums
// are masked, and `unsigned` shifts right without the sign.
enum { C4IX_I_WORLD = 0x2000000, W_SECS = 0x5a0, W_MSECS = 0x5a4, W_RANDOM = 0x5a8, W_CAPS = 0x5ac,
       WC_CLOCK = 1, WC_RANDOM = 2, WC_STRONG = 4, RNG_REMIX = 64 };
static unsigned rng_key[8];
static unsigned rng_ctr;
static int rng_count;           // requests since the last mix
static int rng_ready;           // 0 never seeded, 1 weak, 2 from the window, 3 a strong source

static int world_caps() { return (__c4_info() & C4IX_I_WORLD) ? *(int *)W_CAPS : 0; }

// the machine's source of random numbers, as /proc/random says it (vfs.c):
// 2 a cryptographic one, 1 one that is not, 0 none (the cycle counter and
// the clock are all the generator's key has)
int rng_source() {
    int caps;
    caps = world_caps();
    return (caps & WC_STRONG) ? 2 : (caps & WC_RANDOM) ? 1 : 0;
}

// the date: whole seconds since 1970 UTC, and *ms past them; 0 with none
static int wall_s0, wall_ms0, wall_t0, wall_got;   // the date at TIME wall_t0
int k_wall(int *ms) {
    int s, t, m, tries, d;
    *ms = 0;
    if (!wall_got) {
        if (!(world_caps() & WC_CLOCK)) return 0;
        tries = 0;
        do {
            s = *(int *)W_SECS;
            m = *(int *)W_MSECS;
            t = *(int *)W_SECS;
            ++tries;
        } while (s != t && tries < 4);
        wall_t0 = __time();
        wall_s0 = t;
        wall_ms0 = m;
        wall_got = 1;
    }
    d = __time() - wall_t0 + wall_ms0;
    *ms = d % 1000;
    return wall_s0 + d / 1000;
}
// The date set: S seconds since 1970 and MS past them, from now on, over
// what the world window said or where it says nothing (sntp, date -s,
// clock_settime). 0, or -1 for a date before 1970
int k_setwall(int s, int ms) {
    if (s <= 0 || ms < 0 || ms > 999) return 0 - 1;
    sched_lock();
    wall_t0 = __time();
    wall_s0 = s;
    wall_ms0 = ms;
    wall_got = 1;
    sched_unlock();
    klog("clock: the date set to %d s\n", s);
    return 0;
}

static unsigned rng_rotl(unsigned x, int n) {
    x = x & 0xffffffffL;
    return ((x << n) | (x >> (32 - n))) & 0xffffffffL;
}
static void rng_qr(unsigned *x, int a, int b, int c, int d) {
    x[a] = (x[a] + x[b]) & 0xffffffffL; x[d] = rng_rotl(x[d] ^ x[a], 16);
    x[c] = (x[c] + x[d]) & 0xffffffffL; x[b] = rng_rotl(x[b] ^ x[c], 12);
    x[a] = (x[a] + x[b]) & 0xffffffffL; x[d] = rng_rotl(x[d] ^ x[a], 8);
    x[c] = (x[c] + x[d]) & 0xffffffffL; x[b] = rng_rotl(x[b] ^ x[c], 7);
}
// ChaCha20's block for KEY, counter CTR and a zero nonce, into OUT[16]
static void rng_block(unsigned *key, unsigned ctr, unsigned *out) {
    unsigned x[16];
    int i;
    out[0] = 0x61707865; out[1] = 0x3320646e; out[2] = 0x79622d32; out[3] = 0x6b206574;
    i = 0;
    while (i < 8) { out[4 + i] = key[i] & 0xffffffffL; ++i; }
    out[12] = ctr & 0xffffffffL; out[13] = 0; out[14] = 0; out[15] = 0;
    memcpy(x, out, sizeof(x));
    i = 0;
    while (i < 10) {
        rng_qr(x, 0, 4, 8, 12); rng_qr(x, 1, 5, 9, 13); rng_qr(x, 2, 6, 10, 14); rng_qr(x, 3, 7, 11, 15);
        rng_qr(x, 0, 5, 10, 15); rng_qr(x, 1, 6, 11, 12); rng_qr(x, 2, 7, 8, 13); rng_qr(x, 3, 4, 9, 14);
        ++i;
    }
    i = 0;
    while (i < 16) { out[i] = (out[i] + x[i]) & 0xffffffffL; ++i; }
}

// the key mixed with the window's numbers and the counters (sched lock held)
static void rng_mix() {
    int caps, i;
    caps = world_caps();
    i = 0;
    while (i < 8) {
        if (caps & WC_RANDOM) rng_key[i] = rng_key[i] ^ (*(int *)W_RANDOM & 0xffffffffL);
        ++i;
    }
    rng_key[0] = rng_key[0] ^ (__c4_cycles() & 0xffffffffL);
    rng_key[1] = rng_key[1] ^ (__time() & 0xffffffffL);
    rng_count = 0;
    if (!rng_ready) {
        rng_ready = (caps & WC_STRONG) ? 3 : (caps & WC_RANDOM) ? 2 : 1;
        if (rng_ready == 1) klog("random: no source of random numbers on this machine: the generator's key can be guessed\n");
        else if (rng_ready == 2) klog("random: the machine's random numbers are not a cryptographic source's\n");
    }
}

// LEN random bytes into BUF: LEN
int rng_read(char *buf, int len) {
    unsigned key[8], w[16];
    unsigned ctr;
    int nblocks, i, k, n;

    if (len <= 0) return 0;
    nblocks = (len + 63) / 64;
    // the request's key and counters taken, and the key replaced, under
    // the lock; the bytes made outside it
    sched_lock();
    if (!rng_ready || ++rng_count >= RNG_REMIX) rng_mix();
    memcpy(key, rng_key, sizeof(key));
    ctr = rng_ctr;
    rng_ctr = (rng_ctr + nblocks + 1) & 0xffffffffL;
    rng_block(key, ctr + nblocks, w);
    i = 0;
    while (i < 8) { rng_key[i] = w[i]; ++i; }
    sched_unlock();
    n = 0;
    k = 0;
    while (n < len) {
        if ((n & 63) == 0) rng_block(key, ctr + k++, w);
        buf[n] = (w[(n & 63) >> 2] >> (8 * (n & 3))) & 255;
        ++n;
    }
    memset(key, 0, sizeof(key));
    memset(w, 0, sizeof(w));
    return len;
}

// SYS_CLOCK: WHICH 0 the date (CLOCK_REALTIME), 1 the time since the
// machine started (CLOCK_MONOTONIC), into OUT[0] seconds and OUT[1]
// nanoseconds: 0, or -1 with no date
static int sys_clock(struct task *tk, int which, int *out) {
    int s, ms, t;
    if (which == 0) {
        if (!(s = k_wall(&ms))) return -1;
        out[0] = s;
        out[1] = ms * 1000000;
        return 0;
    }
    if (which == 2) return k_setwall(out[0], out[1] / 1000000);
    // the image's date (vfsload): stat's for files with no time of their own
    if (which == 3) return vfs_setimgdate(tk ? CRED(tk)->euid : 0, out[0]);
    if (which != 1) return -1;
    t = __time();
    out[0] = t / 1000;
    out[1] = (t % 1000) * 1000000;
    return 0;
}

// SYS_CRED (c4ix.h; plan-users.md U1): who task T is. The ids are its
// process's: a thread's are its leader's (CRED), so a thread's setuid is its
// whole process's, as POSIX has it. Root, here, is an effective user id of
// 0, as Linux's CAP_SETUID and CAP_SETGID go with it. -1 refused (EPERM),
// -22 a bad argument (EINVAL). Files are checked against them in vfs.c (U2),
// calls in sys_refused (U3).
static int cred_one(int id, int r, int e, int s) { return id == r || id == e || id == s; }
static int sys_cred(struct task *t, int op, int a, int b) {
    struct task *c;
    int *w;
    int k, r, e, s;
    if (!t) return 0 - 1;
    c = CRED(t);
    w = (int *)a;
    if (op == CR_ID) {
        if (a == 0) return c->ruid;
        if (a == 1) return c->euid;
        if (a == 2) return c->suid;
        if (a == 3) return c->rgid;
        if (a == 4) return c->egid;
        if (a == 5) return c->sgid;
        return 0 - 22;
    }
    if (op == CR_GET) {
        w[0] = c->ruid; w[1] = c->euid; w[2] = c->suid;
        w[3] = c->rgid; w[4] = c->egid; w[5] = c->sgid;
        return 0;
    }
    if (op == CR_SETRESUID || op == CR_SETRESGID) {
        if (op == CR_SETRESUID) { r = c->ruid; e = c->euid; s = c->suid; }
        else { r = c->rgid; e = c->egid; s = c->sgid; }
        k = 0;
        while (k < 3) {
            if (w[k] < 0 - 1) return 0 - 22;
            if (w[k] != 0 - 1 && c->euid != 0 && !cred_one(w[k], r, e, s)) return 0 - 1;
            ++k;
        }
        if (w[0] != 0 - 1) r = w[0];
        if (w[1] != 0 - 1) e = w[1];
        if (w[2] != 0 - 1) s = w[2];
        sched_lock();
        if (op == CR_SETRESUID) { c->ruid = r; c->euid = e; c->suid = s; }
        else { c->rgid = r; c->egid = e; c->sgid = s; }
        sched_unlock();
        mmu_iopm(t);            // root no more: nor are the devices its (U3)
        return 0;
    }
    if (op == CR_SEAT) {
        if (a < 0) return seat_uid;
        if (c->euid != 0) return 0 - 1;
        seat_uid = a;
        return 0;
    }
    if (op == CR_GETGROUPS) {
        if (b <= 0) return c->ngroups;
        if (b < c->ngroups) return 0 - 22;
        k = 0;
        while (k < c->ngroups) { w[k] = c->groups[k]; ++k; }
        return c->ngroups;
    }
    if (op == CR_SETGROUPS) {
        if (c->euid != 0) return 0 - 1;
        if (b < 0 || b > CR_NGROUPS) return 0 - 22;
        k = 0;
        while (k < b) { if (w[k] < 0) return 0 - 22; ++k; }
        sched_lock();
        k = 0;
        while (k < b) { c->groups[k] = w[k]; ++k; }
        c->ngroups = b;
        sched_unlock();
        return 0;
    }
    return 0 - 22;
}

// ---- the boundary: a call's arguments, from the task to the kernel ----
//
// Every call of a program's comes through sys_argsin, which copies its
// arguments from the program's stack (U) into the kernel's (K), and what
// they point at as the call needs it: checked for as far as it will be read
// or written, and copied where the kernel looks at it more than once -- see
// mmu.c. The calls themselves see K alone. It has a line for every call there
// is, those with no pointer among them too: one that is not here is refused,
// so that a new call cannot be given without saying what its arguments are.
//
// 0, go on; or what the program gets instead: -1 for a pointer that is not
// its own, -36 (ENAMETOOLONG) for a path that does not fit, -14 (EFAULT) from
// the calls that say why.
enum { UPATH_MAX = PATH_MAX };    // c4ix.h: 1024, the 0 too (plan-longnames M3)
static char sys_ustr[2 * UPATH_MAX];   // a call's paths (one call at a time: the kernel lock)
static int sys_urec[CR_NGROUPS];       // ... its record of words
static int sys_urecat;                 // ... where that came from, for what is written back
static int sys_uvec[2];                // ... its vectors (uveccopy), freed when it is done

#define UOK(ok) ((ok) ? 0 : 0 - 1)

// the path at *A copied, as the Kth of the call's, and *A the copy's address
static int uarg_str(int *a, int k) {
    int n;
    if ((n = ustrcopy(sys_ustr + k * UPATH_MAX, (char *)*a, UPATH_MAX)) < 0) return n == 0 - 2 ? 0 - 36 : 0 - 1;
    *a = (int)(sys_ustr + k * UPATH_MAX);
    return 0;
}
static int uarg_str2(int *a) {
    int r;
    return (r = uarg_str(a, 0)) ? r : uarg_str(a + 1, 1);
}
// N words of a record at *A copied, and *A the copy's address
static int uarg_rec(int *a, int n) {
    int i;
    sys_urecat = *a;
    // a 32-bit task's words, 4 bytes each, sign-extended (plan-compat32)
    if (sys_w32()) {
        if (!uaccess(*a, n * 4, 0)) return 0 - 1;
        i = 0;
        while (i < n) { sys_urec[i] = sys_rd4(*a + 4 * i); ++i; }
    } else if (!copyin((char *)sys_urec, *a, n * sizeof(int))) return 0 - 1;
    *a = (int)sys_urec;
    return 0;
}
// the vector at *A, of N strings or up to a null pointer, as the Kth: how many, or < 0
static int uarg_vec(int *a, int n, int k) {
    int r;
    r = uveccopy((char **)*a, n, sys_uvec + k);
    *a = sys_uvec[k];
    return r;
}
static void uvec_free() {
    int k;
    k = 0;
    while (k < 2) { if (sys_uvec[k]) { free((char *)sys_uvec[k]); sys_uvec[k] = 0; } ++k; }
}
// the words a stat of N writes (vn_stat)
static int stat_words(int n) { return n <= 0 ? 4 : n > ST_WORDS ? ST_WORDS : n; }

static int cred_argsin(int *k) {
    int n;
    switch (k[0]) {
    case CR_GET:       return UOK(sys_uacc(k[1], 6 * sizeof(int), 1));
    // looked at and then set: another thread must not change them between
    case CR_SETRESUID: case CR_SETRESGID: return uarg_rec(k + 1, 3);
    case CR_GETGROUPS: n = k[2] > CR_NGROUPS ? CR_NGROUPS : k[2]; return n <= 0 ? 0 : UOK(sys_uacc(k[1], n * sizeof(int), 1));
    case CR_SETGROUPS: return k[2] <= 0 || k[2] > CR_NGROUPS ? 0 : uarg_rec(k + 1, k[2]);
    }
    return 0;
}

static int sys_argsin(int num, int *u, int *k) {
    int r;
    // U 0: K is the call's words already, read for a 32-bit program by
    // sys_dispatch32 (plan-compat32), its fourth too
    if (u) {
        r = (int)u;
        if (!UARGS_OK(r)) return 0 - 1;
        k[0] = u[0]; k[1] = u[1]; k[2] = u[2];
    }
    switch (num) {
    // numbers alone, and descriptors
    case SYS_CLOSE: case SYS_EXIT: case SYS_YIELD: case SYS_WAIT: case SYS_SBRK: case SYS_GETPID: case SYS_DUP:
    case SYS_DUP2: case SYS_CYCLES: case SYS_KILL: case SYS_SLEEP: case SYS_AVAIL: case SYS_INTR: case SYS_CLOEXEC:
    case SYS_STACK: case SYS_DISCARD: case SYS_VFORK: case SYS_LSEEK: case SYS_FTRUNCATE: case SYS_DISPLAY: case SYS_FALLOC: case SYS_FHOLE: case SYS_HALTHOLD:
    case SYS_FSTRIM: case SYS_FPUNCH:
    case SYS_THREAD: case SYS_AFFINITY: case SYS_NICE: case SYS_IOPERM: case SYS_MAPFROM: case SYS_FDGIVE:
    case SYS_SYNC: case SYS_SHUTDOWN: case SYS_SOCKET: case SYS_BIND: case SYS_CONNECT: case SYS_LISTEN:
    case SYS_SHUTSOCK: case SYS_FORK: case SYS_NOCLDWAIT: case SYS_FCHDIR: case SYS_WINSZ: case SYS_UMASK:
    case SYS_SIGIGN:
        return 0;
    // a read or write's first step only: each step is checked as it comes
    // (sys_steps), and one served whole has the rest checked there. Checked
    // whole at each step, a read of 53 MB walked its 13,000 pages 416 times
    // (-14, EFAULT: libc4ix's read and write say -1, and libc's errno says why)
    case SYS_WRITE:    return sys_uacc(k[1], k[2] > SYS_STEP ? SYS_STEP : k[2], 0) ? 0 : 0 - 14;
    case SYS_READ:     return sys_uacc(k[1], k[2] > SYS_STEP ? SYS_STEP : k[2], 1) ? 0 : 0 - 14;
    case SYS_FUTEX:    return k[0] == 2 ? 0 : UOK(sys_uacc(k[1], sizeof(int), 0));
    // a path
    case SYS_OPEN: case SYS_MKNOD: case SYS_CHDIR: case SYS_MKDIR: case SYS_UNLINK: case SYS_CHROOT: case SYS_UMOUNT:
    case SYS_ACCESS:   return uarg_str(k, 0);
    case SYS_CHMOD:    return k[2] == 1 ? 0 : uarg_str(k, 0);
    case SYS_CHOWN:
        if (u && !uaccess((int)(u + 3), sizeof(int), 0)) return 0 - 1;
        if (u) k[3] = u[3];
        return (k[3] & 1) ? 0 : uarg_str(k, 0);
    case SYS_MOUNT:    return uarg_str(k + 1, 0);
    case SYS_MKFS:     return k[2] ? uarg_str(k + 2, 0) : 0;
    // two
    case SYS_LINK: case SYS_RENAME: case SYS_LAZYFILE: case SYS_RELAZY: case SYS_SYMLINK:
                       return uarg_str2(k);
    // a path, and what is written for it
    case SYS_READDIR:  return (r = uarg_str(k, 0)) ? r : UOK(sys_uacc(k[2], VN_OLDNAME, 1));
    case SYS_READDIR2:
        if (u && !uaccess((int)(u + 3), sizeof(int), 0)) return 0 - 1;
        if (u) k[3] = u[3];
        return (r = uarg_str(k, 0)) ? r : UOK(k[3] > 0 && sys_uacc(k[2], k[3], 1));
    case SYS_STAT: case SYS_LSTAT:
                       return (r = uarg_str(k, 0)) ? r : UOK(sys_uacc(k[1], stat_words(k[2]) * sizeof(int), 1));
    case SYS_STATFS:   return (r = uarg_str(k, 0)) ? r : UOK(sys_uacc(k[1], 7 * sizeof(int), 1));
    case SYS_READLINK: case SYS_REALPATH:
                       return (r = uarg_str(k, 0)) ? r : UOK(k[2] > 0 && sys_uacc(k[1], k[2], 1));
    case SYS_UTIME:    return !(k[2] & 1) && (r = uarg_str(k, 0)) ? r : UOK(sys_uacc(k[1], 4 * sizeof(int), 0));
    // programs: a path, and vectors of strings
    case SYS_SPAWN:
        if ((r = uarg_str(k, 0))) return r;
        if (k[1] <= 0) { k[2] = 0; return 0; }
        r = uarg_vec(k + 2, k[1], 0);
        return r == 0 - 12 ? SPAWN_NOMEM : r < 0 ? 0 - 1 : 0;
    case SYS_EXECVE:
        if ((r = uarg_str(k, 0)) || (r = uarg_vec(k + 1, 0 - 1, 0)) < 0) return r;
        if ((r = uarg_vec(k + 2, 0 - 1, 1)) < 0) { uvec_free(); return r; }
        return 0;
    case SYS_ENVIRON:  return k[0] == 1 && uarg_vec(k + 1, 0 - 1, 0) < 0 ? 0 - 1 : 0;
    // what is written: so many words, or bytes
    case SYS_PIPE:     return UOK(sys_uacc(k[0], 2 * sizeof(int), 1));
    case SYS_SOCKPAIR: return k[0] == SP_MAKE ? UOK(sys_uacc(k[1], 2 * sizeof(int), 1)) : 0;
    case SYS_FDPATH: case SYS_TASKARGS:
                       return UOK(k[2] > 0 && sys_uacc(k[1], k[2], 1));
    case SYS_TASKINFO: return UOK(sys_uacc(k[1], TASKINFO_WORDS * sizeof(int), 1));
    case SYS_CPUSTAT:  return UOK(sys_uacc(k[0], sizeof(struct cpustat), 1) && sys_uaccn(k[1], k[2], sizeof(struct cpustat_task), 1));
    case SYS_GETCWD:   return UOK(k[1] > 0 && sys_uacc(k[0], k[1], 1));
    case SYS_HOSTNAME: return k[0] < 0 || k[0] > 1 ? 0 : UOK(k[2] > 0 && sys_uacc(k[1], k[2] > HOSTNAME_MAX + 1 ? HOSTNAME_MAX + 1 : k[2], k[0] == 0));
    case SYS_GETRANDOM: return UOK(sys_uacc(k[0], k[1] > GETRANDOM_MAX ? GETRANDOM_MAX : k[1], 1));
    case SYS_CLOCK: case SYS_LSEEK64: case SYS_FTRUNC64:
                       return UOK(sys_uacc(k[1], 2 * sizeof(int), 1));
    case SYS_FSTAT:    return UOK(sys_uacc(k[1], stat_words(k[2]) * sizeof(int), 1));
    case SYS_WAITPID: case SYS_ACCEPT:
                       return UOK(!k[1] || sys_uacc(k[1], 2 * sizeof(int), 1));
    case SYS_ALARM:    return UOK(!k[2] || sys_uacc(k[2], 2 * sizeof(int), 1));
    case SYS_SOCKINFO: return k[1] > 1 ? 0 : UOK(sys_uacc(k[2], 2 * sizeof(int), 1));
    case SYS_FMAP:     return UOK(sys_uacc(k[2], 3 * sizeof(int), 1));
    case SYS_NETCTL:
        if (k[0] == 0 || k[0] == 3 || k[0] == 4) return UOK(sys_uaccn(k[1], k[2], sizeof(int), 1));
        return k[0] == 2 ? uarg_str(k + 1, 0) : 0;
    // read and written
    case SYS_EVWAIT:   return UOK(!k[1] || sys_uacc(k[1], 3 * sizeof(int), 0));
    case SYS_BLKIO:    return UOK(sys_uacc(k[2], (((k[0] >> 16) & 2047) + 1) * 512, (k[0] & 256) ? 0 : 1));
    case SYS_POLL:     return k[1] < 0 || k[1] > POLL_MAX ? 0 : UOK(sys_uacc(k[0], k[1] * 3 * sizeof(int), 1));
    case SYS_FCNTL:    return k[1] >= 5 && k[1] <= 7 && !sys_uacc(k[2], 5 * sizeof(int), 1) ? 0 - 14 : 0;
    case SYS_TTY:      return k[0] != TTY_GETATTR && k[0] != TTY_SETATTR ? 0 : UOK(sys_uacc(k[2], TW_WORDS * sizeof(int), k[0] == TTY_GETATTR));
    // a record that names a buffer: {buffer, bytes, address, port[, deadline]}
    case SYS_SENDTO:   return (r = uarg_rec(k + 1, 4)) ? r : UOK(sys_uacc(sys_urec[0], sys_urec[1], 0));
    case SYS_RECVFROM: return (r = uarg_rec(k + 1, 5)) ? r : UOK(sys_uacc(sys_urecat, 5 * (sys_w32() ? 4 : sizeof(int)), 1) && sys_uacc(sys_urec[0], sys_urec[1], 1));
    case SYS_CRED:     return cred_argsin(k);
    // mmap's (mmap.c): its record copied. The addresses in it are looked up
    // among the task's own maps, and only those are touched
    case SYS_MMAN:     return uarg_rec(k + 1, 6);
    }
    kprintf("c4ix: unknown syscall %d from task %d\n", num, sched_current() ? sched_current()->id : -1);
    return 0 - 1;
}

// The calls that are root's, and what others may do with the ones that are
// not (plan-users.md U3, docs/c4ix-users.md): 0, go on, or what a task that
// is not root gets instead. -1 is EPERM to libc. Here and not in each call,
// as the kernel makes some of them itself, and root need not ask at all.
//   SYS_SYNC, SYS_STATFS, ps's calls and asking (the host's name, the date,
// the addresses, a nice, a mask) are anyone's.
static int sys_refused(struct task *t, int num, int *args) {
    struct task *x;
    switch (num) {
    case SYS_MOUNT: case SYS_UMOUNT: case SYS_MKFS: case SYS_BLKIO: case SYS_FMAP:     // disks
    case SYS_FALLOC: case SYS_FHOLE:                                                   // ... a file's blocks unwritten, its holes
    case SYS_FSTRIM: case SYS_FPUNCH:                                                  // ... free blocks given back
    case SYS_HALTHOLD:                                                                 // a shutdown held back
    // shutting down: root's, and the seat's user's -- the person at the
    // machine may stop it, as logind lets them (plan-nonroot.md NR3)
    case SYS_SHUTDOWN: return seat_uid && CRED(t)->ruid == seat_uid ? 0 : 0 - 1;
    case SYS_IOPERM:                                                                   // the machine
    case SYS_LAZYFILE: case SYS_RELAZY:                                                // the host's files
        return 0 - 1;
    case SYS_HOSTNAME: return args[0] ? 0 - 1 : 0;
    case SYS_CLOCK:    return args[0] >= 2 ? 0 - 1 : 0;
    case SYS_NETCTL:   return args[0] == 1 || args[0] == 5 ? 0 - 1 : 0;
    // a nice higher than it has, for a task of his own (unice's UNICE_PERM)
    case SYS_NICE:
        if (args[1] < 0 - 10 || args[1] > 10 || !(x = args[0] ? task_get(args[0]) : t)) return 0;
        return !task_maysig(t, x, 0) || args[1] < x->nice ? 0 - 101 : 0;
    case SYS_AFFINITY:
        if (args[1] < 0 || !(x = args[0] ? task_get(args[0]) : t)) return 0;
        return task_maysig(t, x, 0) ? 0 : 0 - 2;
    }
    return 0;
}

// SYS_SPAWN: PATH run as a task of T's with ARGC strings at ARGV -- a #!
// script's interpreter, given the script's path (loader_shebang), the task
// named for the script. Its id, or SPAWN_NOENT, SPAWN_NOMEM, SPAWN_BAD
// (it will not load; a script whose interpreter is not there, or scripts
// too deep: the kernel's log says which), SPAWN_ACCES
static int sys_spawn(struct task *t, char *path, int argc, char **argv) {
    struct task *s;
    char *script, *sb;
    int r;
    script = path;
    if ((r = loader_shebang(&path, &argc, &argv, &sb)) < 0) {
        uvec_free();
        return r == 0 - 13 ? SPAWN_ACCES : r == 0 - 12 ? SPAWN_NOMEM : SPAWN_BAD;
    }
    sched_next_stack_words = (t && t->spawn_stack) ? t->spawn_stack / sizeof(int) : 0;
    s = task_spawn(path, argc, (int)argv);
    sched_next_stack_words = 0;
    // not there, out of memory, or it will not load (loader.c)
    if (!s) { uvec_free(); if (sb) free(sb); return loader_err < 0 ? loader_err : SPAWN_BAD; }
    // the child gets its own argv: the parent's may be gone, or
    // rewritten, by the time the child reads it
    // (under the MMU task_spawn has, into the child's own memory)
    if (!mmu_on && ck_argv_copy(s, argc, argv)) sched_forge_argv(s, s->argv_vec);
    uvec_free();
    if (sb) { sys_task_name(s, script); free(sb); }
    // Loading the image is a long stay in the kernel, which the slice
    // would count against the parent: a shell that spawns and then
    // waits would reach its wait or not by where the slice happened
    // to end, and a ps its child runs would see it either way. A
    // fresh slice, and it always gets there.
    sched_new_slice();
    return s->id;
}

static int sys_call(int num, int *u, int *pre);
// U: the call's arguments where the program has them
int sys_dispatch(int num, int *u) { return sys_call(num, u, 0); }

// ---- a 32-bit program's calls (plan-compat32 C2, C3) ----
//
// Its four argument words at U, 4 bytes each, read into the kernel's and
// sign-extended (an address is under the window's top: the same value),
// then the call as any other's, through sys_argsin's checks. A record of
// words the call reads or writes (compat32.tab's in@, out@, io@) is the
// kernel's copy in sys_c32rec for the call: widened from the task's 4-byte
// words first, narrowed back into them after (the low 32 bits of each).
// A vector of strings (uveccopy) and a record copied whole (uarg_rec) are
// read at 4 bytes where they are read; a stepped read's or write's progress
// is written back so (sys_ustep_put), and so is RECVFROM's address.
enum { C32_REC = 256 };                // a record's words at most
static int sys_c32rec[C32_REC];
static int sys_w32said[SYS_TOP - SYS_BASE];

// the record call NUM with words K has: which argument, how many words, and
// whether it is read (1), written (2) or both (3); 0 for none
static int sys_c32what(int num, int *k, int *n, int *dir) {
    *n = 0; *dir = 0;
    switch (num) {
    case SYS_STAT: case SYS_LSTAT: case SYS_FSTAT: *n = stat_words(k[2]); *dir = 2; return 1;
    case SYS_STATFS:   *n = 7; *dir = 2; return 1;
    case SYS_UTIME:    *n = 4; *dir = 1; return 1;
    case SYS_PIPE:     *n = 2; *dir = 2; return 0;
    case SYS_SOCKPAIR: if (k[0] == SP_MAKE) { *n = 2; *dir = 2; } return 1;
    case SYS_TASKINFO: *n = TASKINFO_WORDS; *dir = 2; return 1;
    case SYS_CLOCK: case SYS_LSEEK64: *n = 2; *dir = 3; return 1;
    case SYS_FTRUNC64: *n = 2; *dir = 1; return 1;
    case SYS_WAITPID: case SYS_ACCEPT: if (k[1]) { *n = 2; *dir = 2; } return 1;
    case SYS_ALARM:    if (k[2]) { *n = 2; *dir = 2; } return 2;
    case SYS_SOCKINFO: if (k[1] <= 1) { *n = 2; *dir = 2; } return 2;
    case SYS_FMAP:     *n = 3; *dir = 2; return 2;
    case SYS_NETCTL:   if (k[0] == 0 || k[0] == 3 || k[0] == 4) { *n = k[2]; *dir = 3; } return 1;
    case SYS_EVWAIT:   if (k[1]) { *n = 3; *dir = 3; } return 1;
    case SYS_POLL:     if (k[1] >= 0 && k[1] <= POLL_MAX) { *n = k[1] * 3; *dir = 3; } return 0;
    case SYS_FCNTL:    if (k[1] >= 5 && k[1] <= 7) { *n = 5; *dir = 3; } return 2;
    case SYS_TTY:      if (k[0] == TTY_GETATTR || k[0] == TTY_SETATTR) { *n = TW_WORDS; *dir = 3; } return 2;
    case SYS_CRED:
        if (k[0] == CR_GET) { *n = 6; *dir = 2; }
        else if (k[0] == CR_GETGROUPS && k[2] > 0) { *n = k[2] > CR_NGROUPS ? CR_NGROUPS : k[2]; *dir = 2; }
        return 1;
    }
    return 0 - 1;
}

// the calls that are not yet a 32-bit program's: cpustat's records of
// mixed words (compat32.tab hand:)
static int sys_w32later(int num) {
    return num == SYS_CPUSTAT;
}

int sys_dispatch32(int num, int u) {
    int k[4];
    int i, a, n, dir, r, at;
    if (num < SYS_BASE || num >= SYS_TOP || !uaccess(u, 16, 0)) return 0 - 1;
    i = 0;
    while (i < 4) { k[i] = sys_rd4(u + 4 * i); ++i; }
    if (sys_w32later(num)) {
        if (!sys_w32said[num - SYS_BASE]) {
            sys_w32said[num - SYS_BASE] = 1;
            kprintf("c4ix: call %d from a 32-bit program: not on the 64-bit kernel yet (plan-compat32 C3)\n", num);
        }
        return 0 - 1;
    }
    // its record, the kernel's for the call
    at = 0;
    a = sys_c32what(num, k, &n, &dir);
    if (a >= 0 && dir) {
        if (n < 0 || n > C32_REC) return 0 - 1;
        at = k[a];
        if (!at || !uaccess(at, n * 4, dir & 2)) return (num == SYS_WAITPID || num == SYS_ACCEPT || num == SYS_ALARM || num == SYS_EVWAIT) && !at ? sys_call(num, (int *)u, k) : 0 - 14;
        memset((char *)sys_c32rec, 0, n * sizeof(int));
        i = 0;
        if (dir & 1) while (i < n) { sys_c32rec[i] = sys_rd4(at + 4 * i); ++i; }
        k[a] = (int)sys_c32rec;
        sys_c32lo = (int)sys_c32rec;
        sys_c32hi = sys_c32lo + n * sizeof(int);
    }
    r = sys_call(num, (int *)u, k);
    sys_c32lo = 0; sys_c32hi = 0;
    // ... and back into its words, where the call wrote it
    if (at && (dir & 2) && r >= 0 && !sys_restart) {
        i = 0;
        while (i < n) { sys_wr4(at + 4 * i, sys_c32rec[i]); ++i; }
    }
    return r;
}

// A 32-bit task's environment's vector in its own words: a twin of the
// kernel's, in the task's memory, made the first time it asks; the strings
// are the same (plan-compat32). 0 with none, or no memory for it
static int sys_env32(struct task *t) {
    int *v;
    int n, i, p, q;
    if (!t->env_vec) return 0;
    if (t->env32) return t->env32;
    v = (int *)t->env_vec;
    n = 0;
    while (v[n]) ++n;
    if (!(p = umalloc((n + 1) * 4))) return 0;
    i = 0;
    while (i <= n) { sys_wr4(p + 4 * i, v[i]); ++i; }
    q = p;
    mmu_adopt_env(t, &p, &q);
    t->env32 = p;
    return p;
}

// PRE: the call's words already in the kernel (a 32-bit program's), U its own
static int sys_call(int num, int *u, int *pre) {
    struct task *t, *s;
    struct file *f;
    c4off off;
    int *w;
    int fm_spb, fm_b, fm_dev, fm_d, fm_run;     // SYS_FMAP's
    int ns, nr;                         // the network's
    struct vnode *nv;
    int *args, k[4];

    if ((t = sched_current())) ++t->nsyscalls;
    args = u;
    // writes held back 5 s (vfs.c's write-behind) go now: a busy machine's look
    if (vfs_wb_due && __time() - vfs_wb_due >= 0) vfs_wb_tick();
    // ... and ext2's commits held back 250 ms (ext2.c)
    if (ext2_commit_due && __time() - ext2_commit_due >= 0) vfs_e2_tick();
    // a 32-bit program's: U its words on its stack (the steps' progress, RECVFROM's record)
    if (pre) { k[0] = pre[0]; k[1] = pre[1]; k[2] = pre[2]; k[3] = pre[3]; args = k; }
    if (mmu_on && t && t->privs == PRIV_USER) {
        if ((nr = sys_argsin(num, pre ? 0 : u, k))) return nr;
        args = k;
    }
    if (t && CRED(t)->euid && t->privs == PRIV_USER && (nr = sys_refused(t, num, args))) return nr;

    switch (num) {
    case SYS_WRITE:    return sys_steps(t, args, u, 1);
    case SYS_READ:     return sys_steps(t, args, u, 0);
    // disks (docs/c4ix-ext2.md): block device args[0]'s ext2 at a path,
    // read-only where args[2]; unmounted; made (block size, label); the
    // counts of the disk a path is on; every change written; a mode
    case SYS_MOUNT:    return vfs_mount(args[0], (char *)args[1], args[2]);
    case SYS_UMOUNT:   return vfs_umount((char *)args[0]);
    case SYS_MKFS:     return ext2_mkfs(args[0], args[1], (char *)args[2]);
    case SYS_STATFS:   return vfs_statfs((char *)args[0], (int *)args[1]);
    case SYS_SYNC:     return vfs_sync();
    // a path's mode, or an fd's (args[2] 1: fchmod, F3)
    case SYS_CHMOD:
        if (args[2] != 1) return vfs_chmod((char *)args[0], args[1]);
        if (!t || !(f = fd_get(t, args[0]))) return -1;
        return vfs_chmod_vn(f->vn, args[1]);
    // the machine off (0) or restarted (1), once every task has gone
    // (sched.c, sched_halt): every disk's changes written first
    case SYS_SHUTDOWN: vfs_sync(); return sched_halt(args[0] ? 1 : 0, "shutdown");
    // sectors of a device to (args[0] + 256) or from a buffer: c4si.c's
    // MBR, boot loader and system partition
    // (the count less one in bits 16-26: to 2048 sectors where the disk takes them, blk_run)
    case SYS_BLKIO:    return blk_user(args[0] & 255, args[1], ((args[0] >> 16) & 2047) + 1, (char *)args[2], (args[0] & 256) ? 1 : 0);
    // args[2]: a mode for what O_CREAT makes, with C4IX_MODE_GIVEN (F3)
    // ... and C4IX_O_CLOEXEC, the fd made closed at exec (F4)
    case SYS_OPEN:
        ns = sys_open2((char *)args[0], args[1] & ~C4IX_O_CLOEXEC, (args[2] & C4IX_MODE_GIVEN) ? args[2] & 4095 & ~task_umask(t) : 0 - 1);
        if (ns >= 0 && t && (args[1] & C4IX_O_CLOEXEC)) FDT(t)->fdcloexec[ns] = 1;
        return ns;
    case SYS_CLOSE:    return sys_close(args[0]);
    case SYS_DUP:      return sys_dup(args[0]);
    // dup3 and pipe2's flags (F4): C4IX_O_CLOEXEC, and a pipe's C4IX_O_NONBLOCK
    case SYS_DUP2:
        if ((ns = sys_dup2(args[0], args[1])) >= 0 && t && (args[2] & C4IX_O_CLOEXEC)) FDT(t)->fdcloexec[ns] = 1;
        return ns;
    case SYS_PIPE:     return sys_pipe2((int *)args[0], args[1]);
    case SYS_SOCKPAIR:
        if (args[0] == SP_MAKE) return t ? vfs_sockpair(t, (int *)args[1], args[2]) : -1;
        if (!t || !(f = fd_get(t, args[1]))) return -1;
        if (args[0] == SP_IS) return !f->vn->spair ? 0 : f->wvn ? 1 : 2;
        return args[0] == SP_SHUT ? vfs_sockshut(f) : -1;
    // a FIFO made (F6): S_IFIFO alone; the umask off its bits
    case SYS_MKNOD:
        if ((args[1] & 61440) != 4096) return -1;          // EPERM
        return vfs_mkfifo((char *)args[0], args[1] & 4095 & ~task_umask(t));
    // what an fd is open on, as a path (F4: the *at calls, fstatvfs)
    case SYS_FDPATH:
        if (!t || !(f = fd_get(t, args[0]))) return -9;      // EBADF
        return args[2] > 0 ? vfs_vnpath(f->vn->parent || f->vn == vfs_root() ? f->vn : 0, (char *)args[1], args[2]) : -34;
    case SYS_CYCLES:   return __c4_cycles();
    case SYS_TASKINFO: return sys_taskinfo(args[0], (int *)args[1]);
    case SYS_CPUSTAT:
        return sched_cpustat((struct cpustat *)args[0], (struct cpustat_task *)args[1], args[2]);
    case SYS_CHDIR:    return sys_chdir((char *)args[0]);
    case SYS_CHROOT:   return vfs_chroot((char *)args[0]);
    case SYS_MKDIR:    return sys_mkdir2((char *)args[0], args[1]);
    case SYS_GETCWD:   return sys_getcwd((char *)args[0], args[1]);
    case SYS_HOSTNAME: return sys_hostname(args[0], (char *)args[1], args[2]);
    // random bytes: at most GETRANDOM_MAX a call, as Linux gives at most
    // 32 MB; libc's getrandom asks again for the rest
    case SYS_GETRANDOM: return args[1] < 0 ? -1 : rng_read((char *)args[0], args[1] > GETRANDOM_MAX ? GETRANDOM_MAX : args[1]);
    case SYS_CLOCK:    return sys_clock(t, args[0], (int *)args[1]);
    case SYS_READDIR:  return sys_readdir((char *)args[0], args[1], (char *)args[2]);
    case SYS_READDIR2: return sys_readdir2((char *)args[0], args[1], (char *)args[2], args[3]);
    // Signals are the compat layer's machinery, but they are useful to
    // C4IX's own shell too: `jobs` could list a background task and
    // nothing could stop it. A C4IX program installs no handlers, so
    // for one of those this is simply "cancel that job".
    // ... and a process group's, -args[0] (console.c, "terminals"); 0 the caller's
    case SYS_KILL:
        if (args[0] < 0) return tty_killpg(0 - args[0], args[1]);
        if (args[0] == 0) return t && t->pgid ? tty_killpg(t->pgid, args[1]) : -3;
        // 0, -3 (ESRCH), -22, or -1 (EPERM): not the caller's (U3). Signal 0
        // only asks
        if (args[1] < 0 || args[1] >= CK_SIG_MAX) return -22;
        if (!(s = task_get(args[0])) || s->state == TS_ZOMBIE) return -3;
        if (!task_maysig(t, s, args[1])) return -1;
        return args[1] ? ck_kill(args[0], args[1]) : 0;
    // terminals and sessions (c4ix.h SYS_TTY)
    case SYS_TTY:      return tty_sys(t, args[0], args[1], args[2]);
    case SYS_TASKARGS: return sys_taskargs(args[0], (char *)args[1], args[2]);
    case SYS_CRED:     return sys_cred(t, args[0], args[1], args[2]);
    case SYS_MMAN:     return mm_sys(t, args[0], (int *)args[1]);
    // may the task get at a file, as access(2) asks (U2, vfs_access):
    // args[2] ACC_EFFECTIVE for the effective ids
    case SYS_ACCESS:   return vfs_access((char *)args[0], (args[1] & 7) | (args[2] & ACC_EFFECTIVE));
    case SYS_YIELD:    sched_yield(); return 0;
    // Bytes waiting on fd, without ever blocking: the desktop reads every
    // terminal's pipe from one loop. 0 means empty with a writer still
    // there, -1 end of file (or a bad fd).
    case SYS_AVAIL:
        if (!t || !(f = fd_get(t, args[0]))) return -1;
        if (f->vn->type == VN_PIPE) {
            if (f->vn->size > f->vn->rpos) return f->vn->size - f->vn->rpos;
            return f->vn->writers ? 0 : -1;
        }
        if (f->vn->type == VN_CONSOLE) return con_poll() ? 1 : 0;
        if (f->vn->type == VN_SOCK) return net_avail(f->vn->host);
        if (f->vn->type == VN_PTM || f->vn->type == VN_PTS) return tty_avail(f->vn);
        if (f->vn->type == VN_RAMFILE || f->vn->type == VN_PROC) return f->vn->size > f->pos ? f->vn->size - f->pos : -1;
        return 1;
    case SYS_INTR:     return sched_intr_below(task_get(args[0]));
    // Drop what a pipe holds unread, from either end: what a tty does with
    // its input queue on Ctrl-C. The desktop's terminals do it, so lines
    // typed at a program that never read them are not run by the shell
    // once it is interrupted. The bytes dropped, or -1 for no pipe.
    case SYS_DISCARD:
        if (!t || !(f = fd_get(t, args[0])) || f->vn->type != VN_PIPE) return -1;
        // a FIFO's are for whoever may read it
        if (f->vn->target && !vfs_fmay(f, 0)) return -1;
        sched_lock();
        num = f->vn->size - f->vn->rpos;
        f->vn->size = 0; f->vn->rpos = 0;
        // room come for a writer waiting (vfs.c, "a pipe's bytes")
        if (num > PIPE_CAP - PIPE_ATOM) sched_pipewake(f->vn);
        sched_unlock();
        return num;
    // A terminal's size on its pipes, and SIGWINCH to its job (c4ix.h)
    case SYS_WINSZ:
        if (args[0] == 2) return sched_winch_below(task_get(args[1]));
        if (!t || !(f = fd_get(t, args[1])) || args[0] > 1) return -1;
        // the console: its screen's size, 25 rows of 80 (the c4pc console's
        // vterm.h, the page's terminal pane), unless something set another
        if (f->vn->type == VN_CONSOLE) {
            if (args[0] == 0) return sys_conwinsz;
            sys_conwinsz = args[2];
            return 0;
        }
        if (f->vn->type != VN_PIPE) return -1;
        if (args[0] == 0) return f->vn->winsz ? f->vn->winsz : -1;
        f->vn->winsz = args[2];
        return 0;
    // the first args[2] words of the ST_* record; 0 asks for the four
    // there were before M7c
    case SYS_STAT:     return vfs_stat((char *)args[0], (int *)args[1], args[2]);
    case SYS_FSTAT:
        if (!t || !(f = fd_get(t, args[0]))) return -1;
        vn_stat(f->vn, (int *)args[1], args[2]);
        return 0;
    // Only a RAM file (or /proc/uptime) has a position to move: a pipe, the console and a
    // host file (the host has no seek) are -1, libc's ESPIPE. Past the
    // end is allowed, and a write there leaves zeros in the gap.
    case SYS_LSEEK:
        if (!t || !(f = fd_get(t, args[0])) || (f->vn->type != VN_RAMFILE && f->vn->type != VN_PROC)) return -1;
        if (args[2] == 0) off = args[1];
        else if (args[2] == 1) off = f->pos + args[1];
        else if (args[2] == 2) off = VN_END(f->vn) + args[1];
        else return -1;
        // past what a word holds (a 32-bit build's 2 GB): lseek64's to say
        if (off < 0 || (sizeof(int) == 4 && off > 0x7FFFFFFF)) return -1;
        f->pos = off;
        return (int)off;
    // the network (net.c): sockets as fds
    case SYS_SOCKET:
        if (!t || (ns = net_socket(args[0])) < 0) return -1;
        if (!(nv = vfs_socket(ns))) { net_close(ns); return -1; }
        // args[1] C4IX_O_NONBLOCK: its connect, reads and writes do not wait
        if ((nr = fd_open_vnode(t, nv, C4IX_O_RDWR | (args[1] & C4IX_O_NONBLOCK))) < 0) net_close(ns);
        return nr;
    case SYS_BIND: case SYS_SENDTO: case SYS_RECVFROM:
        if (!t || !(f = fd_get(t, args[0])) || f->vn->type != VN_SOCK) return -1;
        if (num == SYS_BIND) return net_bind(f->vn->host, args[1], args[2]);
        if (!vfs_fmay(f, num == SYS_SENDTO)) return -1;
        if (num == SYS_SENDTO) return net_sendto(f->vn->host, (int *)args[1]);
        // a datagram, or a wait for one (as a pipe's reader waits) until the deadline
        w = (int *)args[1];
        while ((nr = net_recvfrom(f->vn->host, w)) == NET_AGAIN) {
            if (w[4] < 0 || (w[4] && __time() - w[4] >= 0)) return -2;
            if (sys_block(f->vn, w[4])) return 0;      // trap path: restarting
            if (!(f = fd_get(t, args[0])) || f->vn->type != VN_SOCK) return -1;
        }
        // who it is from, in the program's own record
        if (args != u && nr >= 0 && sys_w32()) {
            // a 32-bit task's record: its words 4 bytes (plan-compat32)
            if (!uaccess(sys_urecat + 8, 8, 1)) return -1;
            sys_wr4(sys_urecat + 8, w[2]); sys_wr4(sys_urecat + 12, w[3]);
        } else if (args != u && nr >= 0 && !copyout(sys_urecat + 2 * sizeof(int), (char *)(w + 2), 2 * sizeof(int))) return -1;
        return nr;
    case SYS_NETCTL:   return net_ctl(args[0], args[1], args[2]);
    // TCP (net.c)
    case SYS_CONNECT: case SYS_LISTEN: case SYS_ACCEPT: case SYS_SHUTSOCK:
        if (!t || !(f = fd_get(t, args[0])) || f->vn->type != VN_SOCK) return -1;
        if (num == SYS_LISTEN) return net_listen(f->vn->host, args[1]);
        if (num == SYS_SHUTSOCK) return net_shutdown(f->vn->host);
        if (num == SYS_CONNECT) {
            // the handshake, waited for a ms at a time; or, on a socket that
            // does not wait, begun (or asked after): NET_INPROGRESS until it
            // is done, and poll's POLL_OUT (or POLL_ERR) says when
            while ((nr = net_connect(f->vn->host, args[1], args[2])) == NET_AGAIN) {
                if (f->flags & C4IX_O_NONBLOCK) return NET_INPROGRESS;
                if (sys_nap(1)) return 0;         // trap path: restarting
                if (!(f = fd_get(t, args[0])) || f->vn->type != VN_SOCK) return -1;
            }
            return nr;
        }
        // the next connection made, waited for as a pipe's reader waits. A
        // free fd first: with none, -24 (EMFILE), and the connection stays
        // on the queue for an accept once one is closed, as POSIX's accept
        // leaves it. Taken off first, it had no fd to go to, and was closed:
        // its client, its request sent, got a reset
        if (!fd_room(t)) return 0 - 24;
        while ((ns = net_accept(f->vn->host, (int *)args[1])) == NET_AGAIN) {
            if (f->flags & C4IX_O_NONBLOCK) return -1;
            if (sys_block(f->vn, 0)) return 0;    // trap path: restarting
            if (!(f = fd_get(t, args[0])) || f->vn->type != VN_SOCK) return -1;
        }
        if (ns < 0) return -1;
        // args[2] C4IX_O_NONBLOCK: its reads and writes do not wait (accept4's
        // SOCK_NONBLOCK). The fd gone after all (another of the program's
        // threads opened one), or no vnode: back on the queue, where it was
        if ((nr = fd_open_sock(t, ns, C4IX_O_RDWR | (args[2] & C4IX_O_NONBLOCK))) < 0) net_requeue(f->vn->host, ns);
        return nr;
    case SYS_POLL:
        if (!t || args[1] < 0 || args[1] > POLL_MAX) return -1;
        return sys_poll(t, (int *)args[0], args[1], args[2]);
    // a socket's addresses and state (net.c net_sockinfo)
    case SYS_SOCKINFO:
        if (!t || !(f = fd_get(t, args[0])) || f->vn->type != VN_SOCK) return -1;
        return net_sockinfo(f->vn->host, args[1], (int *)args[2]);
    // alarm and setitimer (sched.c sched_alarm): a thread's is its
    // program's, its group leader's
    case SYS_ALARM:
        if (!t) return -1;
        return sched_alarm((t->tflags & TF_THREAD) ? (struct task *)t->vfparent : t, args[0], args[1], (int *)args[2]);
    case SYS_READLINK: return sys_readlink((char *)args[0], (char *)args[1], args[2]);
    // symbolic links (vfs.c): one made, a link's own record (lstat), the
    // path of what a path names
    case SYS_SYMLINK:  return vfs_symlink((char *)args[0], (char *)args[1]);
    case SYS_LSTAT:    return vfs_lstat((char *)args[0], (int *)args[1], args[2]);
    case SYS_REALPATH: return args[2] > 0 ? vfs_realpath((char *)args[0], (char *)args[1], args[2]) : -34;
    // a file's times: by path, or by fd (args[2] 1); 2 not following a link
    // the task's umask (F3): its program's, a thread's too
    case SYS_UMASK:
        if (!t) return 18;
        s = FDT(t);
        nr = (s->umaskx ^ 18) & 511;
        if (args[0] >= 0) s->umaskx = (args[0] & 511) ^ 18;
        return nr;
    // a file's owner and group: by path, or by fd (args[3] 1); 2 not following a link
    case SYS_CHOWN:
        if (!(args[3] & 1)) return vfs_chown(0, (char *)args[0], args[1], args[2], args[3] & 2);
        if (!t || !(f = fd_get(t, args[0]))) return -9;      // EBADF
        return vfs_chown(f->vn, 0, args[1], args[2], 0);
    case SYS_UTIME:
        if (!(args[2] & 1)) return vfs_utime(0, (char *)args[0], (int *)args[1], args[2] & 2);
        if (!t || !(f = fd_get(t, args[0]))) return -9;      // EBADF
        return vfs_utime(f->vn, 0, (int *)args[1], 0);
    // a signal ignored, or not, or asked (c4ix.h; ck_sigign)
    case SYS_SIGIGN:   return ck_sigign(t, args[0], args[1]);
    // SIGCHLD ignored, or not (task_zombify): a thread's is its program's
    case SYS_NOCLDWAIT:
        if (!t) return -1;
        if (t->tflags & TF_THREAD) t = (struct task *)t->vfparent;
        TF_PUT(t, TF_NOCLDWAIT, args[0] != 0);
        return 0;
    // fcntl's few, Linux's numbers (c4ix.h SYS_FCNTL)
    case SYS_FCNTL:
        if (!t || !(f = fd_get(t, args[0]))) return -1;
        if (args[1] == 3) return f->flags & (3 | C4IX_O_NONBLOCK | C4IX_O_APPEND);
        if (args[1] == 4) {
            f->flags = (f->flags & ~(C4IX_O_NONBLOCK | C4IX_O_APPEND)) | (args[2] & (C4IX_O_NONBLOCK | C4IX_O_APPEND));
            return 0;
        }
        // record locks and flock (F7, vfs.c "locks")
        if (args[1] >= 5 && args[1] <= 7) return vfs_lock(t, f, args[1], (int *)args[2]);
        if (args[1] == 100) return vfs_flock(t, f, args[2]);
        if (args[1] == 1) return FDT(t)->fdcloexec[args[0]] ? 1 : 0;
        if (args[1] == 2) { FDT(t)->fdcloexec[args[0]] = args[2] & 1; return 0; }
        if (args[1] == 0) {
            nr = args[2] < 0 ? 0 : args[2];
            while (nr < FD_MAX && fd_get(t, nr)) ++nr;
            return nr < FD_MAX ? fd_dup2(t, args[0], nr) : -1;
        }
        return -1;
    // the working directory: the directory open as fd args[0] (c4ix.h SYS_FCHDIR)
    case SYS_FCHDIR:
        if (!t || !(f = fd_get(t, args[0])) || !vfs_isdir(f->vn)) return -1;
        if (!vfs_may(f->vn, ACC_X)) return -13;        // U2: EACCES
        FDT(t)->cwd = f->vn;
        return 0;
    // where a disk's file keeps a block (c4ix.h SYS_FMAP)
    case SYS_FMAP:
        if (!t || !(f = fd_get(t, args[0])) || !f->vn->e2) return -1;
        // with FMAP_RUN: the run of blocks in a row from it, the result
        fm_run = 0;
        if (args[1] & 0x40000000) fm_b = ext2_fmap_run(f->vn->e2, f->vn->e2ino, args[1] & 0x3FFFFFFF, 1 << 20, &fm_spb, &fm_run);
        else fm_b = ext2_fmap(f->vn->e2, f->vn->e2ino, args[1], &fm_spb);
        if (fm_b < 0) return -1;
        fm_dev = ext2_dev(f->vn->e2);
        if ((fm_d = blk_disk(fm_dev)) < 0) return -1;
        w = (int *)args[2];
        w[0] = fm_d; w[1] = fm_b ? blk_start(fm_dev) + fm_b * fm_spb : 0; w[2] = fm_spb;
        return fm_b ? (fm_run > 0 ? fm_run : 1) : 0;
    // the same, its offset in two words (docs/c4ix-lfs.md): a disk's file
    // past 2 GB, with C4IX_LFS; without, an offset a word holds
    case SYS_LSEEK64:
        if (!t || !(f = fd_get(t, args[0])) || (f->vn->type != VN_RAMFILE && f->vn->type != VN_PROC)) return -1;
        w = (int *)args[1];
#ifdef C4IX_LFS
        off = ((c4off)w[1] << 32) | ((c4off)w[0] & 0xFFFFFFFFll);
#else
        if (w[1] != (w[0] < 0 ? 0 - 1 : 0)) return -1;
        off = w[0];
#endif
        if (args[2] == 1) off = off + f->pos;
        else if (args[2] == 2) off = off + VN_END(f->vn);
        else if (args[2] != 0) return -1;
        if (off < 0) return -1;
        f->pos = off;
#ifdef C4IX_LFS
        w[0] = (int)(off & 0xFFFFFFFFll); w[1] = (int)(off >> 32);
#else
        w[0] = off; w[1] = 0;
#endif
        return 0;
    case SYS_FTRUNCATE:
        if (!t || !(f = fd_get(t, args[0])) || (f->flags & 3) == C4IX_O_RDONLY) return -1;
        return vfs_truncate(f->vn, args[1]);
    // the same to a size in two words (c4ix.h): a disk's file grown is a hole
    case SYS_FTRUNC64:
        if (!t || !(f = fd_get(t, args[0])) || (f->flags & 3) == C4IX_O_RDONLY) return -1;
        w = (int *)args[1];
#ifdef C4IX_LFS
        off = ((c4off)w[1] << 32) | ((c4off)w[0] & 0xFFFFFFFFll);
#else
        if (w[1] != (w[0] < 0 ? 0 - 1 : 0)) return -27;
        off = w[0];
#endif
        if (off < 0) return -1;
        if (f->vn->type == VN_RAMFILE && f->vn->e2 && off >= VN_END(f->vn)) return vfs_grow64(f->vn, off);
        if (off > 0x7FFFFFFF) return -27;
        return vfs_truncate(f->vn, (int)off);
    // a disk's file's blocks made, not written (c4ix.h; root's: sys_refused)
    case SYS_FALLOC:
        if (!t || !(f = fd_get(t, args[0])) || (f->flags & 3) == C4IX_O_RDONLY) return -1;
        return vfs_falloc(f->vn, args[1], args[2]);
    // a disk's file's hole, how many blocks long from a block (c4ix.h; root's)
    case SYS_FHOLE:
        if (!t || !(f = fd_get(t, args[0])) || !f->vn->e2) return -1;
        return vfs_hole_run(f->vn, args[1], args[2]);
    // a disk's free blocks given back (c4ix.h; root's): fstrim
    case SYS_FSTRIM:
        if (args[0] == 0 - 1) return vfs_fstrim(0, args[1]);
        if (!t || !(f = fd_get(t, args[0])) || !f->vn->e2) return -1;
        return vfs_fstrim(f->vn->e2, args[1]);
    // a disk's file's blocks freed, a hole (c4ix.h; root's: sys_refused)
    case SYS_FPUNCH:
        if (!t || !(f = fd_get(t, args[0])) || (f->flags & 3) == C4IX_O_RDONLY) return -1;
        return vfs_punch(f->vn, args[1], args[2]);
    // a shutdown held back by this task (c4ix.h; root's), and is one under way
    case SYS_HALTHOLD:
        if (!t) return -1;
        if (args[0] == 1) TF_SET(t, TF_HALTHOLD);
        return sched_halting ? 1 : 0;
    case SYS_LINK:     return vfs_link((char *)args[0], (char *)args[1]);
    // The environment execve gave the caller, NAME=VALUE strings ending
    // in a null pointer, or 0 for none: the kernel's copy, which libc
    // reads its own from
    // the kernel's copy of the environment, what spawn hands on: args[0] 0
    // reads it; 1 sets it to a copy of args[1]'s vector (0, or -1 for no memory)
    case SYS_ENVIRON:
        if (!t) return args[0] == 1 ? -1 : 0;
        if (args[0] == 1) { nr = sys_setenv(t, (char **)args[1]); uvec_free(); return nr; }
        return t->w32 ? sys_env32(t) : mmu_uva(t->env_vec);
    case SYS_EXECVE:
        nr = sys_execve((char *)args[0], (char **)args[1], (char **)args[2]);
        uvec_free();
        return nr;
    case SYS_WAITPID:  return sys_waitpid(args[0], (int *)args[1], args[2]);
    // sched_trap services it: it needs the trap's registers. Outside a
    // trap there are none.
    case SYS_VFORK:    return -1;
    case SYS_UNLINK:   return vfs_unlink((char *)args[0]);
    case SYS_RENAME:   return vfs_rename((char *)args[0], (char *)args[1]);
    case SYS_LAZYFILE: return vfs_lazyfile((char *)args[0], (char *)args[1], args[2]);
    case SYS_RELAZY:   return vfs_relazy((char *)args[0], (char *)args[1], args[2]);
    // The stack the caller's later spawns get, in bytes; 0 for the
    // default. A compiler on a big source wants more than the default
    // and every task paying for that would be most of the memory. Asked
    // with -1, the caller's own stack's size; with -2, what its spawns
    // get (0: the default): getrlimit's RLIMIT_STACK (K9)
    case SYS_STACK:
        if (t && args[0] == 0 - 1) return t->stack_words * sizeof(int);
        if (t && args[0] == 0 - 2) return t->spawn_stack;
        if (!t || args[0] < 0 || args[0] > C4IX_STACK_MAX) return -1;
        t->spawn_stack = args[0];
        return 0;
    case SYS_CLOEXEC:
        if (!t || !fd_get(t, args[0])) return -1;
        FDT(t)->fdcloexec[args[0]] = args[1] ? 1 : 0;
        return 0;
    // Sleep for args[0] milliseconds. In a trap it is a state change, the
    // same one C4KE's OP_USER_SLEEP makes (c4ke.c): park on the clock and
    // let the scheduler run everyone else, and nap when nobody is ready.
    // It completes on waking, so nothing re-executes.
    case SYS_SLEEP:
        if (!t || args[0] <= 0) return 0;
        t->ev_wait = 0;
        if (!sched_in_trap()) {
            num = __time() + args[0];
            while (__time() - num < 0) sched_yield();
            return 0;
        }
        t->ck_wake = __time() + args[0];
        task_state(t, TS_SLEEPING);
        return 0;
    // Sleep args[0] ms, or less: until an event lands in the GUI ring at
    // args[1] (0: none), or with args[2] set, until a pipe the caller
    // reads has data or reaches end of file. The desktop's loop, which
    // used to wake every 15 ms to look (docs/c4ix-cpu.md, step 11).
    case SYS_EVWAIT:
        if (!t || !sched_in_trap()) return 0;
        t->ev_ring = args[1];
        TF_PUT(t, TF_GUI, args[1]);
        t->ev_wait = (args[1] ? 1 : 0) | (args[2] ? 2 : 0);
        if (sched_events(t)) { t->ev_wait = 0; return 1; }
        t->ck_wake = __time() + (args[0] > 0 ? args[0] : 0);
        task_state(t, TS_SLEEPING);
        return 0;
    case SYS_DISPLAY:  return sys_display(t, args[0], args[1]);
    case SYS_AFFINITY: return sched_affinity(args[0] ? args[0] : (t ? t->id : 0), args[1]);
    case SYS_NICE:     return sched_nice(args[0] ? args[0] : (t ? t->id : 0), args[1]);
    // c4bb's device registers, which a user task does not get unless it
    // asks (docs/c4ix-mmu.md 7). Nothing to do without the MMU.
    case SYS_IOPERM:   return mmu_ioperm(t, args[0]);
    case SYS_MAPFROM:  return mmu_mapfrom(t, args[0], args[1], args[2]);
    case SYS_FDGIVE:   return sys_fdgive(t, args[0], args[1], args[2]);
    case SYS_GETPID:   return t ? t->id : -1;
    // Freed with the task if it does not free it itself (task.c)
    case SYS_SBRK:     return task_ualloc(t, args[0]);
    case SYS_EXIT:     task_exit(args[0]); return 0;
    // Threads (task.c task_thread, docs/c4ix-threads.md): 1 START ARG, a
    // thread of this task's group running START(ARG): its id; 2 CODE, this
    // thread ends alone, CODE its join's (SYS_WAIT); 3, this task's id;
    // 4 V, this thread's word (its TLS), 5 reads it, 6 the address user
    // mode reads it at (loader.c loader_tls_slot)
    case SYS_THREAD:
        if (args[0] == 1) { s = task_thread(t, args[1], args[2]); return s ? s->id : -1; }
        if (args[0] == 2) {
            if (!(t->tflags & TF_THREAD)) return -1;
            t->thread_alone = 1;
            task_exit(args[1]);
            return 0;
        }
        if (args[0] == 3) return t->id;
        if (args[0] == 4) { t->tls = args[1]; loader_tls_slot(); return 0; }
        if (args[0] == 5) return t->tls;
        if (args[0] == 6) return loader_tls_slot();     // where user mode reads its tls
        return -1;
    case SYS_FUTEX: return sys_futex(t, args[0], args[1], args[2]);
    case SYS_SPAWN:    return sys_spawn(t, (char *)args[0], args[1], (char **)args[2]);
    case SYS_WAIT: return sys_waittask(t, args[0]);
    }

    kprintf("c4ix: unknown syscall %d from task %d\n", num, t ? t->id : -1);
    return -1;
}

// ---- emulating guarded host opcodes for protected tasks ----

// printf, formatted onto the fd layer. c4m's own PRTF reads the
// argument count from the word after the opcode -- the compiler
// always emits "PRTF; ADJ n" -- so the trapped returnpc points at
// that ADJ and returnpc[1] is n. Arguments sit above sp in the same
// order c4m would have read them.
//
// The conversion set has to be REAL, not just what the kernel's own
// lines use. c4m's PRTF hands the format string to the host's printf,
// so a program written for c4m expects everything the host supports;
// the moment such a program runs behind protected mode, this function
// is what it gets instead. C4KE's ps alone uses %3ld, %4ld.%03d, %2d,
// %3d%% and %*s, and %*s is the one that proves the point -- an
// unrecognised spec that does not CONSUME its width argument shifts
// every conversion after it, so the output is not merely misaligned,
// it is wrong.
//
// The formatter is include/c4ix_fmt.h, libc4ix's uprintf's too (what
// it supports is there), and console.c's kformat_fd puts its output on
// the descriptor in one write. FMT is FLEN bytes, which the caller has
// checked are the task's: no more are read, whatever another thread
// makes of them meanwhile. A %s is followed no further than the task's
// own memory, and one that runs out of it prints (efault).
static int sys_vprintf(int fd, char *fmt, int flen, int *argv, int argc) {
    return kformat_fd(fd, fmt, flen, argv, argc);
}

// puts as c4m runs it: the string, then a newline. Until 2026-12-17 the
// newline was missing here, and only here. Where the string has to wait for
// room the opcode runs again, so the newline must never be what waits: the
// string would go out twice. vfs_write does not wait, and a pipe's takes the
// newline past PIPE_CAP as it took the string (sys_pipewrite). The one
// newline it can lose is to a TCP connection whose send ring the string
// filled exactly.
static int sys_puts(char *s, int len) {
    struct file *f;
    int r;
    r = sys_write(FD_STDOUT, s, len);
    if (sys_restart || r != len) return r;
    if (!(f = fd_get(sched_current(), FD_STDOUT))) return -1;
    if (f->vn->type == VN_PIPE) return vfs_pipewrite(f, "\n", 1, 1) == 1 ? len + 1 : -1;
    return vfs_write(f, "\n", 1) == 1 ? len + 1 : -1;
}

// Before a host opcode writes to stdout (PUTC, PUTS, PRTF): a pipe there with
// a reader and less than PIPE_ATOM of room is waited on, and the opcode runs
// again once there is room, so that what it writes then goes in whole and
// once (sys_pipewrite). 0: go on; 1: the opcode again (sys_block); -1 at once
// with O_NONBLOCK (EAGAIN)
static int sys_outroom() {
    struct file *f;
    if (!(f = fd_get(sched_current(), FD_STDOUT)) || f->vn->type != VN_PIPE || !vfs_fmay(f, 1) || (f->vn->spair && !f->wvn) || vfs_pipeok(F_WVN(f))) return 0;
    if (f->flags & C4IX_O_NONBLOCK) return 0 - 1;
    return sys_block(F_WVN(f), PIPE_WRITER);
}

// A protected task executed a host syscall opcode. Service it on the
// kernel's terms and leave the result in the trapped accumulator.
// Anything unrecognized kills the task rather than silently letting
// it run on with a bogus result.
static void sys_pmv(int op, int *sp, int *returnpc, int *a, int copied);
// A 32-bit program's host opcode (plan-compat32 C3): its stack's words (8 at
// most, as many as are its own) and the opcode's operand word, 4 bytes
// each, copied into the kernel's words; the opcode is then served from the
// copy, which sys_uacc passes while it is
static int sys_pmw[10];
void sys_pmviolation(int op, int *sp, int *returnpc, int *a) {
    int n, i;
    if (!sys_w32()) { sys_pmv(op, sp, returnpc, a, 0); return; }
    n = 8;
    while (n > 0 && !uaccess((int)sp, 4 * n, 0)) --n;
    if (!uaccess((int)returnpc, 8, 0)) { *a = -1; return; }
    sys_pmw[0] = sys_rd4((int)returnpc);
    sys_pmw[1] = sys_rd4((int)returnpc + 4);
    i = 0;
    while (i < 8) { sys_pmw[2 + i] = i < n ? sys_rd4((int)sp + 4 * i) : 0; ++i; }
    // the copy: the operand's two words, then the stack's N
    sys_c32lo = (int)sys_pmw;
    sys_c32hi = (int)(sys_pmw + 2 + n);
    sys_pmv(op, sys_pmw + 2, sys_pmw, a, 1);
    sys_c32lo = 0; sys_c32hi = 0;
}
// COPIED: SP and RETURNPC are the kernel's copies (a 32-bit program's)
static void sys_pmv(int op, int *sp, int *returnpc, int *a, int copied) {
    struct task *t;
    int argc, i;
    int args[8];

    if ((t = sched_current())) ++t->nsyscalls;
    // its arguments are the task's, as a syscall's are. (malloc's and free's
    // are at sp alone, which is in a page of the task's whenever user mode
    // ran to here: the machine looks at it there as it goes)
    i = (int)sp;
    if (mmu_on && !copied && op != C4IX_OP_MALC && op != C4IX_OP_FREE && !UARGS_OK(i)) { *a = -1; return; }

    switch (op) {
    case C4IX_OP_PUTC:
        if ((i = sys_outroom())) { *a = i < 0 ? 0 - 1 : 0; return; }
        *a = sys_write(FD_STDOUT, (char *)sp, 1);
        return;
    case C4IX_OP_PUTS:
        args[0] = sp[0];
        if ((i = ustrlen((char *)args[0])) < 0) { *a = -1; return; }
        if ((i = sys_outroom())) { *a = i < 0 ? 0 - 1 : 0; return; }
        i = ustrlen((char *)args[0]);
        *a = sys_puts((char *)args[0], i);
        return;
    case C4IX_OP_PRTF:
        // returnpc points at the ADJ that follows PRTF; its operand
        // is the pushed-argument count, format string included.
        if (!sys_uacc((int)returnpc, 2 * sizeof(int), 0)) { *a = -1; return; }
        argc = returnpc[1];
        if (argc > 8) argc = 8;
        if (argc < 1 || !sys_uacc((int)sp, argc * sizeof(int), 0)) { *a = -1; return; }
        // c4m reads them as t[-1], t[-2], ... from sp + argc
        i = 0;
        while (i < argc - 1) { args[i] = sp[argc - 2 - i]; ++i; }
        args[7] = sp[argc - 1];
        if ((i = ustrlen((char *)args[7])) < 0) { *a = -1; return; }
        if ((i = sys_outroom())) { *a = i < 0 ? 0 - 1 : 0; return; }
        i = ustrlen((char *)args[7]);
        *a = sys_vprintf(FD_STDOUT, (char *)args[7], i, args, argc - 1);
        return;
    case C4IX_OP_OPEN:
        args[0] = sp[1];
        if (mmu_on && uarg_str(args, 0)) { *a = -1; return; }
        *a = sys_open((char *)args[0], sp[0]);
        return;
    case C4IX_OP_READ:
        args[0] = sp[0]; args[1] = sp[1];
        if (args[0] < 0 || !uaccess(args[1], args[0], 1)) { *a = -1; return; }
        *a = sys_read(sp[2], (char *)args[1], args[0]);
        return;
    case C4IX_OP_CLOS: *a = sys_close(sp[0]); return;
    // Verbatim, not synthesized, but for C4I_TRAPH (host.c task_info).
    // Programs branch on these bits -- C4KE's ps patches its own code
    // differently when C4I_C4 is set -- so the answer is what the machine
    // actually is, as the task sees it.
    case C4IX_OP_INFO: *a = task_info(); return;
    // __c4_usleep(us): SYS_SLEEP's state change, in whole milliseconds
    // rounded up. On the host it would stop every task, not this one.
    case C4IX_OP_USLP:
        *a = 0;
        if (t && sp[0] > 0) {
            t->ck_wake = __time() + (sp[0] + 999) / 1000;
            task_state(t, TS_SLEEPING);
        }
        return;
    // __c4_signal(sig, handler): the task's own handler, as a C4KE
    // program's signal() sets it -- entered the same way, through a trap
    // frame. On the machine it would replace the kernel's.
    case C4IX_OP_SIGH: *a = ck_signal(t, sp[1], sp[0]); return;
    // The same blocks as SYS_SBRK: programs free ualloc'd memory with
    // free(), and what they do not free goes with the task (task.c).
    case C4IX_OP_MALC: *a = task_ualloc(t, sp[0]); return;
    case C4IX_OP_FREE: task_ufree(sp[0]); *a = 0; return;
    // realloc(sp[1], sp[0]), as c4m runs it unprotected: on the same
    // blocks, so the moved block stays the task's (task.c)
    case C4IX_OP_RALC: *a = task_urealloc(t, sp[1], sp[0]); return;
    // install_trap_handler: every trap of every task would go to this
    // one. Only a kernel does that -- C4KE's c4ke.c4r started as a
    // program, say, which then took the machine and wrote through its
    // own failed allocations. It goes as any forbidden opcode does,
    // saying why.
    case C4IX_OP_ITH:
        kprintf("c4ix: task %d tried to install the machine's trap handler"
            " (a kernel run as a program? boot it with c4m), killing it\n",
            t ? t->id : -1);
        task_exit(-1);
        return;
    case C4IX_OP_EXIT:
        kprintf("c4ix: task %d exited via EXIT opcode, status %d\n",
            t ? t->id : -1, sp[0]);
        task_exit(sp[0]);
        return;
    }

    kprintf("c4ix: task %d used forbidden opcode %d, killing it\n",
        t ? t->id : -1, op);
    task_exit(-1);
}
