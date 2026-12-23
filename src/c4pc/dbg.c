/* dbg.c -- the debugger in c4pc: libjs/dbg.js's breakpoints, watchpoints,
 * catches and stepping, and libjs/dbg-server.js's end of the wire
 * (~/gate/plans/plan-debugger.md).
 *
 * Attached (m->dbgp), it takes over machine_run. With nothing set it runs
 * the machine's own loops; with a breakpoint, a watchpoint, a catch or
 * the ring wanted, eng_run_plain_dbg, engine.c's loop compiled a second
 * time with a look before each instruction: a byte of dbg_bpk for pc's
 * 4 KB page, or the byte that says an access or a catch is due
 * (m->dbg_wst), and dbg_at_k only then. Code is never patched. A stop
 * leaves the CPU before the instruction at pc, with STOP_DEBUG; its next
 * run runs that instruction without looking again (dbg_skip), as gdb
 * steps over the breakpoint it stopped at.
 *
 * Watchpoints (plan 2.5, D5) are on physical addresses, a byte a page in
 * wpw (written) and wpr (read); whatever reaches memory on a slow path
 * looks there first (dbg_wacc, dbg_wrange: engine.c's slow loads and
 * stores, the kernel's through the user window, mmu.c's, the block
 * opcodes, dev.c's DMA, accel.h's kit, par.c's atomics), and the debug
 * loops send a watched page's loads and stores there. An access to a
 * watched word is noted with the value before it, per CPU, and the CPU
 * stops at its next look. A catch is one of the machine's halts, or DBG,
 * noted the same way; what it held back is done at the CPU's next run
 * (eng_after). The debug loops keep each CPU's branch ring (m->dbg_ring).
 * A tracepoint (log=1) is a breakpoint or watchpoint whose hits are
 * queued, then sent as O packets (Oc4log;...) from CPU 0's thread.
 *
 * The wire is gdb's framing ($payload#cs, acks until QStartNoAckMode,
 * ^C), the commands dbg-server.js answers, the same replies. It knows no
 * socket: the host hands it bytes (dbg_feed) and it sends through the
 * host's send. Nor does it run the machine: the host's loop asks it
 * whether it may (dbg_running), and tells it why a run stopped
 * (dbg_stopped) or that the machine ended (dbg_exited). While the machine
 * is stopped, everything the client asks is done here at once.
 *
 * Several CPUs stop together (plan section 3.4). On smp.c's round robin
 * a stop ends the round, the others between their quanta, and smp.c keeps
 * the round to go on with. On par.c's threads every CPU shares this state:
 * a CPU that meets a breakpoint takes the lock below, records the stop if
 * it is the first, and asks the others to park at their next slice
 * (par.c dbg_park); CPU 0's thread, which answers the wire, waits until
 * they have (dbg_stopped), reads and sets their registers itself, and has
 * a step run on the CPU's own thread (par_dbg_step).
 *
 * No C library but clib.h's: c4pc.elf links it on the bare PC too.
 */
#include "c4pc.h"
#include "clib.h"

#define DBG_PAGES (1u << 20)               /* a byte a 4 KB page of 32-bit addresses */
#define DBG_PAGE(a) (((uword)(a) >> 12) & (DBG_PAGES - 1))
enum { R_BP = 1, R_PAUSE, R_STEP, R_WATCH, R_CATCH };
static const char *const CATCH_NAMES[DBG_NCATCH] = { "wild", "guard", "tlev", "rom", "dbg" };
/* a client that comes has the machine's halts caught (not DBG: the guest's own debugger's) */
#define DEFAULT_CATCHES ((1 << DBG_C_WILD) | (1 << DBG_C_GUARD) | (1 << DBG_C_TLEV) | (1 << DBG_C_ROM))
static const char *const HOW_NAMES[] = { "", "MSET", "MCPY", "MCMP", "READ (disk DMA)", "disk DMA (block device)", "network DMA",
                                         "a device", "swap in", "accelerator", "atomic" };

typedef struct dbgbp {
  i32 id; word addr; word bpmin; i32 cpu, mode, ignore, task; u32 hits;
  u8 temp, has_cpu, has_mode, has_bpmin, has_task, user, log;   /* user: a task's virtual address (the user loop's) */
} dbgbp;
typedef struct dbgwp {
  i32 id; uword addr; u32 len; int acc;    /* acc: 1 written, 2 read, 3 either */
  i32 cpu, task, ignore; u32 hits; u8 has_cpu, has_task, log;
} dbgwp;
/* an access or a catch noted, for the CPU's next look */
typedef struct dbgpend { int type; i32 wid; int acc; u8 old[8]; int how; word howarg; int catch_k; word addr; } dbgpend;
#define NPEND 8
typedef struct dbgcpu {
  dbgpend pend[NPEND]; int npend;
  int after; word after_a[6];               /* what a catch held back (DBG_AFTER_*) */
  int passing;                              /* ... being done: it does not catch again */
} dbgcpu;
/* a tracepoint's hit, waiting for CPU 0's thread to send it */
typedef struct dbglog {
  i32 id; int cpu; word task; i64 cycle; word pc, wpc; int watch; uword addr; u32 len; int acc;
  u8 old[8], now[8]; int how; word howarg; int nbt; word bt[4];
} dbglog;
#define NLOGQ 256

struct dbgst {
  u8 *bpk, *bpu;                            /* physical (kernel, no MMU), and user, page tables */
  u8 *wpw, *wpr;                            /* the watched pages: written, read */
  int has_task; word task_cur, task_off;    /* qC4.TaskAt: where the running task's id is */
  dbgbp *bp; int nbp, cap; i32 next_id;
  dbgwp *wp; int nwp, wcap;
  int catches, ring_on;
  dbgcpu *cpus_d;                           /* per CPU, by cpu_id */
  dbglog logq[NLOGQ]; int nlog; u32 lost;
  machine *m0; machine **cpus; int ncpu;
  int st_has, st_reason, st_cpu; i32 st_id; word st_pc; i64 st_cycle;
  uword st_addr; u32 st_len; int st_acc; u8 st_old[8], st_new[8]; word st_wpc; int st_how; word st_howarg; int st_catch;
  volatile int lock;                        /* the breakpoints, watchpoints, logs and the stop, on par.c's threads */
  int nlate;                                /* CPUs that did not park at the last stop */
  /* the wire */
  char *in; u32 in_len, in_cap;
  char *out; u32 out_len, out_cap;         /* the reply being made */
  int acks, running, pending, pause_req, ended, cpu;
  char last[512];                           /* the stop '?' answers with */
  void (*send)(void *ctx, const char *s, u32 n); void *ctx;
  const char *path; word code, data;
};

static void lock(dbgst *d) { while (__atomic_exchange_n(&d->lock, 1, __ATOMIC_ACQUIRE)) while (__atomic_load_n(&d->lock, __ATOMIC_RELAXED)) ; }
static void unlock(dbgst *d) { __atomic_store_n(&d->lock, 0, __ATOMIC_RELEASE); }
static dbgcpu *cpu_of(dbgst *d, machine *m) { int k = m->cpu_id; return &d->cpus_d[k >= 0 && k < d->ncpu ? k : 0]; }

/* ---------------------------------------------------------------- */
/* breakpoints */

static void page_mark(dbgst *d, uword page, int user) {
  u8 any = 0;
  for (int k = 0; k < d->nbp; k++) if (d->bp[k].user == user && DBG_PAGE(d->bp[k].addr) == page) { any = 1; break; }
  (user ? d->bpu : d->bpk)[page] = any;
}
static i32 bp_add(dbgst *d, dbgbp b) {
  if (d->nbp == d->cap) { d->cap = d->cap ? 2 * d->cap : 16; d->bp = xrealloc(d->bp, (size_t)d->cap * sizeof *d->bp); }
  b.id = d->next_id++;
  b.hits = 0;
  d->bp[d->nbp++] = b;
  (b.user ? d->bpu : d->bpk)[DBG_PAGE(b.addr)] = 1;
  return b.id;
}
static int bp_del(dbgst *d, i32 id) {
  for (int k = 0; k < d->nbp; k++) if (d->bp[k].id == id) {
    uword page = DBG_PAGE(d->bp[k].addr);
    int user = d->bp[k].user;
    d->bp[k] = d->bp[--d->nbp];
    page_mark(d, page, user);
    return 1;
  }
  return 0;
}

/* a word as CPU m sees it in kernel mode: its own CPU-local window, else memory */
static word kword(machine *m, word x) {
  if (m->smp && x >= LOCAL_BASE && x < LOCAL_END && (x & (WB - 1)) == 0) return m->local[(x - LOCAL_BASE) >> WSH];
  return x >= 0 && (uword)x + WB <= m->dv->size ? m->dv->w[(uword)x >> WSH] : 0;
}
/* the id of the task CPU m runs (qC4.TaskAt), -1 if none is known */
static word task_id(dbgst *d, machine *m) {
  if (!d->has_task) return -1;
  word t = kword(m, d->task_cur);
  return t ? kword(m, t + d->task_off) : -1;
}
/* a word at va as CPU m sees it now: through its page tables in user
 * mode; 0 in *ok where nothing is (dbg.js vword) */
static word vword(machine *m, word va, int *ok) {
  *ok = 0;
  if (m->mode && m->mmu && m->mmu->on) {
    i64 w = pte_word(m, (u32)m->mmu->ptbr, (u32)va);
    word pte = w < 0 ? 0 : m->w[w];
    if (!(pte & 1)) return 0;
    uword pa = ((uword)pte & ~(uword)4095) + ((uword)va & 4095);
    if (pa + WB > m->size || (pa & (WB - 1))) return 0;
    *ok = 1;
    return m->w[pa >> WSH];
  }
  if ((va & (WB - 1)) || va < 0 || (uword)va + WB > m->size) return 0;
  *ok = 1;
  return kword(m, va);
}

/* ---------------------------------------------------------------- */
/* watchpoints */

static dbgwp *wp_find(dbgst *d, i32 id) { for (int k = 0; k < d->nwp; k++) if (d->wp[k].id == id) return &d->wp[k]; return 0; }
/* the page tables from the watchpoints, and each CPU told: its slow paths
 * look while it has one of a kind, and its MMU forgets what it had cached,
 * so a watched frame takes the slow way (dbg.js wmark) */
static void wmark(dbgst *d) {
  memset(d->wpw, 0, DBG_PAGES); memset(d->wpr, 0, DBG_PAGES);
  int any_w = 0, any_r = 0;
  for (int k = 0; k < d->nwp; k++) {
    dbgwp *w = &d->wp[k];
    for (uword p = w->addr >> 12, e = (w->addr + w->len - 1) >> 12; p <= e && p < DBG_PAGES; p++) {
      if (w->acc & 1) d->wpw[p] = 1;
      if (w->acc & 2) d->wpr[p] = 1;
    }
    any_w |= (w->acc & 1) != 0; any_r |= (w->acc & 2) != 0;
  }
  for (int k = 0; k < d->ncpu; k++) {
    machine *m = d->cpus[k];
    m->dbg_wpw = any_w ? d->wpw : 0; m->dbg_wpr = any_r ? d->wpr : 0;
    if (m->mmu) mmu_forget(m->mmu);
  }
}
static i32 wp_add(dbgst *d, dbgwp w) {
  if (d->nwp == d->wcap) { d->wcap = d->wcap ? 2 * d->wcap : 8; d->wp = xrealloc(d->wp, (size_t)d->wcap * sizeof *d->wp); }
  w.id = d->next_id++;
  w.hits = 0;
  if (!w.len) w.len = WB;
  if (w.len > (1u << 20)) w.len = 1u << 20;
  lock(d);
  d->wp[d->nwp++] = w;
  unlock(d);
  wmark(d);
  return w.id;
}
static int wp_del(dbgst *d, i32 id) {
  for (int k = 0; k < d->nwp; k++) if (d->wp[k].id == id) {
    lock(d);
    d->wp[k] = d->wp[--d->nwp];
    unlock(d);
    wmark(d);
    return 1;
  }
  return 0;
}
/* up to 8 bytes of w as memory holds them now */
static void wval(dbgst *d, dbgwp *w, u8 *out) {
  u32 n = w->len < 8 ? w->len : 8;
  for (u32 i = 0; i < n; i++) out[i] = w->addr + i < d->m0->size ? d->m0->u8[w->addr + i] : 0;
}
static void wcheck(machine *m, uword pa, uword n, int acc, int how) {
  dbgst *d = m->dbgp;
  dbgcpu *c = cpu_of(d, m);
  lock(d);
  for (int k = 0; k < d->nwp; k++) {
    dbgwp *w = &d->wp[k];
    if (!(w->acc & acc) || pa >= w->addr + w->len || pa + n <= w->addr) continue;
    if (w->has_cpu && m->cpu_id != w->cpu) continue;
    if (w->has_task && task_id(d, m) != w->task) continue;
    int seen = 0;
    for (int j = 0; j < c->npend; j++) if (c->pend[j].type == R_WATCH && c->pend[j].wid == w->id) { seen = 1; break; }
    if (seen) continue;                     /* once an instruction */
    w->hits++;
    if (w->ignore > 0) { w->ignore--; continue; }
    if (c->npend == NPEND) break;
    dbgpend *p = &c->pend[c->npend++];
    memset(p, 0, sizeof *p);
    p->type = R_WATCH; p->wid = w->id; p->acc = acc; wval(d, w, p->old);
    p->how = m->dbg_how ? m->dbg_how : how; p->howarg = m->dbg_how ? m->dbg_howarg : 0;
    m->dbg_wst = 1;
  }
  unlock(d);
}
void dbg_wacc(machine *m, uword pa, u32 n, int acc, int how) {
  const u8 *t = acc == 1 ? m->dbg_wpw : m->dbg_wpr;
  if (!t || (!t[DBG_PAGE(pa)] && !t[DBG_PAGE(pa + n - 1)])) return;
  wcheck(m, pa, n, acc, how);
}
void dbg_wrange(machine *m, uword pa, uword n, int acc, int how) {
  const u8 *t = acc == 1 ? m->dbg_wpw : m->dbg_wpr;
  if (!t || !n) return;
  for (uword p = pa >> 12, e = (pa + n - 1) >> 12; p <= e && p < DBG_PAGES; p++) if (t[p]) { wcheck(m, pa, n, acc, how); return; }
}

/* ---------------------------------------------------------------- */
/* catches */

int dbg_catching(machine *m, int what) {
  dbgst *d = m->dbgp;
  return d && (d->catches >> what & 1) && !cpu_of(d, m)->passing;
}
void dbg_caught(machine *m, int what, word addr, int after, const word *args, int nargs) {
  dbgst *d = m->dbgp;
  dbgcpu *c = cpu_of(d, m);
  if (c->npend < NPEND) {
    dbgpend *p = &c->pend[c->npend++];
    memset(p, 0, sizeof *p);
    p->type = R_CATCH; p->catch_k = what; p->addr = addr;
  }
  if (after) { c->after = after; for (int k = 0; k < nargs && k < 6; k++) c->after_a[k] = args[k]; }
  m->dbg_wst = 1;
}

/* ---------------------------------------------------------------- */
/* the tracepoints' log */

static void log_add(dbgst *d, machine *m, i32 id, word pc, word bp, i64 cycle, word wpc, dbgwp *w, dbgpend *p, const u8 *now) {
  if (d->nlog == NLOGQ) { d->lost++; return; }
  dbglog *l = &d->logq[d->nlog++];
  memset(l, 0, sizeof *l);
  l->id = id; l->cpu = m->cpu_id; l->task = task_id(d, m); l->cycle = cycle; l->pc = pc; l->wpc = wpc;
  if (w) {
    l->watch = 1; l->addr = w->addr; l->len = w->len; l->acc = p->acc;
    memcpy(l->old, p->old, 8); memcpy(l->now, now, 8); l->how = p->how; l->howarg = p->howarg;
  }
  /* the return addresses of up to four frames (dbg.js bt) */
  for (int k = 0; k < 4 && bp; k++) {
    int ok1, ok2;
    word ret = vword(m, bp + WB, &ok1), nbp = vword(m, bp, &ok2);
    if (!ok1) break;
    l->bt[l->nbt++] = ret;
    if (!ok2 || (uword)nbp <= (uword)bp) break;
    bp = nbp;
  }
}

/* ---------------------------------------------------------------- */
/* the looks */

/* The accesses and catches noted since this CPU's last look: 1 to stop.
 * A tracepoint's are logged. ipc: where the last instruction began */
static int fire(machine *m, word pc, word bp, i64 cycle, word ipc) {
  dbgst *d = m->dbgp;
  dbgcpu *c = cpu_of(d, m);
  m->dbg_wst = 0;
  int stop = 0;
  lock(d);
  for (int k = 0; k < c->npend; k++) {
    dbgpend *p = &c->pend[k];
    if (p->type == R_WATCH) {
      dbgwp *w = wp_find(d, p->wid);
      if (!w) continue;
      u8 now[8] = { 0 };
      wval(d, w, now);
      if (w->log) { log_add(d, m, w->id, pc, bp, cycle, ipc, w, p, now); continue; }
      if (!d->st_has) {
        d->st_has = 1; d->st_reason = R_WATCH; d->st_cpu = m->cpu_id; d->st_id = w->id; d->st_pc = pc; d->st_cycle = cycle;
        d->st_addr = w->addr; d->st_len = w->len; d->st_acc = p->acc; memcpy(d->st_old, p->old, 8); memcpy(d->st_new, now, 8);
        d->st_wpc = ipc; d->st_how = p->how; d->st_howarg = p->howarg;
      }
      stop = 1;
    } else {
      if (!d->st_has) {
        d->st_has = 1; d->st_reason = R_CATCH; d->st_cpu = m->cpu_id; d->st_id = 0; d->st_pc = pc; d->st_cycle = cycle;
        d->st_catch = p->catch_k; d->st_addr = (uword)p->addr; d->st_wpc = ipc;
      }
      stop = 1;
    }
  }
  c->npend = 0;
  unlock(d);
  return stop;
}

/* the loop's look, on a page with a breakpoint or with an access or a
 * catch due: 1 to stop before pc. The loop's registers come as arguments:
 * m's own are as of its last SAVE */
static int dbg_at(machine *m, word pc, word sp, word bp, word a, i64 cycle, int user, word ipc) {
  dbgst *d = m->dbgp;
  (void)sp; (void)a;
  if (m->dbg_wst && fire(m, pc, bp, cycle, ipc)) return 1;
  if (m->dbg_skip_on && m->dbg_skip == pc) { m->dbg_skip_on = 0; return 0; }
  int stop = 0;
  lock(d);
  for (int k = 0; k < d->nbp; k++) {
    dbgbp *b = &d->bp[k];
    if (b->addr != pc || b->user != user) continue;
    if (b->has_task && task_id(d, m) != b->task) continue;
    if (b->has_cpu && m->cpu_id != b->cpu) continue;
    if (b->has_mode && m->mode != b->mode) continue;
    if (b->has_bpmin && (uword)bp < (uword)b->bpmin) continue;
    b->hits++;
    if (b->ignore > 0) { b->ignore--; continue; }
    if (b->log) { log_add(d, m, b->id, pc, bp, cycle, ipc, 0, 0, 0); continue; }
    /* the first CPU's stop is the one told (another may meet one before it parks) */
    if (!d->st_has) { d->st_has = 1; d->st_reason = R_BP; d->st_cpu = m->cpu_id; d->st_id = b->id; d->st_pc = pc; d->st_cycle = cycle; }
    m->dbg_skip = pc; m->dbg_skip_on = 1;
    if (b->temp) bp_del(d, b->id);
    stop = 1;
    break;
  }
  unlock(d);
  return stop;
}
int dbg_at_k(machine *m, word pc, word sp, word bp, word a, i64 cycle, word ipc) { return dbg_at(m, pc, sp, bp, a, cycle, 0, ipc); }
int dbg_at_u(machine *m, word pc, word sp, word bp, word a, i64 cycle, word ipc) { return dbg_at(m, pc, sp, bp, a, cycle, 1, ipc); }

static void drain_logs(dbgst *d);

/* machine_run's, attached: the loops with looks while anything is set.
 * What a catch held back first, once its stop has been made */
int dbg_run(machine *m, i64 max_cycles) {
  dbgst *d = m->dbgp;
  dbgcpu *c = cpu_of(d, m);
  if (c->after && !c->npend) {
    int kind = c->after;
    c->after = 0;
    c->passing = 1;
    int s = eng_after(m, kind, c->after_a);
    c->passing = 0;
    if (m->dv->halted) s = STOP_HALT;
    if (s != STOP_BUDGET) return s;
  }
  if (m == d->m0 && d->nlog) drain_logs(d);
  if (!d->nbp && !d->nwp && !d->catches && !d->ring_on)
    return m->mmu && m->mmu->on ? mmu_run(m->mmu, max_cycles) : eng_run_plain(m, max_cycles);
  return m->mmu && m->mmu->on ? mmu_run_dbg(m->mmu, max_cycles) : eng_run_plain_dbg(m, max_cycles);
}

/* one instruction on CPU m, on the thread that runs it */
int dbg_step_cpu(machine *m) {
  m->dbg_skip = m->pc; m->dbg_skip_on = 1;
  int s = dbg_run(m, 1);
  m->dbg_skip_on = 0;
  return s;
}
void dbg_resume_cpu(machine *m) { m->dbg_skip = m->pc; m->dbg_skip_on = 1; }

static int on_threads(dbgst *d) { return d->m0->smp && d->m0->smp->par; }

/* One instruction on CPU m, the others still: its STOP, or -1 with the
 * reason in *why. A CPU that parks (CWAI) or sleeps (USLP) in it is woken
 * at once: CWAI's caller looks again, and a sleep ends early, as an IPI
 * ends one (dbg.js step) */
static int dbg_step(dbgst *d, machine *m, const char **why) {
  d->st_has = 0;
  if (on_threads(d) && m != d->m0) {
    int res = 0, e = par_dbg_step(d->m0->smp, m->cpu_id, &res);
    if (e == -1) { *why = "E.that CPU has not stopped"; return -1; }
    if (e == -2) { *why = "E.that CPU is not running (halted, off or parked)"; return -1; }
    if (e) { *why = "E.that CPU did not answer"; return -1; }
    return res;
  }
  if (m->smp && m->cpu_state != CPU_RUN) { *why = "E.that CPU is not running (halted, off or parked)"; return -1; }
  int s = dbg_step_cpu(m);
  if (m->smp && !m->smp->par && s == STOP_SLEEP) { m->dv->sleep_ms -= m->dv->nap_ms; m->dv->nap_ms = 0; }
  if (on_threads(d) && s == STOP_PARK) par_dbg_unpark0(d->m0->smp);
  return s;
}
static void dbg_resume(dbgst *d) {
  for (int k = 0; k < d->ncpu; k++) dbg_resume_cpu(d->cpus[k]);
  d->st_has = 0;
  if (on_threads(d)) par_dbg_go(d->m0->smp);
}

dbgst *dbg_attach(machine *m, void (*send)(void *, const char *, u32), void *ctx, int wait, const char *path) {
  dbgst *d = xmalloc(sizeof *d);
  memset(d, 0, sizeof *d);
  d->bpk = xmalloc(DBG_PAGES); memset(d->bpk, 0, DBG_PAGES);
  d->bpu = xmalloc(DBG_PAGES); memset(d->bpu, 0, DBG_PAGES);
  d->wpw = xmalloc(DBG_PAGES); memset(d->wpw, 0, DBG_PAGES);
  d->wpr = xmalloc(DBG_PAGES); memset(d->wpr, 0, DBG_PAGES);
  d->next_id = 1;
  d->m0 = m;
  if (m->smp) { d->cpus = m->smp->cpu; d->ncpu = m->smp->n; }
  else { d->cpus = xmalloc(sizeof *d->cpus); d->cpus[0] = m; d->ncpu = 1; }
  d->cpus_d = xmalloc((size_t)d->ncpu * sizeof *d->cpus_d);
  memset(d->cpus_d, 0, (size_t)d->ncpu * sizeof *d->cpus_d);
  for (int k = 0; k < d->ncpu; k++) {
    machine *x = d->cpus[k];
    x->dbgp = d; x->dbg_bpk = d->bpk; x->dbg_bpu = d->bpu; x->dbg_skip_on = 0;
    x->dbg_wpw = x->dbg_wpr = 0; x->dbg_wtw = d->wpw; x->dbg_wtr = d->wpr; x->dbg_wst = 0; x->dbg_how = 0;
    x->dbg_ring = xmalloc(DBG_RING * sizeof *x->dbg_ring);
    memset(x->dbg_ring, 0, DBG_RING * sizeof *x->dbg_ring);
  }
  d->send = send; d->ctx = ctx;
  d->acks = 1;
  d->running = !wait;
  if (wait) guest_pause(m, 1);
  if (wait) memcpy(d->last, "S05", 4);
  d->path = path; d->code = (word)m->dv->img_code; d->data = (word)m->dv->img_data;
  return d;
}

/* ---------------------------------------------------------------- */
/* the wire */

static const char HX[] = "0123456789abcdef";
static void out_c(dbgst *d, char c) {
  if (d->out_len + 1 >= d->out_cap) { d->out_cap = d->out_cap ? 2 * d->out_cap : 256; d->out = xrealloc(d->out, d->out_cap); }
  d->out[d->out_len++] = c;
}
static void out_s(dbgst *d, const char *s) { while (*s) out_c(d, *s++); }
static void out_x(dbgst *d, unsigned long long v) {   /* hex, no leading zeros */
  char t[20]; int n = 0;
  do { t[n++] = HX[v & 15]; v >>= 4; } while (v);
  while (n) out_c(d, t[--n]);
}
static void out_le(dbgst *d, unsigned long long v, int bytes) {   /* gdb's register order: bytes low first */
  for (int k = 0; k < bytes; k++) { out_c(d, HX[(v >> 4) & 15]); out_c(d, HX[v & 15]); v >>= 8; }
}
static void out_byte(dbgst *d, u8 b) { out_c(d, HX[b >> 4]); out_c(d, HX[b & 15]); }
static void out_bytes(dbgst *d, const u8 *b, u32 n) { for (u32 k = 0; k < n; k++) out_byte(d, b[k]); }
/* an address, as dbg-server.js's hex: 32 bits on the 32-bit machine */
static void out_a(dbgst *d, uword v) { out_x(d, WB == 4 ? (u32)v : (unsigned long long)v); }

/* the reply in d->out, framed and sent */
static void send_out(dbgst *d) {
  u8 sum = 0;
  for (u32 k = 0; k < d->out_len; k++) sum = (u8)(sum + (u8)d->out[k]);
  char t[4] = { '#', HX[sum >> 4], HX[sum & 15], 0 };
  d->send(d->ctx, "$", 1);
  d->send(d->ctx, d->out, d->out_len);
  d->send(d->ctx, t, 3);
  d->out_len = 0;
}
static void reply(dbgst *d, const char *s) { d->out_len = 0; out_s(d, s); send_out(d); }

static int hexd(int c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }
static unsigned long long hexv(const char **p) {
  unsigned long long v = 0; int h;
  while ((h = hexd(**p)) >= 0) { v = v * 16 + (unsigned)h; (*p)++; }
  return v;
}
static int starts(const char *p, const char *s) { return !strncmp(p, s, strlen(s)); }

static machine *cur(dbgst *d) { return d->cpus[d->cpu < d->ncpu ? d->cpu : 0]; }

/* what wrote: its name, as dbg.js howText, hex for the wire */
static void out_how(dbgst *d, int how, word arg) {
  char t[64];
  if (how == DBG_HOW_ACCEL) {
    const char *a = "accelerator ";
    int n = 0;
    while (a[n]) { t[n] = a[n]; n++; }
    accel_op_name(arg, t + n, (int)sizeof t - n);
  } else {
    const char *s = how >= 0 && how < (int)(sizeof HOW_NAMES / sizeof HOW_NAMES[0]) ? HOW_NAMES[how] : "";
    int n = 0;
    while (s[n] && n < (int)sizeof t - 1) { t[n] = s[n]; n++; }
    t[n] = 0;
  }
  for (const char *s = t; *s; s++) out_byte(d, (u8)*s);
}
/* a watchpoint's fields, after the stop's own (dbg-server.js whatText) */
static void out_watch(dbgst *d, uword addr, u32 len, int acc, word wpc, const u8 *old, const u8 *now, int how, word howarg) {
  u32 n = len < 8 ? len : 8;
  out_s(d, "addr:"); out_a(d, addr); out_s(d, ";len:"); out_x(d, len); out_s(d, acc == 2 ? ";acc:r;wpc:" : ";acc:w;wpc:");
  out_a(d, (uword)wpc); out_s(d, ";old:"); out_bytes(d, old, n); out_s(d, ";new:"); out_bytes(d, now, n); out_c(d, ';');
  if (how) { out_s(d, "how:"); out_how(d, how, howarg); out_c(d, ';'); }
}
static void save_last(dbgst *d) {
  u32 n = d->out_len < sizeof d->last - 1 ? d->out_len : (u32)sizeof d->last - 1;
  memcpy(d->last, d->out, n); d->last[n] = 0;
}
/* the stop reply: T05 with c4's fields, as dbg-server.js makes it */
static void stop_text(dbgst *d, int reason, int cpu, i32 id, i64 cycle) {
  d->out_len = 0;
  out_s(d, reason == R_PAUSE ? "T02thread:" : "T05thread:"); out_x(d, (unsigned)cpu + 1);
  out_s(d, reason == R_BP ? ";reason:bp;" : reason == R_PAUSE ? ";reason:pause;" : reason == R_WATCH ? ";reason:watch;" :
           reason == R_CATCH ? ";reason:catch;" : ";reason:step;");
  if (id) { out_s(d, "id:"); out_x(d, (u32)id); out_c(d, ';'); }
  out_s(d, "cycle:"); out_x(d, (unsigned long long)(cycle < 0 ? 0 : cycle)); out_c(d, ';');
  save_last(d);
}
/* ... the recorded stop's, with a watchpoint's or a catch's fields */
static void stop_text_st(dbgst *d) {
  stop_text(d, d->st_reason, d->st_cpu, d->st_id, d->st_cycle);
  if (d->st_reason == R_WATCH) out_watch(d, d->st_addr, d->st_len, d->st_acc, d->st_wpc, d->st_old, d->st_new, d->st_how, d->st_howarg);
  else if (d->st_reason == R_CATCH) {
    out_s(d, "catch:"); out_s(d, CATCH_NAMES[d->st_catch]); out_s(d, ";addr:"); out_a(d, d->st_addr);
    out_s(d, ";wpc:"); out_a(d, (uword)d->st_wpc); out_c(d, ';');
  }
  save_last(d);
}
/* the log's hits, as O packets (dbg-server.js logText), from CPU 0's thread */
static void drain_logs(dbgst *d) {
  lock(d);
  int n = d->nlog;
  static dbglog q[NLOGQ];
  memcpy(q, d->logq, (size_t)n * sizeof *q);
  d->nlog = 0;
  unlock(d);
  for (int k = 0; k < n; k++) {
    dbglog *l = &q[k];
    d->out_len = 0;
    out_s(d, "Oc4log;id:"); out_x(d, (u32)l->id); out_s(d, ";cpu:"); out_x(d, (u32)l->cpu);
    out_s(d, ";task:"); out_x(d, (u32)(i32)l->task); out_s(d, ";cycle:"); out_x(d, (unsigned long long)l->cycle);
    out_s(d, ";pc:"); out_a(d, (uword)l->pc); out_c(d, ';');
    if (l->watch) out_watch(d, l->addr, l->len, l->acc, l->wpc, l->old, l->now, l->how, l->howarg);
    out_s(d, "bt:");
    for (int j = 0; j < l->nbt; j++) { if (j) out_c(d, ','); out_a(d, (uword)l->bt[j]); }
    out_c(d, ';');
    send_out(d);
  }
}

int dbg_running(dbgst *d) { return d->running; }
int dbg_pause_req(dbgst *d) { return d->pause_req; }

/* the host's loop: a run ended with STOP_DEBUG (pause 0), or it saw
 * dbg_pause_req between runs (pause 1) */
/* Every CPU stopped with it first: on threads a pause may find another
 * CPU's breakpoint met meanwhile, and says that */
void dbg_stopped(dbgst *d, int pause) {
  (void)pause;
  if (on_threads(d)) { int late[4]; d->nlate = par_dbg_stop_all(d->m0->smp, late, 4); }
  if (d->nlog) drain_logs(d);
  if (!d->st_has) stop_text(d, R_PAUSE, d->cpu, 0, cur(d)->cycle);
  else { d->cpu = d->st_cpu; stop_text_st(d); }
  d->pause_req = 0;
  d->running = 0;
  guest_pause(d->m0, 1);
  if (d->pending) { d->pending = 0; send_out(d); }
}
void dbg_exited(dbgst *d, int status) {
  if (d->nlog) drain_logs(d);
  d->out_len = 0;
  out_c(d, 'W'); out_byte(d, (u8)status);
  memcpy(d->last, d->out, d->out_len); d->last[d->out_len] = 0;
  d->ended = 1;
  d->running = 0;
  if (d->pending) { d->pending = 0; send_out(d); }
  d->out_len = 0;
}
/* a client came: acks again, as gdb begins */
void dbg_client_new(dbgst *d) { d->acks = 1; d->in_len = 0; }
/* the breakpoints, watchpoints, catches and the ring off */
static void clear_all(dbgst *d) {
  lock(d);
  d->nbp = 0;
  memset(d->bpk, 0, DBG_PAGES);
  memset(d->bpu, 0, DBG_PAGES);
  d->nwp = 0;
  d->catches = 0; d->ring_on = 0;
  unlock(d);
  wmark(d);
}
/* the client gone: what it set goes, and the machine runs on */
void dbg_client_gone(dbgst *d) {
  clear_all(d);
  d->pending = 0;
  if (!d->running && !d->ended) { guest_pause(d->m0, 0); dbg_resume(d); d->running = 1; }
}

/* going on: the pause's ms are not the machine's (dev.c guest_pause) */
static void resume_all(dbgst *d) { guest_pause(d->m0, 0); dbg_resume(d); d->running = 1; }

/* qC4.Break:ADDR[;cpu=N;mode=N;bpmin=X;ignore=N;temp=1;log=1] */
static int parse_break(const char *p, dbgbp *b) {
  memset(b, 0, sizeof *b);
  b->addr = (word)hexv(&p);
  while (*p == ';') {
    p++;
    const char *k = p;
    while (*p && *p != '=') p++;
    if (*p != '=') return 0;
    p++;
    unsigned long long v = hexv(&p);
    if (starts(k, "cpu=")) { b->has_cpu = 1; b->cpu = (i32)v; }
    else if (starts(k, "mode=")) { b->has_mode = 1; b->mode = (i32)v; }
    else if (starts(k, "bpmin=")) { b->has_bpmin = 1; b->bpmin = (word)v; }
    else if (starts(k, "ignore=")) b->ignore = (i32)v;
    else if (starts(k, "temp=")) b->temp = v != 0;
    else if (starts(k, "space=")) b->user = v != 0;
    else if (starts(k, "task=")) { b->has_task = 1; b->task = (i32)v; }
    else if (starts(k, "log=")) b->log = v != 0;
    else return 0;
  }
  return *p == 0;
}
/* qC4.Watch:ADDR,LEN,KIND[;cpu=N;task=N;ignore=N;log=1] */
static int parse_watch(const char *p, dbgwp *w) {
  memset(w, 0, sizeof *w);
  w->addr = (uword)hexv(&p);
  if (*p++ != ',') return 0;
  w->len = (u32)hexv(&p);
  if (*p++ != ',') return 0;
  if (*p == 'w') w->acc = 1; else if (*p == 'r') w->acc = 2; else if (*p == 'a') w->acc = 3; else return 0;
  p++;
  while (*p == ';') {
    p++;
    const char *k = p;
    while (*p && *p != '=') p++;
    if (*p != '=') return 0;
    p++;
    unsigned long long v = hexv(&p);
    if (starts(k, "cpu=")) { w->has_cpu = 1; w->cpu = (i32)v; }
    else if (starts(k, "task=")) { w->has_task = 1; w->task = (i32)v; }
    else if (starts(k, "ignore=")) w->ignore = (i32)v;
    else if (starts(k, "log=")) w->log = v != 0;
    else return 0;
  }
  return *p == 0;
}

enum { NREGS = 12 };
static void regs_out(dbgst *d, machine *m, int which) {   /* -1: all, as 'g' */
  unsigned long long v[NREGS] = { (uword)m->pc, (uword)m->sp, (uword)m->bp, (uword)m->a, (uword)m->mode, (unsigned)m->cpu_id,
                              (unsigned long long)m->cycle, (uword)m->trap_handler, (uword)m->cycle_interval,
                              m->mmu && m->mmu->on ? (uword)m->mmu->ptbr : 0, m->udir, (uword)task_id(d, m) };
  for (int k = 0; k < NREGS; k++) if (which < 0 || which == k) out_le(d, v[k], k == 6 ? 8 : WB);
}

static void packet(dbgst *d, char *p) {
  machine *m0 = d->m0;
  d->out_len = 0;
  if (!strcmp(p, "?")) {
    /* of a running machine: it stops, as gdb's attach does; the reply is the stop */
    if (d->running) { d->pending = 1; d->pause_req = 1; return; }
    reply(d, d->last[0] ? d->last : "S05"); return;
  }
  /* a client beginning: what one before it set goes (on a socket its going
   * did that already; on a serial line, as c4pc.elf's, nothing says one
   * went: pc.c), and the machine's halts are caught for it */
  if (starts(p, "qSupported")) { clear_all(d); d->catches = DEFAULT_CATCHES; reply(d, "PacketSize=4000;QStartNoAckMode+;qC4+"); return; }
  if (!strcmp(p, "QStartNoAckMode")) { reply(d, "OK"); d->acks = 0; return; }
  if (!strcmp(p, "qfThreadInfo")) {
    out_c(d, 'm');
    for (int k = 0; k < d->ncpu; k++) { if (k) out_c(d, ','); out_x(d, (unsigned)k + 1); }
    send_out(d); return;
  }
  if (!strcmp(p, "qsThreadInfo")) { reply(d, "l"); return; }
  if (!strcmp(p, "qC")) { out_s(d, "QC"); out_x(d, (unsigned)d->cpu + 1); send_out(d); return; }
  if (p[0] == 'H') {
    const char *q = p + 2; unsigned long long t = hexv(&q);
    if (t > 0 && t <= (unsigned)d->ncpu) d->cpu = (int)t - 1;
    reply(d, "OK"); return;
  }
  if (!strcmp(p, "qC4.Info")) {
    out_s(d, "engine:c4pc;word:"); out_x(d, WB); out_s(d, ";cpus:"); out_x(d, (unsigned)d->ncpu);
    out_s(d, ";mmu:"); out_x(d, m0->mmu && m0->mmu->on ? 1 : 0); out_s(d, ";loops:1;");
    send_out(d); return;
  }
  if (!strcmp(p, "qC4.Regs")) { reply(d, "pc,sp,bp,a,mode,cpu,cycle,traph,interval,ptbr,udir,task"); return; }
  /* each CPU's state: run, wait (parked in CWAI), sleep (USLP), halt, off; busy: not parked */
  if (!strcmp(p, "qC4.Cpus")) {
    static const char *const nm[] = { "off", "run", "wait", "halt", "busy" };
    for (int k = 0; k < d->ncpu; k++) {
      machine *x = d->cpus[k];
      if (k) out_c(d, ',');
      if (on_threads(d) && k) out_s(d, nm[par_dbg_state(x->smp, k)]);
      else if (!x->smp) out_s(d, "run");
      else out_s(d, x->cpu_state == CPU_RUN ? "run" : x->cpu_state == CPU_WAIT ? "wait" : x->cpu_state == CPU_SLEEP ? "sleep" :
                    x->cpu_state == CPU_HALT ? "halt" : "off");
    }
    send_out(d); return;
  }
  if (starts(p, "qC4.TaskAt:")) {
    const char *q = p + 11;
    d->task_cur = (word)hexv(&q); if (*q == ',') q++; d->task_off = (word)hexv(&q);
    d->has_task = 1;
    reply(d, "OK"); return;
  }
  /* memory through a page directory: qC4.Vm:DIR,ADDR,LEN, "--" a byte not there */
  if (starts(p, "qC4.Vm:")) {
    const char *q = p + 7;
    u32 dir = (u32)hexv(&q); if (*q == ',') q++;
    u32 a = (u32)hexv(&q); if (*q == ',') q++;
    unsigned long long n = hexv(&q); if (n > 0x8000) n = 0x8000;
    for (unsigned long long k = 0; k < n; k++) {
      u32 va = a + (u32)k;
      i64 w = pte_word(m0, dir, va);
      word pte = w < 0 ? 0 : m0->w[w];
      uword pa = ((uword)pte & ~(uword)4095) + (va & 4095);
      if ((pte & 1) && pa < m0->size) out_byte(d, m0->u8[pa]); else out_s(d, "--");
    }
    send_out(d); return;
  }
  /* a virtual address's physical one through a directory: qC4.Phys:DIR,ADDR, or E01 */
  if (starts(p, "qC4.Phys:")) {
    const char *q = p + 9;
    u32 dir = (u32)hexv(&q); if (*q == ',') q++;
    u32 va = (u32)hexv(&q);
    i64 w = pte_word(m0, dir, va);
    word pte = w < 0 ? 0 : m0->w[w];
    if (!(pte & 1)) { reply(d, "E01"); return; }
    out_a(d, ((uword)pte & ~(uword)4095) + (va & 4095)); send_out(d); return;
  }
  if (!strcmp(p, "qC4.Image")) {
    if (!d->path) { reply(d, "E01"); return; }
    out_s(d, "path:"); for (const char *s = d->path; *s; s++) out_byte(d, (u8)*s);
    out_s(d, ";code:"); out_x(d, (uword)d->code); out_s(d, ";data:"); out_x(d, (uword)d->data); out_c(d, ';');
    send_out(d); return;
  }
  if (!strcmp(p, "qC4.Breaks")) {
    if (!d->nbp) { reply(d, "l"); return; }
    for (int k = 0; k < d->nbp; k++) {
      if (k) out_c(d, ';');
      out_x(d, (u32)d->bp[k].id); out_c(d, ','); out_x(d, (uword)d->bp[k].addr); out_c(d, ','); out_x(d, d->bp[k].hits);
    }
    send_out(d); return;
  }
  if (starts(p, "qC4.Break:")) {
    dbgbp b;
    if (!parse_break(p + 10, &b)) { reply(d, "E.no such condition"); return; }
    out_x(d, (u32)bp_add(d, b)); send_out(d); return;
  }
  if (starts(p, "qC4.Delete:")) { const char *q = p + 11; i32 id = (i32)hexv(&q); reply(d, bp_del(d, id) || wp_del(d, id) ? "OK" : "E02"); return; }
  /* watchpoints, on physical addresses */
  if (starts(p, "qC4.Watch:")) {
    dbgwp w;
    if (!parse_watch(p + 10, &w)) { reply(d, "E.a watchpoint is ADDR,LEN,w|r|a"); return; }
    out_x(d, (u32)wp_add(d, w)); send_out(d); return;
  }
  if (!strcmp(p, "qC4.Watches")) {
    if (!d->nwp) { reply(d, "l"); return; }
    for (int k = 0; k < d->nwp; k++) {
      dbgwp *w = &d->wp[k];
      if (k) out_c(d, ';');
      out_x(d, (u32)w->id); out_c(d, ','); out_a(d, w->addr); out_c(d, ','); out_x(d, w->len); out_c(d, ',');
      out_c(d, "wra"[w->acc - 1]); out_c(d, ','); out_x(d, w->hits);
    }
    send_out(d); return;
  }
  /* the catches: qC4.Catch:NAME,NAME (none: empty); qC4.Catches lists them */
  if (starts(p, "qC4.Catch:")) {
    const char *q = p + 10;
    int set = 0;
    while (*q) {
      const char *e = q;
      while (*e && *e != ',') e++;
      int k = 0;
      for (; k < DBG_NCATCH; k++) if ((size_t)(e - q) == strlen(CATCH_NAMES[k]) && !strncmp(q, CATCH_NAMES[k], (size_t)(e - q))) break;
      if (k == DBG_NCATCH) { reply(d, "E.no such catch"); return; }
      set |= 1 << k;
      q = *e ? e + 1 : e;
    }
    d->catches = set;
    reply(d, "OK"); return;
  }
  if (!strcmp(p, "qC4.Catches")) {
    int first = 1;
    for (int k = 0; k < DBG_NCATCH; k++) if (d->catches >> k & 1) { if (!first) out_c(d, ','); out_s(d, CATCH_NAMES[k]); first = 0; }
    send_out(d); return;
  }
  /* the current CPU's ring, newest first: FROM,TO;...; qC4.RingOn:1 keeps it with nothing set */
  if (!strcmp(p, "qC4.Ring")) {
    word *r = cur(d)->dbg_ring;
    int n = r[129] < 64 ? (int)r[129] : 64, i = (int)r[128];
    if (!n) { reply(d, "l"); return; }
    for (int k = 0; k < n; k++) {
      i = (i - 2) & 127;
      if (k) out_c(d, ';');
      out_a(d, (uword)r[i]); out_c(d, ','); out_a(d, (uword)r[i + 1]);
    }
    send_out(d); return;
  }
  if (starts(p, "qC4.RingOn:")) { d->ring_on = p[11] != '0'; reply(d, "OK"); return; }
  if (p[0] == 'Z' || p[0] == 'z') {
    const char *q = p + 1; unsigned long long kind = hexv(&q);
    if (*q == ',') q++;
    word addr = (word)hexv(&q);
    if (kind > 4) { reply(d, ""); return; }
    if (kind >= 2) {                                      /* gdb's watchpoints: write, read, access */
      if (*q == ',') q++;
      u32 len = (u32)hexv(&q);
      int acc = kind == 2 ? 1 : kind == 3 ? 2 : 3;
      if (p[0] == 'Z') { dbgwp w; memset(&w, 0, sizeof w); w.addr = (uword)addr; w.len = len ? len : 4; w.acc = acc; wp_add(d, w); }
      else for (int k = d->nwp - 1; k >= 0; k--) {
        dbgwp *w = &d->wp[k];
        if (w->addr == (uword)addr && w->acc == acc && !w->has_cpu && !w->has_task) wp_del(d, w->id);
      }
      reply(d, "OK"); return;
    }
    if (p[0] == 'Z') { dbgbp b; memset(&b, 0, sizeof b); b.addr = addr; bp_add(d, b); }
    else for (int k = d->nbp - 1; k >= 0; k--) {
      dbgbp *b = &d->bp[k];
      if (b->addr == addr && !b->temp && !b->has_cpu && !b->has_mode && !b->has_bpmin) bp_del(d, b->id);
    }
    reply(d, "OK"); return;
  }
  if (!strcmp(p, "D")) { clear_all(d); resume_all(d); reply(d, "OK"); return; }
  if (!strcmp(p, "k")) { m0->dv->halted = 1; m0->dv->status = 137; resume_all(d); return; }
  if (d->ended && strchr("cgsmMpP", p[0])) { reply(d, "E03"); return; }
  machine *m = cur(d);
  if (!strcmp(p, "g")) { regs_out(d, m, -1); send_out(d); return; }
  if (p[0] == 'p') { const char *q = p + 1; int n = (int)hexv(&q); if (n < 0 || n >= NREGS) { reply(d, "E01"); return; } regs_out(d, m, n); send_out(d); return; }
  if (p[0] == 'P') {
    const char *q = p + 1; int n = (int)hexv(&q);
    if (*q++ != '=') { reply(d, "E01"); return; }
    unsigned long long v = 0;
    for (int k = 0; k < WB && hexd(q[2 * k]) >= 0; k++) v |= (unsigned long long)(hexd(q[2 * k]) * 16 + hexd(q[2 * k + 1])) << (8 * k);
    word w = WB == 4 ? (word)(i32)(u32)v : (word)v;
    if (n == 0) { m->pc = w; m->dbg_skip_on = 0; }
    else if (n == 1) m->sp = w;
    else if (n == 2) m->bp = w;
    else if (n == 3) m->a = w;
    else if (n == 4) m->mode = w;
    else { reply(d, "E.no register to set"); return; }
    reply(d, "OK"); return;
  }
  if (p[0] == 'm') {
    const char *q = p + 1; uword a = (uword)hexv(&q); if (*q == ',') q++;
    unsigned long long n = hexv(&q); if (n > 0x8000) n = 0x8000;
    for (unsigned long long k = 0; k < n; k++) out_byte(d, a + k < m0->size ? m0->u8[a + k] : 0);
    send_out(d); return;
  }
  if (p[0] == 'M') {
    const char *q = p + 1; uword a = (uword)hexv(&q); if (*q == ',') q++;
    unsigned long long n = hexv(&q);
    if (*q++ != ':' || a + n > m0->size) { reply(d, "E.write past the end of memory"); return; }
    for (unsigned long long k = 0; k < n; k++) m0->u8[a + k] = (u8)(hexd(q[2 * k]) * 16 + hexd(q[2 * k + 1]));
    reply(d, "OK"); return;
  }
  if (!strcmp(p, "c") || starts(p, "vCont;c")) {
    if (d->running) { reply(d, "E04"); return; }
    d->pending = 1;
    resume_all(d);
    return;
  }
  if (!strcmp(p, "s") || starts(p, "vCont;s")) {
    if (d->running) { reply(d, "E04"); return; }
    const char *why = 0;
    int s = dbg_step(d, m, &why);
    if (s < 0) { reply(d, why); return; }
    if (d->nlog) drain_logs(d);
    if (s == STOP_HALT || m0->dv->halted) { dbg_exited(d, m0->dv->status); reply(d, d->last); d->running = 1; return; }
    if (d->st_has) stop_text_st(d);
    else stop_text(d, R_STEP, d->cpu, 0, m->cycle);
    send_out(d); return;
  }
  if (!strcmp(p, "vCont?")) { reply(d, "vCont;c;s"); return; }
  reply(d, "");
}

/* bytes from the client: packets, ^C, acks */
void dbg_feed(dbgst *d, const u8 *b, u32 n) {
  if (d->in_len + n + 1 > d->in_cap) { d->in_cap = (d->in_len + n + 1) * 2; d->in = xrealloc(d->in, d->in_cap); }
  memcpy(d->in + d->in_len, b, n);
  d->in_len += n;
  u32 at = 0;
  while (at < d->in_len) {
    char c = d->in[at];
    if (c == 3) { if (d->running) d->pause_req = 1; at++; continue; }
    if (c != '$') { at++; continue; }
    u32 h = at + 1;
    while (h < d->in_len && d->in[h] != '#') h++;
    if (h + 2 >= d->in_len) break;                /* not all here yet */
    u8 sum = 0;
    for (u32 k = at + 1; k < h; k++) sum = (u8)(sum + (u8)d->in[k]);
    int want = hexd(d->in[h + 1]) * 16 + hexd(d->in[h + 2]);
    u32 next = h + 3;
    if (sum != want) { if (d->acks) d->send(d->ctx, "-", 1); at = next; continue; }
    if (d->acks) d->send(d->ctx, "+", 1);
    /* unescape }x into the packet, in place */
    u32 len = 0;
    char *pk = d->in + at + 1;
    for (u32 k = at + 1; k < h; k++) {
      char x = d->in[k];
      if (x == '}' && k + 1 < h) x = (char)(d->in[++k] ^ 0x20);
      pk[len++] = x;
    }
    char save = pk[len];
    pk[len] = 0;
    /* the packet is copied out: a reply may feed nothing back, but keep
     * the buffer ours while it is answered */
    char *copy = xmalloc(len + 1);
    memcpy(copy, pk, len + 1);
    pk[len] = save;
    at = next;
    packet(d, copy);
    free(copy);
  }
  memmove(d->in, d->in + at, d->in_len - at);
  d->in_len -= at;
}
