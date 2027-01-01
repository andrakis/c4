/* par.c -- several processors for real: one of the host's CPUs (a thread
 * in c4pc-host, a processor of the PC's own on a PC) for each of the
 * machine's (libjs/par.js and ap.js, docs/c4ix-smp.md S2). smp.c is the
 * simulated engine; the two run the same opcodes.
 *
 * Every CPU's machine runs on the one arena, flat out, while its state is
 * RUN. CAS, XCHG and FADD are the host's own atomic instructions on the
 * guest's word; CWAI parks until the word moves, a CWAK, an IPI or the
 * machine's end, looking again every 10 ms, as ap.js does.
 *
 * CPU 0 owns what is not memory: the devices and the console. Another CPU
 * that reaches them -- OPEN, READ, PRTF and the rest, a device register,
 * a page put out to swap, a message -- asks CPU 0 (ask), which runs the
 * same code on the asking CPU's own machine while it waits (serving): its
 * registers are the asker's, its device fields CPU 0's (machine.dv). CPU 0
 * answers between slices of 16K cycles, and while it waits, as soon as it
 * is woken. The heap every CPU uses itself, under a lock (heap.c).
 *
 * The platform gives four things (c4pc.h): how many CPUs, a CPU started
 * on a function, a wait for a word to move (a futex on Linux; on a PC,
 * hlt until an interrupt), and a kick that ends one. */
#include "c4pc.h"
#include "clib.h"

#define MAXCPU 32
enum { S_OFF, S_RUN, S_WAIT, S_HALT };
enum { R_IDLE, R_ASK, R_DONE };

/* Posted writes (par.js POSTED): the device registers whose writes need
 * no answer and read no guest memory -- the sound card's OPL, WAIT, its
 * PCM settings, STOP, SETVOL, the speaker and RESET (snd.c). Another CPU
 * queues them for CPU 0 and carries on, where every other device access
 * asks and waits; CPU 0 applies a CPU's queue, in order, before it
 * answers that CPU's next request and between its own slices. A game's
 * music is thousands of OPL writes a second, and in libjs a round trip
 * each made a game on CPU 1 slower than on CPU 0 (63.0 s against 53.5). */
#define PQLEN 1024
static int posted(u32 a) {
  switch (a) {
    case 0x484: case 0x488: case 0x490: case 0x494: case 0x498: case 0x49c:
    case 0x4a0: case 0x4a8: case 0x4ac: case 0x4b4: case 0x4b8: case 0x4cc: return 1;
    /* the block devices' select, LBA, count and address: the command after
     * them is asked, and CPU 0 applies these first (service). Each was a
     * round trip: install on CPU 1 took 5 minutes, on CPU 0 91 s (2026-11-24) */
    case 0x544: case 0x550: case 0x554: case 0x558: return 1;
  }
  return 0;
}

/* A record every copy of the engine reads: in c4pcw64.elf and
 * c4pc-host64w the 32-bit copy (C4PC_WSECOND) runs a 32-bit task's user
 * mode on the 64-bit machine's CPUs, and asks CPU 0 through the same par
 * as the 64-bit copy does. Its words are the 64-bit one's: as a word they
 * were 4 bytes in that copy, a CPU's record 24 bytes shorter, and CPU 1's
 * request (ask, a 32-bit program's __opcode -- libc's signal trampoline's
 * first look, the first time a handler runs) went where CPU 0 never
 * looks. CPU 1 waited for its answer for ever, the task "run" there with
 * its cycles stopped: PostgreSQL's postmaster and checkpointer at 2 CPUs
 * (plan-cepg P5). tools/c4pc-w32.sh checks the two copies lay par out
 * alike. */
#if WB == 8 || defined(C4PC_WSECOND)
typedef i64 pword;
#else
typedef word pword;
#endif
typedef struct pcpu {
  volatile int state, ipi, req, kick, woke;
  volatile pword entry, stack, wait_addr, wait_val, pc; volatile i32 cycles;
  void (*fn)(machine *, void *); void *arg;
  /* its posted writes: CPU 0's head, the next to apply; its own tail */
  volatile u32 pq_head, pq_tail; int pq_new;
  u32 pq_addr[PQLEN]; i32 pq_val[PQLEN];
  /* the debugger's (dbg_park): parked for it; a step asked of this
   * CPU's thread, and the STOP it ran to */
  volatile int dpark, dcmd, dres;
} pcpu;

struct par {
  smp *s;
  /* the processor each CPU runs on: CPU k on processor k for VM 0 (and
   * c4pc-host's threads); a guest of the hypervisor's has those it was
   * given, its CPU 0 on its worker's (pc/hv.c) */
  int proc[MAXCPU];
  volatile int aps_in;                   /* CPUs past 0 inside ap_main: 0 once the machine's end has reached them */
  volatile int paused;                   /* the hypervisor's pause: CPUs past 0 wait */
  volatile int halt, door;
  int seen_door;
  /* the debugger's (dbg.c, plan-debugger.md 3.4): a CPU stopped, or the
   * debugger asked, and every CPU is to park at its next slice; the epoch
   * it bumps to let them go */
  volatile int dstop, depoch;
  i64 idle_cycles;
  i64 nap_from, nap_t0;
  i64 stuck;
  pcpu c[MAXCPU];
  /* -s's account (par_stats): requests and their round trips, parks and
   * how they ended, CPU 0's waits */
  volatile u32 n_ask, n_park, n_park_tmo, n_park_word, n_park_woke, n_park_ipi;
  volatile u32 ask_us, park_us, idle0_us;          /* microseconds, mod 2^32 */
};

#define LD(x) __atomic_load_n(&(x), __ATOMIC_SEQ_CST)
#define ST(x, v) __atomic_store_n(&(x), (v), __ATOMIC_SEQ_CST)

static void ring0(par *p) { __atomic_add_fetch(&p->door, 1, __ATOMIC_SEQ_CST); plat_kick(p->proc[0], &p->c[0].kick); }
static void kick(par *p, int k) { plat_kick(p->proc[k], &p->c[k].kick); }

/* ---- the machine's time ----
 * CPU 0's cycles and what passed while it was parked; the others read it
 * as CPU 0 last published it (machine_sim_ms). Napping, CPU 0's clock
 * takes the nap whole as it begins, and the others see its start and the
 * real time since (par.js timeMs) */
i64 par_clock(smp *s) { return s->cpu[0]->cycle + s->par->idle_cycles; }
static i32 time_ms(par *p) {
  machine *m0 = p->s->cpu[0];
  i64 t = machine_sim_ms(m0);
  if (p->nap_t0) { i64 u = p->nap_from + (plat_now_ms() - p->nap_t0); if (u < t) t = u; }
  return (i32)t;
}

/* ---- asking CPU 0 ---- */
static void ask(machine *m, void (*fn)(machine *, void *), void *arg) {
  par *p = m->smp->par; pcpu *me = &p->c[m->cpu_id];
  me->fn = fn; me->arg = arg;
  ST(me->req, R_ASK);
  ring0(p);
  for (;;) {
    int seen = LD(me->kick);
    if (LD(me->req) != R_ASK) break;
    if (LD(p->halt)) { m->dv->halted = 1; return; }
    plat_wait(p->proc[m->cpu_id], &me->kick, seen, 100);
  }
  ST(me->req, R_IDLE);
}
static void count(volatile u32 *c) { __atomic_add_fetch(c, 1, __ATOMIC_RELAXED); }
static void addf(volatile u32 *d, double v) { __atomic_add_fetch(d, (u32)v, __ATOMIC_RELAXED); }
static void ask_counted(machine *m, void (*fn)(machine *, void *), void *arg) {
  par *p = m->smp->par;
  double t = plat_now_us();
  ask(m, fn, arg);
  count(&p->n_ask); addf(&p->ask_us, plat_now_us() - t);
}
#define ask ask_counted
/* -s: what was asked, by what: a register's address (its word in the
 * first 2 KB of page 0), an opcode (+ 512), or 1023 for anything else */
static volatile u32 asked_what[1024];
static void asked(u32 what) { __atomic_add_fetch(&asked_what[what < 1024 ? what : 1023], 1, __ATOMIC_RELAXED); }

/* CPU k's posted writes, in the order it made them: on CPU 0's machine,
 * whose device fields they all are. Not on CPU k's own with serving set, as
 * a request is: k does not wait for these, and a register it wrote while
 * the flag was up went straight to the device, past those still queued */
static void apply_posted(par *p, int k) {
  pcpu *c = &p->c[k];
  u32 h = c->pq_head, t = LD(c->pq_tail);
  if (h == t) return;
  machine *m0 = p->s->cpu[0];
  for (; h != t; h++) {
    u32 a = c->pq_addr[h & (PQLEN - 1)]; i32 v = c->pq_val[h & (PQLEN - 1)];
    if (a & 0x10000) eng_bus_wr8(m0, a & 0xffff, v); else eng_bus_wr32(m0, a, v);
  }
  ST(c->pq_head, h);
  kick(p, k);                           /* a CPU waiting for room */
}
/* a write queued for CPU 0; a full queue waits for room */
static void post(machine *m, u32 a, i32 v, int w8) {
  par *p = m->smp->par; pcpu *me = &p->c[m->cpu_id];
  u32 t = me->pq_tail;
  for (;;) {
    int seen = LD(me->kick);
    if (t - LD(me->pq_head) < PQLEN || LD(p->halt)) break;
    ring0(p);
    plat_wait(p->proc[m->cpu_id], &me->kick, seen, 5);
  }
  me->pq_addr[t & (PQLEN - 1)] = a | (w8 ? 0x10000u : 0);
  me->pq_val[t & (PQLEN - 1)] = v;
  ST(me->pq_tail, t + 1);
  me->pq_new = 1;
}
/* CPU 0 told there are posted writes to apply, in case it sleeps */
static void flush_posted(par *p, machine *m) {
  pcpu *me = &p->c[m->cpu_id];
  if (me->pq_new) { me->pq_new = 0; ring0(p); }
}

/* every request waiting, answered on the asker's machine, after what it
 * posted before it: so the request is looked for first, and the queue read
 * after. The other way round, what a CPU posted between the two was left
 * for later, and a disk command ran with the one before's sector, count or
 * address: 1 install in 3 had a file's blocks in the wrong place, or lost
 * its partition table (2026-12-16, test-par-posted) */
static void service(par *p) {
  smp *s = p->s;
  p->seen_door = LD(p->door);
  ST(s->time_ms, time_ms(p));
  for (int k = 1; k < s->n; k++) {
    pcpu *c = &p->c[k];
    int asking = LD(c->req) == R_ASK;
    apply_posted(p, k);
    if (!asking) continue;
    machine *mk = s->cpu[k];
    mk->serving = 1;
    c->fn(mk, c->arg);
    mk->serving = 0;
    ST(c->req, R_DONE);
    kick(p, k);
  }
}

/* an opcode of CPU 0's: the devices', the console's */
struct sys_q { word op; int r; };
static void sys_fn(machine *m, void *a) { struct sys_q *q = a; q->r = eng_sys(m, q->op); }
/* a device register; a user task's load or store there has its space
 * checked by the device (mmu.c dma_ctx), and a fault comes back here to
 * be raised on the asker's own CPU */
struct bus_q { int kind; u32 addr; i32 val; word r; int fault; };
static void bus_fn(machine *m, void *a) {
  struct bus_q *q = a;
  mmu *u = m->dma_ctx;
  void *outer = u ? u->jb : 0;
  c4_jmp_buf jb;
  if (u) {
    int lk = eng_lock_mark();
    if (c4_setjmp(jb)) { eng_lock_back(lk); u->jb = outer; q->fault = 1; return; }
    u->jb = &jb;
  }
  if (q->kind == 0) q->r = eng_bus_rd32(m, q->addr);
  else if (q->kind == 1) eng_bus_wr32(m, q->addr, q->val);
  else eng_bus_wr8(m, q->addr, q->val);
  if (u) u->jb = outer;
}
struct emit_q { const u8 *b; u32 n; };
static void emit_fn(machine *m, void *a) { struct emit_q *q = a; machine_emit(m, q->b, q->n); }

/* the opcodes whose work is CPU 0's (ap.js ASK), and those guarded in
 * protected mode, where a protected task's takes the local trap */
static int is_ask(word op) {
  return op == OP_OPEN || op == OP_READ || op == OP_CLOS || op == OP_PRTF || op == OP_PUTC ||
         op == OP_PUTS || op == OP_STRC || op == OP__OPC;
}
static int guarded(word op) {
  return op == OP_OPEN || op == OP_READ || op == OP_CLOS || op == OP_PRTF || op == OP_MALC || op == OP_FREE ||
         op == OP_RALC || op == OP_PUTC || op == OP_PUTS || op == OP_EXIT || op == OP_USLP || op == OP_INFO;
}

/* sys() on a CPU other than 0: a STOP, or -1 for sys's own way */
int par_sys(machine *m, word op) {
  if (m->mode && guarded(op)) return -1;
  if (is_ask(op)) {
    struct sys_q q = { op, STOP_BUDGET };
    asked(512 + ((u32)op & 511));
    ask(m, sys_fn, &q);
    return m->dv->halted ? STOP_HALT : q.r;
  }
  if (op == OP_USLP) {
    /* this CPU sleeps; the others carry on. An IPI ends it early */
    par *p = m->smp->par; pcpu *me = &p->c[m->cpu_id];
    flush_posted(p, m);
    word us = m_ldw(m, m->sp);
    i64 ms = us / 1000 > 1 ? us / 1000 : 1, t0 = plat_now_ms();
    for (;;) {
      int seen = LD(me->kick);
      i64 left = ms - (plat_now_ms() - t0);
      if (left <= 0 || LD(me->ipi) || LD(p->halt) || LD(p->dstop)) break;
      plat_wait(p->proc[m->cpu_id], &me->kick, seen, (int)left);
    }
    m->a = 0;
    return STOP_BUDGET;
  }
  return -1;
}
word par_rd32(machine *m, u32 a) {
  /* The sound card's AHEAD (how far the music is written past what is
   * playing), worked out here: the cursor, and this CPU's own OPL and WAIT
   * writes CPU 0 has not applied yet (snd_ahead) -- the queue's head read
   * before and after, so that a write CPU 0 applied meanwhile is not
   * counted twice. Doom's music asks it in a loop, and on CPU 1 every ask
   * was a round trip to CPU 0: three million in a minute, a few frames a
   * second at 100% (2026-11-23) */
  /* no sound card: its registers read 0 on CPU 0 (engine.c), and here */
  if (a >= 0x480 && a < 0x500 && !m->smp->par->s->cpu[0]->snd) return 0;
  if (a == 0x48c) {
    par *p = m->smp->par; pcpu *me = &p->c[m->cpu_id]; machine *m0 = p->s->cpu[0];
    if (m0->snd) {
      u32 h1, h2; i32 r;
      do {
        h1 = LD(me->pq_head);
        r = snd_ahead(m0->snd, me->pq_addr, me->pq_val, h1, me->pq_tail, PQLEN - 1);
        h2 = LD(me->pq_head);
      } while (h1 != h2);
      return r;
    }
  }
  struct bus_q q = { 0, a, 0, 0, 0 };
  mmu *u = m->dma_ctx;                  /* the asking task's: a fault clears dma_ctx (mmu.c fault) */
  asked(a < 2048 ? a >> 2 : 1023);
  ask(m, bus_fn, &q);
  if (q.fault) mmu_rethrow(u);
  return q.r;
}
void par_wr(machine *m, u32 a, i32 v, int w8) {
  if (posted(a & ~3u)) { post(m, a, v, w8); return; }
  struct bus_q q = { w8 ? 2 : 1, a, v, 0, 0 };
  /* the asking task's space, kept: the device's fault cleared dma_ctx on
   * its way out (mmu.c fault), and rethrown through 0 it was a crash --
   * the display's RING from splash on another CPU, its pages not yet in */
  mmu *u = m->dma_ctx;
  asked(a < 2048 ? a >> 2 : 1023);
  ask(m, bus_fn, &q);
  if (q.fault) mmu_rethrow(u);
}
void par_emit(machine *m, const u8 *b, u32 n) { struct emit_q q = { b, n }; ask(m, emit_fn, &q); }

/* ---- the processor opcodes ---- */
static int state(par *p, int k) { return LD(p->c[k].state); }
static i32 start(par *p, word id, word entry, word stacktop) {
  if (id < 0 || id >= p->s->n || !entry || !stacktop) return 0;
  pcpu *c = &p->c[id];
  int was = LD(c->state);
  if (was != S_OFF && was != S_HALT) return 0;
  ST(c->entry, entry); ST(c->stack, stacktop);
  /* a stale IPI dropped here, before the CPU counts as running (par.js start) */
  ST(c->ipi, 0);
  if (!__atomic_compare_exchange_n(&c->state, &was, S_RUN, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)) return 0;
  kick(p, id);
  return 1;
}
static i32 ipi(par *p, word id) {
  if (id < 0 || id >= p->s->n) return 0;
  int s = state(p, id);
  if (s != S_RUN && s != S_WAIT) return 0;
  ST(p->c[id].ipi, 1);
  if (id == 0) ring0(p); else kick(p, id);
  return 1;
}
int par_op(machine *m, word op) {
  par *p = m->smp->par; pcpu *me = &p->c[m->cpu_id];
  word sp = m->sp;
  /* an arena word the host's atomics can take */
#define ALIGNED(t) (((t) & (WB - 1)) == 0 && (t) >= 0x1000 && (uword)(t) <= m->size - WB)
  switch (op) {
    case OP_CPUI: m->a = m->cpu_id; return STOP_BUDGET;
    case OP_CPUN: m->a = m->smp->n; return STOP_BUDGET;
    case OP_CPUS: m->a = start(p, m_ldw(m, sp + 2 * WB), m_ldw(m, sp + WB), m_ldw(m, sp)); return STOP_BUDGET;
    case OP_CPUH:
      m->cpu_state = CPU_HALT;
      ST(me->state, S_HALT);
      ring0(p);
      return STOP_CPUHALT;
    case OP_CAS: {
      /* in user mode the word's address is virtual: its frame's, from the MMU */
      word t = m_ldw(m, sp + 2 * WB), e = m_ldw(m, sp + WB), v = m_ldw(m, sp);
      word pa = C4PC_HAS_MMU && m->vm ? mmu_phys(m->mmu, t) : t;
      if (pa >= 0 && ALIGNED(pa) && m->dbg_wpw && __atomic_load_n(&m->w[(uword)pa >> WSH], __ATOMIC_SEQ_CST) == e) dbg_wacc(m, (uword)pa, WB, 1, DBG_HOW_ATOMIC);
      if (pa >= 0 && ALIGNED(pa)) { word x = e; __atomic_compare_exchange_n(&m->w[(uword)pa >> WSH], &x, v, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST); m->a = x; }
      else { word o = m_ldw(m, t); if (o == e) m_stw(m, t, v); m->a = o; }
      return STOP_BUDGET;
    }
    case OP_XCHG: {
      word t = m_ldw(m, sp + WB), v = m_ldw(m, sp);
      word pa = C4PC_HAS_MMU && m->vm ? mmu_phys(m->mmu, t) : t;
      if (pa >= 0 && ALIGNED(pa) && m->dbg_wpw) dbg_wacc(m, (uword)pa, WB, 1, DBG_HOW_ATOMIC);
      if (pa >= 0 && ALIGNED(pa)) m->a = __atomic_exchange_n(&m->w[(uword)pa >> WSH], v, __ATOMIC_SEQ_CST);
      else { word o = m_ldw(m, t); m_stw(m, t, v); m->a = o; }
      return STOP_BUDGET;
    }
    case OP_FADD: {
      word t = m_ldw(m, sp + WB), d = m_ldw(m, sp);
      word pa = C4PC_HAS_MMU && m->vm ? mmu_phys(m->mmu, t) : t;
      if (pa >= 0 && ALIGNED(pa) && m->dbg_wpw) dbg_wacc(m, (uword)pa, WB, 1, DBG_HOW_ATOMIC);
      if (pa >= 0 && ALIGNED(pa)) m->a = (word)__atomic_fetch_add((uword *)&m->w[(uword)pa >> WSH], (uword)d, __ATOMIC_SEQ_CST);
      else { word o = m_ldw(m, t); m_stw(m, t, (word)((uword)o + (uword)d)); m->a = o; }
      return STOP_BUDGET;
    }
    case OP_CWAI: {
      word t = m_ldw(m, sp + WB), val = m_ldw(m, sp);
      if (!t || !ALIGNED(t) || LD(m->w[(uword)t >> WSH]) != val) { m->a = 1; return STOP_BUDGET; }
      m->a = 0;
      m->wait_addr = t; m->wait_val = val;
      m->cpu_state = CPU_WAIT;
      ST(me->woke, 0);
      ST(me->wait_val, val);
      me->pc = m->pc; me->cycles = (i32)m->cycle;
      ST(me->wait_addr, t);
      ST(me->state, S_WAIT);
      return STOP_PARK;
    }
    case OP_CWAK: {
      /* every CPU parked on the word, up to n of them, told and woken */
      word t = m_ldw(m, sp + WB), n = m_ldw(m, sp); i32 woken = 0;
      if (t && ALIGNED(t))
        for (int k = 0; k < m->smp->n; k++) {
          if (k == m->cpu_id || LD(p->c[k].wait_addr) != t) continue;
          if (n > 0 && woken >= n) break;
          ST(p->c[k].woke, 1);
          if (k == 0) ring0(p); else kick(p, k);
          woken++;
        }
      m->a = woken;
      return STOP_BUDGET;
    }
    case OP_IPI: m->a = ipi(p, m_ldw(m, sp)); return STOP_BUDGET;
  }
#undef ALIGNED
  return STOP_BUDGET;
}

/* an IPI for m, or the machine stopping */
static void poll(par *p, machine *m) {
  pcpu *me = &p->c[m->cpu_id];
  if (LD(p->halt)) m->dv->halted = 1;
  if (LD(me->ipi)) { ST(me->ipi, 0); m->ipi_pending = 1; }
}

/* ---- a CPU other than 0 (ap.js main) ---- */
/* which machine's CPU each processor runs: set before it is started */
static par *volatile ap_par[MAXCPU];
static volatile int ap_cpu[MAXCPU];
static void ap_loop(par *p, int k, int pk);
static void ap_main(int pk) {
  par *p = ap_par[pk];
  ap_loop(p, ap_cpu[pk], pk);
  __atomic_sub_fetch(&p->aps_in, 1, __ATOMIC_SEQ_CST);   /* counted in by par_start_on */
}
/* a processor of the hypervisor's pool given a guest's CPU by
 * par_start_on(.., procs): it runs it until the machine's end. 0: none */
int par_ap_take(int pk) {
  if (pk <= 0 || pk >= MAXCPU) return 0;
  par *p = ap_par[pk];
  if (!p) return 0;
  int k = ap_cpu[pk];
  ap_par[pk] = 0;
  ap_loop(p, k, pk);
  __atomic_sub_fetch(&p->aps_in, 1, __ATOMIC_SEQ_CST);
  return 1;
}
/* Parked for the debugger (dbg.c), between slices or at a breakpoint
 * met: until it lets every CPU go, carrying out its steps on this CPU's
 * thread meanwhile (an opcode that asks CPU 0 asks it as ever: it answers
 * while it waits). A step that parks (CWAI) wakes at once, its caller to
 * look again; one that halts the CPU leaves it halted, the slice's result.
 * Its registers CPU 0 reads and writes itself: the machine is still. */
static int dbg_park(par *p, machine *m, int k, int pk) {
  pcpu *me = &p->c[k];
  flush_posted(p, m);
  ST(me->cycles, (i32)m->cycle);
  int epoch = LD(p->depoch), r = STOP_BUDGET;
  ST(me->dpark, 1);
  ring0(p);
  for (;;) {
    int seen = LD(me->kick);
    if (LD(p->halt)) break;
    if (LD(me->dcmd)) {
      int st = r == STOP_CPUHALT ? STOP_CPUHALT : dbg_step_cpu(m);
      if (st == STOP_PARK) { m->cpu_state = CPU_RUN; ST(me->wait_addr, 0); ST(me->state, S_RUN); st = STOP_BUDGET; }
      if (st == STOP_CPUHALT) { r = st; ST(me->state, S_HALT); }
      flush_posted(p, m);
      me->dres = st;
      ST(me->dcmd, 0);
      ring0(p);
      continue;
    }
    if (!LD(p->dstop) || LD(p->depoch) != epoch) break;
    plat_wait(pk, &me->kick, seen, 50);
  }
  ST(me->dpark, 0);
  dbg_resume_cpu(m);
  return r;
}

/* CPU k, on processor pk */
static void ap_loop(par *p, int k, int pk) {
  smp *s = p->s;
  machine *m = s->cpu[k];
  pcpu *me = &p->c[k];
  for (;;) {
    /* off or halted: wait to be started (or for the machine to stop) */
    for (;;) {
      int seen = LD(me->kick);
      if (LD(p->halt)) return;
      if (LD(me->state) == S_RUN) break;
      plat_wait(pk, &me->kick, seen, 1000);
    }
    machine *m0 = s->cpu[0];
    m->accel = m0->accel; m->osaccel = m0->osaccel; m->no_fpu = m0->no_fpu;
    m->gui = m0->gui; m->snd = m0->snd; m->heap = m0->heap;
    smp_cpu_reset(m);
    m->sp = LD(me->stack) - WB;
    if ((uword)m->sp <= m->size - WB) m->w[(uword)m->sp >> WSH] = CPU_HALT_ADDR;
    m->bp = m->sp; m->pc = LD(me->entry); m->a = 0;
    m->ipi_pending = 0;
    m->cpu_state = CPU_RUN;
    for (;;) {
      /* a slice, then an IPI or the machine's end looked for: not inside
       * the instruction loop */
      int r;
      if (LD(p->dstop)) r = dbg_park(p, m, k, pk);
      else {
        r = machine_run(m, 65536);
        if (r == STOP_DEBUG) { ST(p->dstop, 1); r = dbg_park(p, m, k, pk); }
      }
      flush_posted(p, m);
      /* paused (the hypervisor's): until resumed, or the end */
      while (LD(p->paused) && !LD(p->halt) && !LD(m->dv->halted) && !LD(p->dstop)) { int sn = LD(me->kick); plat_wait(pk, &me->kick, sn, 50); }
      if (r != STOP_CPUHALT) poll(p, m);
      ST(me->cycles, (i32)m->cycle);
      if (LD(m->dv->halted) || LD(p->halt)) return;
      if (r == STOP_CPUHALT) {
        /* EXIT or CPUH: this processor, never the machine */
        ST(me->state, S_HALT);
        ring0(p);
        break;
      }
      if (r == STOP_PARK) {
        /* the word, a CWAK, an IPI or the end; CWAI's caller looks again */
        i64 t0 = plat_now_ms();
        double tu = plat_now_us();
        uword wi = (uword)m->wait_addr >> WSH;
        int tmo = 0;
        count(&p->n_park);
        for (;;) {
          int seen = LD(me->kick);
          if (LD(me->ipi)) { count(&p->n_park_ipi); break; }
          if (LD(me->woke)) { count(&p->n_park_woke); break; }
          if (LD(m->w[wi]) != m->wait_val) { count(&p->n_park_word); break; }
          if (m->ipi_pending || LD(p->halt) || LD(p->dstop) || plat_now_ms() - t0 >= 1000) break;
          double w0 = plat_now_us();
          plat_wait(pk, &me->kick, seen, 10);
          if (plat_now_us() - w0 >= 9000 && !tmo) { tmo = 1; count(&p->n_park_tmo); }
        }
        addf(&p->park_us, plat_now_us() - tu);
        if (LD(p->halt)) return;
        m->cpu_state = CPU_RUN;
        ST(me->wait_addr, 0);
        ST(me->state, S_RUN);
        if (LD(me->ipi)) { ST(me->ipi, 0); m->ipi_pending = 1; }
      } else if (r == STOP_INPUT) {
        int seen = LD(me->kick);
        plat_wait(pk, &me->kick, seen, 5);   /* a key may come; ask again soon */
      }
    }
  }
}

/* the CPUs other than 0 on CPUs of the host's: how many the machine has */
int par_start(smp *s) { return par_start_on(s, 0); }
/* ... on the processors PROCS gives, CPU k on PROCS[k] (0: k's own) */
int par_start_on(smp *s, const int *procs) {
  par *p = xmalloc(sizeof *p);
  memset(p, 0, sizeof *p);
  int n = s->n > MAXCPU ? MAXCPU : s->n;
  for (int k = 0; k < MAXCPU; k++) p->proc[k] = procs && k < n ? procs[k] : k;
  p->s = s;
  s->par = p;
  machine *m0 = s->cpu[0];
  ST(p->c[0].state, S_RUN);
  heap_set_locked(m0->heap, 1);
  for (int k = 1; k < n; k++) {
    machine *m = s->cpu[k];
    m->par_ap = 1;                       /* no device interrupts here: CPU 0 takes them */
    ap_cpu[p->proc[k]] = k;
    __atomic_add_fetch(&p->aps_in, 1, __ATOMIC_SEQ_CST);
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    ap_par[p->proc[k]] = p;
    /* the hypervisor's processors take theirs (par_ap_take); the others
     * are started on it */
    if (!procs && !plat_cpu_start(p->proc[k], ap_main)) { __atomic_sub_fetch(&p->aps_in, 1, __ATOMIC_SEQ_CST); n = k; break; }
  }
  s->n = n;
  ST(s->time_ms, time_ms(p));
  return n;
}

/* CPU 0's run: slices of 16K cycles, and between them the others
 * answered and its own IPIs taken (par.js ParHost run) */
int par_run0(smp *s, i64 max_cycles) {
  par *p = s->par; machine *m0 = s->cpu[0];
  i64 left = max_cycles;
  int r = STOP_BUDGET;
  /* another CPU stopped for the debugger: CPU 0 stops too, before it runs */
  if (LD(p->dstop)) return STOP_DEBUG;
  s->running = 1;
  p->nap_t0 = 0;
  while (left > 0) {
    i64 before = m0->cycle;
    r = machine_run(m0, left < 16384 ? left : 16384);
    i64 ran = m0->cycle - before;
    left -= ran > 1 ? ran : 1;
    if (r == STOP_SLEEP) { p->nap_from = machine_sim_ms(m0) - m0->nap_ms; p->nap_t0 = plat_now_ms(); }
    ST(s->time_ms, time_ms(p));
    if (LD(p->door) != p->seen_door) service(p);
    else for (int k = 1; k < s->n; k++) apply_posted(p, k);
    poll(p, m0);
    if (r != STOP_BUDGET || m0->halted) break;
    if (LD(p->dstop)) { r = STOP_DEBUG; break; }
  }
  s->running = 0;
  return m0->halted ? STOP_HALT : r;
}

/* ---- CPU 0 waiting ---- */
static int ipi_for0(par *p) { return LD(p->c[0].ipi) != 0; }
/* some other CPU running, or about to: an IPI waits for it, or the word
 * it parked on has moved on (par.js othersRunning) */
static int others_running(par *p) {
  machine *m0 = p->s->cpu[0];
  for (int k = 1; k < p->s->n; k++) {
    int st = state(p, k);
    if (st == S_RUN || LD(p->c[k].ipi)) return 1;
    if (st == S_WAIT) {
      word wa = LD(p->c[k].wait_addr);
      if (wa && LD(m0->w[(uword)wa >> WSH]) != LD(p->c[k].wait_val)) return 1;
    }
  }
  return 0;
}
static int others_done(par *p) {
  for (int k = 1; k < p->s->n; k++) { int st = state(p, k); if (st == S_RUN || st == S_WAIT) return 0; }
  return 1;
}
/* CPU K, parked, its wait over already, though it has not run since to see
 * so: woken (CWAK), an IPI for it, or the word it parked on moved on */
static int wait_over(par *p, int k) {
  machine *m0 = p->s->cpu[0];
  if (LD(p->c[k].woke) || LD(p->c[k].ipi)) return 1;
  word wa = k == 0 ? m0->wait_addr : LD(p->c[k].wait_addr), wv = k == 0 ? m0->wait_val : LD(p->c[k].wait_val);
  return wa > 0 && LD(m0->w[(uword)wa >> WSH]) != wv;
}
/* every CPU parked or halted, some parked, and none of them about to run.
 * A parked one whose wait is over is about to: CPU 0 sees so only in
 * park_sync, after par_after's look here, and another CPU's state is S_WAIT
 * until its own thread runs. Counted parked, VM 0 under --hv was declared
 * deadlocked with its kernel lock free and CPU 0 woken for it (CPU 1 had
 * let it go and parked waiting its turn after CPU 0's), and halted: the
 * 3 s were counted across CPU 0's own parks and wakes, its processor busy
 * meanwhile (2026-12-25, test-c4pc-sparse, 1 run in 3) */
static int all_parked(par *p) {
  machine *m0 = p->s->cpu[0];
  if (m0->cpu_state != CPU_WAIT && m0->cpu_state != CPU_HALT) return 0;
  int waiting = m0->cpu_state == CPU_WAIT;
  if (waiting && wait_over(p, 0)) return 0;
  for (int k = 1; k < p->s->n; k++) {
    int st = state(p, k);
    if (st == S_RUN) return 0;
    if (st == S_WAIT) { if (wait_over(p, k)) return 0; waiting = 1; }
  }
  for (int k = 1; k < p->s->n; k++) if (LD(p->c[k].req) == R_ASK) return 0;
  return waiting;
}
/* CPU 0 napping while others run: real time, ended early by an IPI, the
 * others answered meanwhile; at most 10 ms. The ms it lasted */
static i64 sleep_sync(par *p, i64 ms) {
  i64 t0 = plat_now_ms(), end = ms < 10 ? ms : 10;
  for (;;) {
    int seen = LD(p->c[0].kick);
    i64 left = end - (plat_now_ms() - t0);
    if (left <= 0 || ipi_for0(p) || LD(p->halt) || LD(p->dstop)) break;
    if (LD(p->door) == p->seen_door) plat_wait(p->proc[0], &p->c[0].kick, seen, (int)left);
    service(p);
  }
  return plat_now_ms() - t0;
}
/* CPU 0 parked or halted: until it should look again, at most ms */
static void park_sync(par *p, int ms) {
  machine *m0 = p->s->cpu[0];
  pcpu *c = &p->c[0];
  i64 t0 = plat_now_ms();
  double tu = plat_now_us();
#define WOKEN() (LD(c->woke) || LD(c->ipi) || LD(p->halt) || LD(p->dstop) || \
                 (m0->cpu_state == CPU_WAIT && LD(m0->w[(uword)m0->wait_addr >> WSH]) != m0->wait_val))
  int w = 0;
  for (;;) {
    int seen = LD(c->kick);
    service(p);
    if ((w = WOKEN())) break;
    i64 left = ms - (plat_now_ms() - t0);
    if (left <= 0) break;
    if (LD(p->door) == p->seen_door) plat_wait(p->proc[0], &c->kick, seen, (int)left);
  }
#undef WOKEN
  p->idle_cycles += (plat_now_ms() - t0) * m0->cycles_per_ms;
  addf(&p->idle0_us, plat_now_us() - tu);
  ST(c->woke, 0);
  poll(p, m0);
  if (m0->cpu_state == CPU_WAIT && w) {
    m0->cpu_state = CPU_RUN;
    ST(c->wait_addr, 0);
    ST(c->state, S_RUN);
  }
}

static void put_hex(machine *m, uword v) {
  char b[24], t[20]; int n = 0, k = 0;
  do { t[k++] = "0123456789ABCDEF"[v & 15]; v >>= 4; } while (v);
  b[n++] = '0'; b[n++] = 'x';
  while (k) b[n++] = t[--k];
  b[n] = 0;
  machine_emits(m, b);
}
static void put_dec(machine *m, i64 v) {
  char t[24], b[24]; int k = 0, n = 0;
  int neg = v < 0; uint64_t u = neg ? (uint64_t)0 - (uint64_t)v : (uint64_t)v;
  do { t[k++] = (char)('0' + u % 10); u /= 10; } while (u);
  if (neg) b[n++] = '-';
  while (k) b[n++] = t[--k];
  b[n] = 0;
  machine_emits(m, b);
}
/* smp.c's report, from what each CPU left in its words */
static void deadlock(par *p) {
  machine *m0 = p->s->cpu[0];
  machine_emits(m0, "libjs: deadlock: every processor is parked and none can be woken\n");
  for (int k = 0; k < p->s->n; k++) {
    int st = k == 0 ? (m0->cpu_state == CPU_RUN ? S_RUN : m0->cpu_state == CPU_WAIT ? S_WAIT : m0->cpu_state == CPU_HALT ? S_HALT : S_OFF)
                    : state(p, k);
    machine_emits(m0, "  cpu "); put_dec(m0, k); machine_emits(m0, ": ");
    if (st == S_OFF) machine_emits(m0, "off");
    else if (st == S_RUN) machine_emits(m0, "running");
    else if (st == S_WAIT) {
      machine_emits(m0, "waiting on "); put_hex(m0, (uword)LD(p->c[k].wait_addr));
      machine_emits(m0, " for it to stop being "); put_dec(m0, LD(p->c[k].wait_val));
    } else machine_emits(m0, "halted");
    machine_emits(m0, ", pc "); put_hex(m0, (uword)(k == 0 ? m0->pc : p->c[k].pc));
    machine_emits(m0, ", "); put_dec(m0, k == 0 ? m0->cycle : p->c[k].cycles); machine_emits(m0, " cycles\n");
  }
  m0->halted = 1;
  m0->status = -1;
}

#ifndef C4PC_WSECOND                    /* (the 32-bit engine in c4pcw64.elf: the first copy's, c4pc.h) */
void (*par_poll_fn)(void);
#endif

/* After CPU 0's run stopped with r (cli.js's loop): 0, the host carries on
 * with r as it would; 1, CPU 0 napped or waited here, so run again; 2, the
 * machine is over, with *status */
int par_after(smp *s, int r, i32 *status) {
  par *p = s->par; machine *m0 = s->cpu[0];
  if (m0->halted) return 0;
  if (r == STOP_SLEEP && (others_running(p) || ipi_for0(p))) {
    i64 nap = m0->nap_ms, slept = 0;
    /* a machine with a network card looks at it every 2 ms of the nap, and
     * a frame ends it (net.c): VM 0 asleep here answered its first ping
     * from a guest 95 ms late */
    while (slept < nap && !ipi_for0(p) && !m0->halted && !net_waiting(m0) && !LD(p->dstop)) {
      if (par_poll_fn) par_poll_fn();
      slept += sleep_sync(p, m0->dv->net && nap - slept > 2 ? 2 : nap - slept);
    }
    if (slept < nap) m0->sleep_ms -= nap - slept;
    return 1;
  }
  if (r == STOP_PARK || r == STOP_CPUHALT || m0->cpu_state != CPU_RUN) {
    if (m0->cpu_state == CPU_HALT && others_done(p)) { *status = m0->cpu_status; return 2; }
    /* parked with every other CPU parked or halted, three seconds running: nothing can wake them */
    i64 now = plat_now_ms();
    p->stuck = all_parked(p) ? (p->stuck ? p->stuck : now) : 0;
    if (p->stuck && now - p->stuck >= 3000) { deadlock(p); *status = m0->status; return 2; }
    if (par_poll_fn) par_poll_fn();
    park_sync(p, 10);
    if (m0->cpu_state == CPU_RUN) p->stuck = 0;       /* woken: it goes on, and its 3 s start again */
    return 1;
  }
  p->stuck = 0;
  return 0;
}

/* CPU 0 idle (pc.c, waiting for a key or the clock): until an interrupt,
 * or another CPU's request, at most 2 ms */
void par_idle0(smp *s) {
  par *p = s->par;
  int seen = LD(p->c[0].kick);
  if (LD(p->door) != p->seen_door) return;
  plat_wait(p->proc[0], &p->c[0].kick, seen, 2);
}

/* -s: what the other CPUs asked and how they waited, a line */
void par_stats(smp *s, char *buf, u32 len) {
  par *p = s->par;
  char *o = buf, *e = buf + len - 1;
#define PUT(str) do { const char *q_ = (str); while (*q_ && o < e) *o++ = *q_++; } while (0)
#define NUM(v) do { char t_[24]; int k_ = 0; uint64_t x_ = (uint64_t)(v); do t_[k_++] = (char)('0' + x_ % 10); while (x_ /= 10); while (k_ && o < e) *o++ = t_[--k_]; } while (0)
  PUT("par: "); NUM(p->n_ask); PUT(" requests to CPU 0, "); NUM((uint64_t)p->ask_us / 1000); PUT(" ms waiting on them; ");
  NUM(p->n_park); PUT(" parks, "); NUM((uint64_t)p->park_us / 1000); PUT(" ms parked (ended by the word "); NUM(p->n_park_word);
  PUT(", a CWAK "); NUM(p->n_park_woke); PUT(", an IPI "); NUM(p->n_park_ipi); PUT("; a 10 ms look again in "); NUM(p->n_park_tmo);
  PUT("); CPU 0 parked "); NUM((uint64_t)p->idle0_us / 1000); PUT(" ms");
  /* the five asked most: "r0x40c 1234" a register, "op 77 56" an opcode */
  {
    static const char hx[] = "0123456789abcdef";
    int done[5] = { -1, -1, -1, -1, -1 };
    for (int n = 0; n < 5; n++) {
      int best = -1; u32 bv = 0;
      for (int i = 0; i < 1024; i++) {
        int taken = 0;
        for (int j = 0; j < n; j++) if (done[j] == i) taken = 1;
        if (!taken && asked_what[i] > bv) { bv = asked_what[i]; best = i; }
      }
      if (best < 0) break;
      done[n] = best;
      PUT(n ? ", " : "; most asked: ");
      if (best == 1023) PUT("other");
      else if (best >= 512) { PUT("op "); NUM(best - 512); }
      else { char a_[8]; u32 v_ = (u32)best << 2; a_[0] = 'r'; a_[1] = '0'; a_[2] = 'x'; a_[3] = hx[(v_ >> 8) & 15]; a_[4] = hx[(v_ >> 4) & 15]; a_[5] = hx[v_ & 15]; a_[6] = 0; PUT(a_); }
      PUT(" "); NUM(bv);
    }
  }
#undef PUT
#undef NUM
  *o = 0;
}

/* the machine stopped: every other CPU leaves its loop */
void par_shutdown(smp *s) {
  par *p = s->par;
  ST(p->halt, 1);
  for (int k = 1; k < s->n; k++) kick(p, k);
}
/* how many of its CPUs past 0 are still in their loops */
int par_aps(smp *s) { return LD(s->par->aps_in); }
/* the hypervisor's pause: CPUs past 0 wait after their slice, or go on */
void par_pause(smp *s, int on) {
  par *p = s->par;
  ST(p->paused, on ? 1 : 0);
  if (!on) for (int k = 1; k < s->n; k++) kick(p, k);
}
/* CPU 0 with nothing to run (a guest's worker: pc/hv.c): up to ms, at
 * most 10, the others answered meanwhile; ended early by an IPI for it */
void par_wait0(smp *s, int ms) { sleep_sync(s->par, ms > 0 ? ms : 1); }

/* ---- the debugger's (dbg.c, plan-debugger.md 3.4) ---- */
int par_dbg_stopping(smp *s) { return LD(s->par->dstop) != 0; }
/* CPU 0 parked in CWAI: woken, its caller to look again */
void par_dbg_unpark0(smp *s) {
  par *p = s->par; machine *m0 = s->cpu[0];
  if (m0->cpu_state != CPU_WAIT) return;
  m0->cpu_state = CPU_RUN;
  ST(p->c[0].wait_addr, 0);
  ST(p->c[0].state, S_RUN);
}
/* Every other CPU parked: each one running parks at its next slice; one
 * parked in CWAI or asleep is woken to, as an IPI wakes it. Their
 * requests answered meanwhile. How many did not park within 5 s, the
 * first nlate of them in late */
int par_dbg_stop_all(smp *s, int *late, int nlate) {
  par *p = s->par;
  ST(p->dstop, 1);
  par_dbg_unpark0(s);
  for (int k = 1; k < s->n; k++) kick(p, k);
  i64 t0 = plat_now_ms();
  for (;;) {
    int seen = LD(p->c[0].kick), n = 0;
    service(p);
    for (int k = 1; k < s->n; k++) {
      int st = state(p, k);
      if ((st == S_RUN || st == S_WAIT) && !LD(p->c[k].dpark)) { if (n < nlate) late[n] = k; n++; }
    }
    if (!n || plat_now_ms() - t0 >= 5000) return n;
    if (LD(p->door) == p->seen_door) plat_wait(p->proc[0], &p->c[0].kick, seen, 5);
  }
}
/* the debugger says go: every CPU runs on */
void par_dbg_go(smp *s) {
  par *p = s->par;
  ST(p->dstop, 0);
  __atomic_add_fetch(&p->depoch, 1, __ATOMIC_SEQ_CST);
  for (int k = 1; k < s->n; k++) kick(p, k);
}
/* one instruction on parked CPU k, run on its thread; requests answered
 * meanwhile */
int par_dbg_step(smp *s, int k, int *res) {
  par *p = s->par; pcpu *c = &p->c[k];
  if (!LD(c->dpark)) return -1;
  if (state(p, k) != S_RUN) return -2;
  ST(c->dcmd, 1);
  kick(p, k);
  i64 t0 = plat_now_ms();
  for (;;) {
    int seen = LD(p->c[0].kick);
    service(p);
    if (!LD(c->dcmd)) break;
    if (plat_now_ms() - t0 >= 10000) return -3;
    if (LD(p->door) == p->seen_door) plat_wait(p->proc[0], &p->c[0].kick, seen, 5);
  }
  *res = c->dres;
  return 0;
}
/* 0 off, 1 run, 2 wait, 3 halt, 4 busy: running, not parked for the debugger */
int par_dbg_state(smp *s, int k) {
  par *p = s->par;
  int st = state(p, k);
  if (st == S_OFF) return 0;
  if (st == S_HALT) return 3;
  if (!LD(p->c[k].dpark)) return 4;
  return st == S_WAIT ? 2 : 1;
}
