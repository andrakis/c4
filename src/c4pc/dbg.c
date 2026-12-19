/* dbg.c -- the debugger in c4pc: libjs/dbg.js's breakpoints and stepping,
 * and libjs/dbg-server.js's end of the wire (~/gate/plans/plan-debugger.md).
 *
 * Attached (m->dbgp), it takes over machine_run. With no breakpoint set
 * it runs the machine's own loops; with one, eng_run_plain_dbg, engine.c's
 * loop compiled a second time with a look before each instruction: a byte
 * of dbg_bpk for pc's 4 KB page, and dbg_at_k only on a page that has a
 * breakpoint. Code is never patched. A stop leaves the CPU before the
 * instruction at pc, with STOP_DEBUG; its next run runs that instruction
 * without looking again (dbg_skip), as gdb steps over the breakpoint it
 * stopped at.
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
enum { R_BP = 1, R_PAUSE, R_STEP };

typedef struct dbgbp {
  i32 id; word addr; word bpmin; i32 cpu, mode, ignore, task; u32 hits;
  u8 temp, has_cpu, has_mode, has_bpmin, has_task, user;   /* user: a task's virtual address (the user loop's) */
} dbgbp;

struct dbgst {
  u8 *bpk, *bpu;                            /* physical (kernel, no MMU), and user, page tables */
  int has_task; word task_cur, task_off;    /* qC4.TaskAt: where the running task's id is */
  dbgbp *bp; int nbp, cap; i32 next_id;
  machine *m0; machine **cpus; int ncpu;
  int st_has, st_reason, st_cpu; i32 st_id; word st_pc; i64 st_cycle;
  volatile int lock;                        /* the breakpoints and the stop, on par.c's threads */
  int nlate;                                /* CPUs that did not park at the last stop */
  /* the wire */
  char *in; u32 in_len, in_cap;
  char *out; u32 out_len, out_cap;         /* the reply being made */
  int acks, running, pending, pause_req, ended, cpu;
  char last[128];                           /* the stop '?' answers with */
  void (*send)(void *ctx, const char *s, u32 n); void *ctx;
  const char *path; word code, data;
};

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

/* the loop's look, on a page with a breakpoint: 1 to stop before pc. The
 * loop's registers come as arguments: m's own are as of its last SAVE */
static void lock(dbgst *d) { while (__atomic_exchange_n(&d->lock, 1, __ATOMIC_ACQUIRE)) while (__atomic_load_n(&d->lock, __ATOMIC_RELAXED)) ; }
static void unlock(dbgst *d) { __atomic_store_n(&d->lock, 0, __ATOMIC_RELEASE); }

static int dbg_at(machine *m, word pc, word sp, word bp, word a, i64 cycle, int user) {
  dbgst *d = m->dbgp;
  (void)sp; (void)a;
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
int dbg_at_k(machine *m, word pc, word sp, word bp, word a, i64 cycle) { return dbg_at(m, pc, sp, bp, a, cycle, 0); }
int dbg_at_u(machine *m, word pc, word sp, word bp, word a, i64 cycle) { return dbg_at(m, pc, sp, bp, a, cycle, 1); }

/* machine_run's, attached: the loops with looks while a breakpoint is set */
int dbg_run(machine *m, i64 max_cycles) {
  dbgst *d = m->dbgp;
  if (!d->nbp) return m->mmu && m->mmu->on ? mmu_run(m->mmu, max_cycles) : eng_run_plain(m, max_cycles);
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
  d->bpk = xmalloc(DBG_PAGES);
  d->bpu = xmalloc(DBG_PAGES);
  d->next_id = 1;
  d->m0 = m;
  if (m->smp) { d->cpus = m->smp->cpu; d->ncpu = m->smp->n; }
  else { d->cpus = xmalloc(sizeof *d->cpus); d->cpus[0] = m; d->ncpu = 1; }
  for (int k = 0; k < d->ncpu; k++) { d->cpus[k]->dbgp = d; d->cpus[k]->dbg_bpk = d->bpk; d->cpus[k]->dbg_bpu = d->bpu; d->cpus[k]->dbg_skip_on = 0; }
  d->send = send; d->ctx = ctx;
  d->acks = 1;
  d->running = !wait;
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

/* the stop reply: T05 with c4's fields, as dbg-server.js makes it */
static void stop_text(dbgst *d, int reason, int cpu, i32 id, i64 cycle) {
  d->out_len = 0;
  out_s(d, reason == R_PAUSE ? "T02thread:" : "T05thread:"); out_x(d, (unsigned)cpu + 1);
  out_s(d, reason == R_BP ? ";reason:bp;" : reason == R_PAUSE ? ";reason:pause;" : ";reason:step;");
  if (id) { out_s(d, "id:"); out_x(d, (u32)id); out_c(d, ';'); }
  out_s(d, "cycle:"); out_x(d, (unsigned long long)(cycle < 0 ? 0 : cycle)); out_c(d, ';');
  u32 n = d->out_len < sizeof d->last - 1 ? d->out_len : (u32)sizeof d->last - 1;
  memcpy(d->last, d->out, n); d->last[n] = 0;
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
  if (!d->st_has) stop_text(d, R_PAUSE, d->cpu, 0, cur(d)->cycle);
  else { d->cpu = d->st_cpu; stop_text(d, d->st_reason, d->st_cpu, d->st_id, d->st_cycle); }
  d->pause_req = 0;
  d->running = 0;
  if (d->pending) { d->pending = 0; send_out(d); }
}
void dbg_exited(dbgst *d, int status) {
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
/* the client gone: its breakpoints go, and the machine runs on */
void dbg_client_gone(dbgst *d) {
  lock(d);
  d->nbp = 0;
  memset(d->bpk, 0, DBG_PAGES);
  memset(d->bpu, 0, DBG_PAGES);
  unlock(d);
  d->pending = 0;
  if (!d->running && !d->ended) { dbg_resume(d); d->running = 1; }
}

static void resume_all(dbgst *d) { dbg_resume(d); d->running = 1; }

/* qC4.Break:ADDR[;cpu=N;mode=N;bpmin=X;ignore=N;temp=1] */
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
  if (starts(p, "qSupported")) { reply(d, "PacketSize=4000;QStartNoAckMode+;qC4+"); return; }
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
  if (starts(p, "qC4.Delete:")) { const char *q = p + 11; reply(d, bp_del(d, (i32)hexv(&q)) ? "OK" : "E02"); return; }
  if (p[0] == 'Z' || p[0] == 'z') {
    const char *q = p + 1; unsigned long long kind = hexv(&q);
    if (*q == ',') q++;
    word addr = (word)hexv(&q);
    if (kind > 1) { reply(d, ""); return; }               /* watchpoints: D5 */
    if (p[0] == 'Z') { dbgbp b; memset(&b, 0, sizeof b); b.addr = addr; bp_add(d, b); }
    else for (int k = d->nbp - 1; k >= 0; k--) {
      dbgbp *b = &d->bp[k];
      if (b->addr == addr && !b->temp && !b->has_cpu && !b->has_mode && !b->has_bpmin) bp_del(d, b->id);
    }
    reply(d, "OK"); return;
  }
  if (!strcmp(p, "D")) { d->nbp = 0; memset(d->bpk, 0, DBG_PAGES); resume_all(d); reply(d, "OK"); return; }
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
    if (s == STOP_HALT || m0->dv->halted) { dbg_exited(d, m0->dv->status); reply(d, d->last); d->running = 1; return; }
    if (d->st_has) stop_text(d, d->st_reason, d->st_cpu, d->st_id, d->st_cycle);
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
