/* mmu.c -- paged virtual memory with protection, for C4IX: libjs/mmu.js
 * in C (docs/c4ix-mmu.md), with arena.js's helpers for the kernel's map.
 *
 * A machine gets an MMU when the platform fits one (c4pc-host --mmu, or
 * --mmu on c4pc.elf's command line). It does nothing until the guest
 * turns it on through its registers, and then only in user mode: kernel
 * mode runs the engine's own loop, untranslated, and user mode runs
 * run_user below, which translates every fetch, load and store through
 * the guest's page tables -- two levels of 1,024 words, the i386's shape.
 * Translations are cached in three arrays indexed by virtual page (read,
 * write, fetch), and two windows sit in front of them: the run of stack
 * pages around sp and the code page around pc.
 *
 * A fault is precise: the registers the trap saves are the faulting
 * instruction's, before it changed any. mmu.js throws FAULT from deep in
 * sys(), the FPU or a device; here the same places longjmp to the
 * innermost catch (u->jb), which each of mmu.js's try blocks sets.
 */
#include "c4pc.h"
#include "clib.h"

enum {
  MMU_CTL = 0x500, MMU_PTBR = 0x504, MMU_KSP = 0x508, MMU_FADDR = 0x50c, MMU_FINFO = 0x510,
  MMU_FPC = 0x514, MMU_INVLPG = 0x518, MMU_FLUSH = 0x51c, MMU_IOPM = 0x520, MMU_MISSES = 0x524,
  MMU_FAULTS = 0x528, MMU_MEMSIZE = 0x52c, MMU_UWIN = 0x530, MMU_UDIR = 0x534,
  MMU_TDIR = 0x538,
  /* the running task's word (plan-compat32): 32, its words are 4 bytes and
   * user mode is the 32-bit engine's loop, where this program has one
   * (c4pcw64.elf, c4pc-host64w); 0, the machine's own. Reads back what took */
  MMU_WMODE = 0x53c,
  /* the 64-bit tables' directory pages: 2, two in one run, 1,024 entries of
   * 2 MB, the two levels reaching 2 GB; else one, 1 GB, as at reset. Reads
   * back the pages with the mark 0x100 (an older c4pc's page 0 is memory
   * here, which reads back what was written: the kernel tells them apart),
   * 0 on a 32-bit machine (C4IX mmu.c mmu_dir2) */
  MMU_DIRPAGES = 0x5c0, MMU_DIRMARK = 0x100,
  /* plan-bigva B2, the 64-bit machine's alone (a 32-bit one reads them 0):
   * LEVELS, 3 for three levels of 512 entries (9 + 9 + 9 + 12 bits, 512 GB),
   * else two, as at reset; reads back the levels with the mark, as DIRPAGES.
   * VTOP, with three: where user addresses end (a page multiple; 0, or past
   * 512 GB: there). ASID: the space the next PTBR is, 0-4095 (ASID_MASK),
   * whose translations past the arrays (stlb) a PTBR write keeps from then
   * on; with ASID_FLUSH, that space's are dropped first, as when the kernel
   * gives the number to another space. Reads back the running ASID */
  MMU_LEVELS = 0x5c4, MMU_VTOP = 0x5c8, MMU_ASID = 0x5cc,
};
enum { PTE_P = 1, PTE_W = 2, PTE_U = 4, PTE_X = 8, PTE_A = 0x20, PTE_D = 0x40 };
/* what a fault was (FINFO): the access, and whether the page was there.
 * DMA: a device's, at an address the task gave it (dma_check) */
enum { FK_READ = 1, FK_WRITE = 2, FK_FETCH = 4, FK_PRESENT = 8, FK_DMA = 32 };
/* page 0's windows a user task may use (IOPM). At reset all of them */
enum { IOPM_ROM = 1, IOPM_DEV = 2, IOPM_GUI = 4, IOPM_SND = 8, IOPM_LOCAL = 16, IOPM_LOCALW = 32, IOPM_ALL = 63 };

/* virtual pages the arrays cache: the user window and below -- 512 MB
 * for an arena of 256 MB or less, whose window is at 256 MB; past that,
 * C4IX puts the window at the next 256 MB past memory (src/c4ix/mmu.c
 * mmu_wbase), and the arrays reach its end. Set by the first mmu_new,
 * and every MMU after it has arrays as long: a page past it is not
 * cached, only slower */
static u32 mmu_limit;
/* ... and the arrays' length is the MMU's own too (u->limit), which is what
 * c4pcw64.elf's 32-bit copy reads: the MMU it runs a 32-bit task on is the
 * 64-bit engine's, made by the other copy's mmu_new (plan-compat32) */
#ifdef C4PC_WSECOND
#define LIMIT (u->limit)
#else
#define LIMIT mmu_limit
#endif

/* plan-compat32: a 32-bit task's user mode on a 64-bit machine is the
 * 32-bit copy's loop (w32_mmu_run_compat, where the program has the copy:
 * c4pcw64.elf, c4pc-host64w; a weak name, 0 where it has not, and then
 * MMU_WMODE takes no 32). The debugger's loops are this engine's alone:
 * a 32-bit task runs the plain one under it too (plan-compat32 Q7) */
#if !defined(C4PC_WSECOND) && WB == 8
#define COMPAT_WORD 1
extern int w32_mmu_run_compat(mmu *u, i64 max_cycles) __attribute__((weak));
#define COMPAT_OK (w32_mmu_run_compat != 0)
#define USER_RUN(u, n) ((u)->w32 ? w32_mmu_run_compat(u, n) : run_user(u, n))
#define USER_RUN_DBG(u, n) ((u)->w32 ? w32_mmu_run_compat(u, n) : run_user_dbg(u, n))
#else
#define COMPAT_OK 0
#define USER_RUN(u, n) run_user(u, n)
#define USER_RUN_DBG(u, n) run_user_dbg(u, n)
#endif
/* pages the stack window grows by each way, and the code window */
#define STACK_GROW 16
#define CODE_GROW 256
/* code windows kept */
#define CODE_WINS 4

/* the double FPU sub-ops' address operands (fpu.js FPU_A, FPU_B, FPU_R) */
#define FPU_A 0x2af
#define FPU_B 0x02f
#define FPU_R 0x14f

/* ---------------------------------------------------------------- */
/* a fault: to the innermost catch. A device's use of the task's space
 * (dma_ctx) ends with it, as mmu.js's finally blocks end it */
__attribute__((noreturn, noinline)) static void fault(mmu *u) {
  u->m->dma_ctx = 0;
  u->m->dbg_how = 0;                    /* an accelerator's or a device's, if it was one */
  if (!u->jb) plat_fatal("c4pc: an MMU fault with nothing to catch it");
  c4_longjmp(*(c4_jmp_buf *)u->jb, 1);
}

/* The tables: a page of words each, 1,024 entries of 4 bytes on the 32-bit
 * machine (the i386's shape), 512 of 8 on the 64-bit, whose directory entry
 * covers 2 MB, and the two levels 1 GB: past that nothing is mapped
 * (docs/c4pc-64.md; src/c4ix/mmu.c MMU_PTES, MMU_DSHIFT).
 *
 * c4pcw64.elf's 32-bit copy (C4PC_WSECOND) walks either shape, by the MMU's
 * pte64 (plan-compat32): a 32-bit guest's tables, or -- a 32-bit task on a
 * 64-bit machine -- the 64-bit kernel's, an entry read whole (8 bytes) and
 * indexed in 8-byte words, however wide this copy's word. The macros take
 * the machine for that; in every other build they are the constants they
 * were, and the code the same */
#if WB == 8 && !defined(C4PC_WSECOND)
#define DIR2(m) ((m)->mmu && (m)->mmu->dir2)
#define T64(m) 1
#elif !defined(C4PC_WSECOND)
#define DIR2(m) 0
#define T64(m) 0
#endif
/* three levels (MMU_LEVELS 3): 64-bit tables only; and where user addresses
 * end then (MMU_VTOP, 0 for the reach). A 32-bit machine has two always */
#if WB == 8 || defined(C4PC_WSECOND)
#define HAS_STLB 1
#define LEVELS3(m) (T64(m) && (m)->mmu && (m)->mmu->levels > 2)
#define VA_REACH3 ((uint64_t)1 << 39)
#define VA_TOP3(m) ((m)->mmu->vtop ? (m)->mmu->vtop : VA_REACH3)
#else
#define HAS_STLB 0
#define LEVELS3(m) 0
#endif
#ifdef C4PC_WSECOND
#define T64(m) ((m)->mmu && (m)->mmu->pte64)
#define DIR2(m) (T64(m) && (m)->mmu->dir2)
#define PT_SH(m) (T64(m) ? 3 : 2)
#define PT_N(m) (4096 >> PT_SH(m))
#define PT_DSHIFT(m) (24 - PT_SH(m))
/* two levels of 8-byte entries reach 1 GB (a third, plan-bigva, more: its
 * walk is one function for both copies then, levels from the MMU) */
#define VA_OK(m, va) (!T64(m) ? ((uint64_t)(va) >> 32) == 0 : LEVELS3(m) ? (uint64_t)(va) < VA_TOP3(m) : \
                       ((uint64_t)(va) >> (30 + (m)->mmu->dir2)) == 0)
#define ENT(m, i) (T64(m) ? ((const int64_t *)(m)->u8)[i] : (int64_t)(m)->w[i])
#define ENT_SET(m, i, v) do { if (T64(m)) ((int64_t *)(m)->u8)[i] = (v); else (m)->w[i] = (word)(v); } while (0)
#define ENT_N(m) ((m)->size >> PT_SH(m))
#else
#define PT_SH(m) WSH
#define PT_N(m) (4096 / WB)
#define PT_DSHIFT(m) (22 - (WB >> 3))
#if WB == 8
#define VA_OK(m, va) (LEVELS3(m) ? (uint64_t)(va) < VA_TOP3(m) : ((uint64_t)(va) >> (30 + DIR2(m))) == 0)
#else
#define VA_OK(m, va) (((uint64_t)(va) >> 32) == 0)
#endif
#define ENT(m, i) ((m)->w[i])
#define ENT_SET(m, i, v) ((m)->w[i] = (v))
#define ENT_N(m) ((m)->size >> WSH)
#endif
/* a directory's entries: a page's, or at 64 bits two pages' with
 * MMU_DIRPAGES 2 (the WSECOND copy walks the 64-bit kernel's tables so too) */
#define PD_N(m) (PT_N(m) << DIR2(m))
#define PDE_AT(m, dir, va) (((uword)(dir) >> PT_SH(m)) + (((uword)(va) >> PT_DSHIFT(m)) & (PD_N(m) - 1)))
#define PTE_AT(m, pt, va) (((uword)(pt) >> PT_SH(m)) + (((uword)(va) >> 12) & (PT_N(m) - 1)))

/* an entry of the tables by index, 0 past the arena's end (a typed array's read) */
static inline wfield rdw(machine *m, uword idx) { return idx < ENT_N(m) ? ENT(m, idx) : 0; }

/* ---------------------------------------------------------------- */
/* The walk, every one of them (plan-bigva B2): the index of va's entry, in
 * the tables' entries, in the space whose directory is at dir; -1 where a
 * level has nothing, or va is past the space's reach. Two levels, as
 * PDE_AT and PTE_AT have them; three at 64 bits with MMU_LEVELS 3, a
 * directory page of 1 GB entries over pages of 2 MB ones, over the tables */
static inline uword next_table(machine *m, wfield e) {
  u32 t = (uword)e & ~4095u;
  return (e & 1) && (i64)t + 4096 <= m->size ? t : 0;
}
static inline __attribute__((always_inline)) i64 walk(machine *m, u32 dir, uva va) {
  if (!dir || !VA_OK(m, va)) return -1;
  uword pt;
#if HAS_STLB
  if (LEVELS3(m)) {
    uword mid = next_table(m, rdw(m, ((uword)dir >> 3) + (uword)((va >> 30) & 511)));
    if (!mid) return -1;
    pt = next_table(m, rdw(m, (mid >> 3) + (uword)((va >> 21) & 511)));
    if (!pt) return -1;
    return (i64)((pt >> 3) + (uword)((va >> 12) & 511));
  }
#endif
  pt = next_table(m, rdw(m, PDE_AT(m, dir, va)));
  if (!pt) return -1;
  return PTE_AT(m, pt, va);
}

/* the kernel's map (arena.js): the word of the entry for va in the space
 * whose directory is at dir, or -1 */
i64 pte_word(machine *m, u32 dir, uva va) { return walk(m, dir, va); }
word kernel_pte(machine *m, u32 udir, uva x) {
  i64 w = pte_word(m, udir, x);
  return w < 0 ? 0 : ENT(m, w);
}
/* the memory at user address x by the kernel's map, the page pinned
 * unless PIN is 0; -1 if it maps nothing there. A page the map marks
 * PTE_ALIAS (a fork's copies) is where the running task's own directory
 * (tdir) has it, if it has it; the pin is the kernel's map's */
i64 kernel_phys(machine *m, u32 udir, uva x, int pin) {
  i64 w = pte_word(m, udir, x);
  if (w < 0) return -1;
  wfield pte = ENT(m, w), f = pte;
  if ((pte & PTE_ALIAS) && m->tdir) {
    i64 t = pte_word(m, m->tdir, x);
    if (t >= 0 && (ENT(m, t) & 1)) f = ENT(m, t);
  }
  if (!(f & 1) || (i64)((uword)f & ~4095u) + 4096 > m->size) return -1;
  if (pin && !(pte & PTE_PIN)) ENT_SET(m, w, pte | PTE_PIN);
  return ((uword)f & ~4095u) | (x & 4095);
}

/* the entry for va in the space at ptbr: 0 when there is none */
static wfield pte_of(machine *m, u32 ptbr, uva va) {
  i64 w = walk(m, ptbr, va);
  return w < 0 ? 0 : ENT(m, w);
}

/* Where [addr, addr + len) is, for a device, in the space at ptbr: every
 * page of it user mode's to read (and write), one run of memory, and the
 * physical address of addr returned. Else -1, and dma_bad says where it
 * went wrong and dma_bad_pte what the entry there was. UDIR: the kernel's
 * map, whose pages a device's use pins (0: not pinned), and so are the
 * entries of the space walked (plan-procspace P3: the kernel goes by a
 * page's own space's entry) */
static uva dma_bad; static wfield dma_bad_pte;
static i64 dma_phys(machine *m, u32 ptbr, uva addr, word len, int write, u32 udir) {
  if (len < 1) len = 1;
  uint64_t end = addr + (uint64_t)len;
  /* user addresses end at the tables' reach: 4 GB with 4-byte entries, the
   * 64-bit tables' far end (512 GB) else, where the walk refuses what is
   * past its own (B2: it was 4 GB at either) */
  uint64_t top = T64(m) ? (uint64_t)1 << 39 : (uint64_t)1 << 32;
  if (addr < 0x1000 || end > top || end < addr) { dma_bad = addr; dma_bad_pte = 0; return -1; }
  wfield need = PTE_P | PTE_U | (write ? PTE_W : 0);
  i64 pa = -1; u32 next = 0;
  for (uint64_t va = addr & ~(uint64_t)4095; va < end; va += 4096) {
    wfield pte = pte_of(m, ptbr, va); u32 f = (uword)pte & ~4095u;
    if ((pte & need) != need || (i64)f + 4096 > m->size || (pa >= 0 && f != next)) {
      dma_bad = va < addr ? addr : (uva)va; dma_bad_pte = pte; return -1;
    }
    if (pa < 0) pa = f | (u32)(addr & 4095);
    next = f + 4096;
  }
  /* a page a device has used stays in memory (C4IX keeps it out of swap) */
  if (udir) for (uint64_t va = addr & ~(uint64_t)4095; va < end; va += 4096) {
    kernel_phys(m, udir, va, 1);
    i64 w = walk(m, ptbr, (uva)va);
    if (w >= 0 && !(ENT(m, w) & PTE_PIN)) ENT_SET(m, w, ENT(m, w) | PTE_PIN);
  }
  return pa;
}
static word dma_kind(int write) { return (write ? FK_WRITE : FK_READ) | FK_DMA | (dma_bad_pte & PTE_P ? FK_PRESENT : 0); }

/* ---------------------------------------------------------------- */
/* The translations past the arrays (plan-bigva B2): virtual pages from
 * LIMIT up, in a table of STLB_SETS sets of STLB_WAYS, made on the first
 * one (most machines never have one: 1 MB a CPU). An entry is a page's
 * frame and what it may be used for (STLB_R, _W, _X, as the arrays have
 * it, and STLB_NX, known not runnable), tagged with the generation of
 * the space it was filled in: cgen, the running ASID's. A flush of every
 * space moves floor past every generation handed out, one of a space gives
 * it a new one, and neither touches the table. A generation is never
 * handed out twice, so an entry needs no ASID of its own; when they wear
 * round the table is cleared */
#if HAS_STLB
enum { STLB_SETS = 16384, STLB_WAYS = 4, STLB_R = 1, STLB_W = 2, STLB_X = 4, STLB_NX = 8 };
enum { ASID_MASK = 0xfff, ASID_FLUSH = 0x1000 };
#define STLB_SET(v) ((u32)((v) ^ ((v) >> 14)) & (STLB_SETS - 1))
static u32 stlb_newgen(mmu *u) {
  if (u->gen >= 0xfffffff0u) {
    if (u->stlb) memset(u->stlb, 0, (size_t)STLB_SETS * STLB_WAYS * sizeof *u->stlb + STLB_SETS);
    memset(u->agen, 0, (ASID_MASK + 1) * sizeof *u->agen);
    u->gen = 0; u->floor = 0;
  }
  return ++u->gen;
}
/* the running ASID's generation, a new one if it has none since the last flush of all */
static void stlb_cur(mmu *u) {
  u32 g = u->agen[u->asid];
  if (g <= u->floor) { g = stlb_newgen(u); u->agen[u->asid] = g; }
  u->cgen = g;
}
static void stlb_flush_all(mmu *u) { u->floor = u->gen; stlb_cur(u); }
static inline struct stlb_e *stlb_find(mmu *u, uword v) {
  if (!u->stlb) return 0;
  struct stlb_e *e = u->stlb + (size_t)STLB_SET(v) * STLB_WAYS;
  for (int k = 0; k < STLB_WAYS; k++) if (e[k].vpn == (u32)v && e[k].gen == u->cgen) return e + k;
  return 0;
}
/* page v may also be used for RIGHTS, at frame (-1: not known, an NX's).
 * A new entry takes a way no generation can use any more (0, or one a flush
 * of all passed), else the set's next in turn: each set keeps its own turn
 * (a byte after the entries), so that two spaces filling the same pages
 * take a way each, and do not take each other's */
static void stlb_put(mmu *u, uword v, word frame, u32 rights) {
  if (!u->stlb) u->stlb = xmalloc((size_t)STLB_SETS * STLB_WAYS * sizeof *u->stlb + STLB_SETS);
  struct stlb_e *e = stlb_find(u, v);
  if (!e) {
    u32 set = STLB_SET(v);
    struct stlb_e *s = u->stlb + (size_t)set * STLB_WAYS;
    for (int k = 0; k < STLB_WAYS && !e; k++) if (s[k].gen <= u->floor) e = s + k;
    if (!e) { u8 *turn = (u8 *)(u->stlb + (size_t)STLB_SETS * STLB_WAYS) + set; e = s + (*turn & (STLB_WAYS - 1)); *turn = (u8)(*turn + 1); }
    e->vpn = (u32)v; e->gen = u->cgen; e->frame = -1; e->rights = 0;
  }
  e->rights |= rights;
  if (frame >= 0) e->frame = (i32)frame;
}
/* the frame cached for v, for RIGHT; -1 if none (or, for STLB_X, -2: known not runnable) */
static inline word stlb_get(mmu *u, uword v, u32 right) {
  struct stlb_e *e = stlb_find(u, v);
  if (!e) return -1;
  if (e->rights & right) return e->frame;
  return right == STLB_X && (e->rights & STLB_NX) ? -2 : -1;
}
static void stlb_drop(mmu *u, uword v) { struct stlb_e *e = stlb_find(u, v); if (e) e->gen = 0; }
#endif

static void flush(mmu *u);
#if HAS_STLB
static void flush_arrays(mmu *u);
#else
#define flush_arrays flush             /* the arrays are all there is */
#endif
static void reset(mmu *u) {
  u->on = 0;
  u->m->uwin = 0; u->m->udir = 0;
  u->general = 0;
  u->ptbr = 0; u->ksp = 0; u->iopm = IOPM_ALL;
  u->faddr = 0; u->finfo = 0; u->fpc = 0;
  u->ncwins = 0;
#if HAS_STLB
  u->asid = 0; u->tagged = 0;
#endif
  flush(u);
}

/* a fault a device found for this task on CPU 0, raised here (par.c) */
void mmu_rethrow(mmu *u) { fault(u); }

/* off, as at power-on and when a CPU is started (smp.c) */
void mmu_reset(mmu *u) { reset(u); }

/* plan-bigva: a 64-bit C4IX puts its user window above memory. With three
 * levels (MMU_LEVELS, plan-procspace P5) it is there at any memory size, to
 * 512 GB, but a 32-bit program's addresses end at 2 GB (they are ints), and
 * the window must start below that for it (src/c4ix/mmu.c mmu_wbase); with
 * two-page directories (MMU_DIRPAGES) the window must end by 2 GB. So a
 * 64-bit machine with an MMU is laid out in its first 1.75 GB, and says so
 * (plan-procspace Q5). --all-memory (c4pc-host, c4pc's arguments) keeps all
 * of it: no 32-bit programs then. Once, outside c4pcw64.elf's 32-bit copy */
#ifndef C4PC_WSECOND
int mmu_all_memory;
#endif
#if WB == 8 && !defined(C4PC_WSECOND)
enum { MMU_FIT = 0x70000000u };
static const char *mb_str(char *b, u32 v) {
  char t[12]; int n = 0, k = 0;
  do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v && n < 11);
  while (n) b[k++] = t[--n];
  b[k] = 0;
  return b;
}
static void fit_window(machine *m) {
  char b[12];
  if (mmu_all_memory || m->size <= MMU_FIT) return;
  machine_emits(m, "c4pc: the 64-bit C4IX uses 1792 MB of this machine's ");
  machine_emits(m, mb_str(b, m->size >> 20));
  machine_emits(m, " MB, so that its user window starts under 2 GB, where 32-bit programs' "
                   "addresses end; --all-memory keeps all of it, with no 32-bit programs\n");
  m->size = MMU_FIT;
  m->stack_top = MMU_FIT - ARGS_RESERVE;
}
#endif

mmu *mmu_new(machine *m) {
  mmu *u = xmalloc(sizeof *u);
  u->m = m;
#if WB == 8 && !defined(C4PC_WSECOND)
  fit_window(m);
#endif
  if (!mmu_limit) {
    u32 win = 0x10000000u;
    if (m->size > win) win = (u32)(((uint64_t)m->size + 0x0FFFFFFFu) & ~(uint64_t)0x0FFFFFFFu);
    if (win > 0x70000000u) win = 0x70000000u;
    /* ... and C4IX's window runs to 1 GB where it starts below (src/c4ix/mmu.c
     * mmu_init, plan-bigva B1): the arrays reach that far at least */
    u32 end = win + 0x10000000u;
    if (end < 0x40000000u) end = 0x40000000u;
#if WB == 8 && !defined(C4PC_WSECOND)
    /* ... and to 2 GB where C4IX's window goes above 768 MB of memory, with
     * two-page directories (MMU_DIRPAGES): 512 K pages, 8.5 MB a CPU */
    if (m->size > 0x30000000u) end = 0x80000000u;
#endif
    mmu_limit = end >> 12;
  }
#if defined(COMPAT_WORD) || defined(C4PC_WSECOND)
  u->limit = mmu_limit;
#endif
#ifdef COMPAT_WORD
  /* the tables' shape for c4pcw64.elf's 32-bit copy, and where its traps
   * go: this engine's (plan-compat32). Every other MMU has them 0
   * (xmalloc's zeros): a 32-bit machine's own, the mixed guests' too */
  u->pte64 = 1; u->levels = 2;
  u->ktrap = eng_trap;
#endif
  u->rd = xmalloc(LIMIT * 4); u->wr = xmalloc(LIMIT * 4); u->ex = xmalloc(LIMIT * 4);
  for (u32 v = 0; v < LIMIT; v++) u->rd[v] = u->wr[v] = u->ex[v] = -1;
  u->nx = xmalloc(LIMIT);
  u->log = xmalloc(LIMIT * 4);
#if HAS_STLB
  u->agen = xmalloc((ASID_MASK + 1) * sizeof *u->agen);
  stlb_cur(u);
#endif
  m->mmu = u;
  reset(u);
  return u;
}
/* M's MMU and its tables given back (a hypervisor's guest, halted, whose
 * machine is kept for its counts: pc/hv.c release). Each start makes an
 * MMU of its own, 4-9 MB of tables a CPU; kept, they leaked at every stop
 * and walled off the arena's hole beside them */
void mmu_free(machine *m) {
  mmu *u = m->mmu;
  if (!u) return;
  m->mmu = 0;
  if (m->dma_ctx == u) m->dma_ctx = 0;   /* (a syscall's, over by a halt: never left, but never dangling) */
  xfree(u->rd); xfree(u->wr); xfree(u->ex); xfree(u->nx); xfree(u->log);
#if HAS_STLB
  xfree(u->agen);
  xfree(u->stlb);
#endif
  xfree(u);
}

void mmu_forget(mmu *u) { flush(u); }
#if HAS_STLB
/* every translation: the arrays', and past them every space's */
static void flush(mmu *u) {
  flush_arrays(u);
  stlb_flush_all(u);
}
#endif
/* the arrays' (and the windows'): what a PTBR write clears, whatever the ASID */
static void flush_arrays(mmu *u) {
  for (u32 k = 0; k < u->nlog; k++) { i32 v = u->log[k]; u->rd[v] = -1; u->wr[v] = -1; u->ex[v] = -1; u->nx[v] = 0; }
  u->nlog = 0;
  u->ncwins = 0;
  u->s_lo = u->s_len = u->s_off = 0;
  u->c_lo = u->c_len = u->c_off = 0;
}

static void invlpg(mmu *u, word va) {
  uword v = (uword)va >> 12;
  if (v < LIMIT) { u->rd[v] = -1; u->wr[v] = -1; u->ex[v] = -1; u->nx[v] = 0; }
#if HAS_STLB
  else stlb_drop(u, v);
#endif
  u->ncwins = 0;
  u->s_lo = u->s_len = u->s_off = 0;
  u->c_lo = u->c_len = u->c_off = 0;
}

/* ---------------------------------------------------------------- */
/* the registers, at 0x500: kernel mode's (user mode's accesses below
 * 0x1000 come through low_ok and never reach them) */
word mmu_read32(mmu *u, word x) {
  machine *m = u->m;
  switch (x & ~3) {
    case MMU_CTL: return u->on ? 3 : 1;
    case MMU_PTBR: return u->ptbr;
    case MMU_KSP: return u->ksp;
    case MMU_FADDR: return u->faddr;
    case MMU_FINFO: return u->finfo;
    case MMU_FPC: return u->fpc;
    case MMU_IOPM: return u->iopm;
    case MMU_MISSES: { word n = u->misses; u->misses = 0; return n; }
    case MMU_FAULTS: return u->faults;
    case MMU_MEMSIZE: return (word)m->size;
    case MMU_UWIN: return (word)m->uwin;
    case MMU_UDIR: return (word)m->udir;
    case MMU_TDIR: return (word)m->tdir;
#ifdef COMPAT_WORD
    case MMU_WMODE: return u->w32 ? 32 : 0;
#endif
#if WB == 8 && !defined(C4PC_WSECOND)
    case MMU_DIRPAGES: return MMU_DIRMARK | (u->dir2 ? 2 : 1);
    case MMU_LEVELS: return MMU_DIRMARK | (u->levels > 2 ? 3 : 2);
    case MMU_VTOP: return (word)u->vtop;
    case MMU_ASID: return (word)u->asid;
#endif
  }
  return 0;
}
void mmu_write32(mmu *u, word x, word v) {
  machine *m = u->m;
  switch (x & ~3) {
    case MMU_CTL: u->on = (v & 1) != 0; flush(u); return;
    /* a PTBR write clears the arrays; past them, every space's too, until
     * the kernel names its spaces (MMU_ASID), and then none */
#if HAS_STLB
    case MMU_PTBR: u->ptbr = v & ~4095; if (u->tagged) flush_arrays(u); else flush(u); return;
#else
    case MMU_PTBR: u->ptbr = v & ~4095; flush(u); return;
#endif
    case MMU_KSP: u->ksp = v & ~3; return;
    case MMU_INVLPG: invlpg(u, v); return;
    case MMU_FLUSH: flush(u); return;
    case MMU_IOPM: u->iopm = v; return;
    /* the user window: where user addresses start (engine.c kpa) */
    case MMU_UWIN: m->uwin = (uword)v & ~4095u; return;
    case MMU_UDIR: m->udir = (uword)v & ~4095u; return;
    /* the running task's directory: where a PTE_ALIAS page is (kernel_phys) */
    case MMU_TDIR: m->tdir = (uword)v & ~4095u; return;
    /* only where there is a 32-bit engine to run the task (COMPAT_OK); a
     * 32-bit machine has no such register, as before */
#ifdef COMPAT_WORD
    case MMU_WMODE: u->w32 = v == 32 && COMPAT_OK; flush(u); return;
#endif
#if WB == 8 && !defined(C4PC_WSECOND)
    case MMU_DIRPAGES: u->dir2 = v == 2; flush(u); return;
    case MMU_LEVELS: u->levels = v == 3 ? 3 : 2; flush(u); return;
    case MMU_VTOP: {
      uint64_t t = (uint64_t)v & ~(uint64_t)4095;
      u->vtop = t >= VA_REACH3 ? 0 : t;
      flush(u);
      return;
    }
    case MMU_ASID: {
      u32 a = (u32)v & ASID_MASK;
      u->tagged = 1;
      if (v & ASID_FLUSH) u->agen[a] = 0;
      /* the arrays are no space's: another space's ASID clears them, as its PTBR will */
      if (a != u->asid) flush_arrays(u);
      u->asid = a;
      stlb_cur(u);
      return;
    }
#endif
  }
}

/* ---------------------------------------------------------------- */
/* translation: the entry for va, without side effects (0: none) */
static wfield probe(mmu *u, uva va) {
  machine *m = u->m;
  i64 w = walk(m, (u32)(uword)u->ptbr, va);
  u->pte_at = (word)w;
  return w < 0 ? 0 : ENT(m, w);
}

/* v's entries are about to be set: logged, so that a flush clears them */
static void logv(mmu *u, u32 v) {
  if (u->nlog == LIMIT) {
    for (u32 k = 0; k < LIMIT; k++) { u->rd[k] = u->wr[k] = u->ex[k] = -1; u->nx[k] = 0; }
    u->nlog = 0;
  }
  u->log[u->nlog++] = (word)v;
}

/* the physical page for an access of this kind at va, filling the arrays;
 * or -1, with the fault recorded (FADDR, FINFO, FPC) for raise */
static word xlate(mmu *u, word va, int kind) {
  machine *m = u->m;
  wfield pte = probe(u, (uword)va);
  u32 frame = (uword)pte & ~4095u;
  if ((pte & 5) != 5 || (i64)frame + 4096 > m->size ||
      (kind == FK_WRITE && !(pte & PTE_W)) || (kind == FK_FETCH && !(pte & PTE_X))) {
    u->faddr = va;
    u->finfo = kind | ((pte & PTE_P) ? FK_PRESENT : 0);
    u->fpc = m->pc;
    u->faults++;
    return -1;
  }
  wfield npte = pte | PTE_A;
  if (kind == FK_WRITE) npte |= PTE_D;
  if (npte != pte) ENT_SET(m, u->pte_at, npte);
  u->misses++;
  uword v = (uword)va >> 12;
  if (v < LIMIT) {
    /* a frame the debugger watches is kept out (dbg.c): its loads or
     * stores take the slow way, which looks */
    u32 f = (frame >> 12) & 0xfffff;
    int set_r = !m->dbg_wpr || !m->dbg_wpr[f];
    /* written to only once it is dirty, so the first store sets D */
    int set_w = (npte & (PTE_W | PTE_D)) == (PTE_W | PTE_D) && (!m->dbg_wpw || !m->dbg_wpw[f]);
    if ((set_r || set_w || (npte & PTE_X)) && u->rd[v] < 0 && u->wr[v] < 0 && u->ex[v] < 0 && !u->nx[v]) logv(u, v);
    if (set_r) u->rd[v] = (word)frame;
    if (set_w) u->wr[v] = (word)frame;
    if (npte & PTE_X) u->ex[v] = (word)frame;
  }
#if HAS_STLB
  else {
    u32 f = (frame >> 12) & 0xfffff;
    int set_r = !m->dbg_wpr || !m->dbg_wpr[f];
    int set_w = (npte & (PTE_W | PTE_D)) == (PTE_W | PTE_D) && (!m->dbg_wpw || !m->dbg_wpw[f]);
    u32 r = (set_r ? STLB_R : 0) | (set_w ? STLB_W : 0) | (npte & PTE_X ? STLB_X : 0);
    if (r) stlb_put(u, v, (word)frame, r);
  }
#endif
  return (word)frame;
}

/* the physical page at va if user mode may run it, filled; -1 if not,
 * which is remembered until the next flush. Raises nothing */
static word x_page(mmu *u, word va) {
  if ((uword)va < 0x1000) return -1;
  uword v = (uword)va >> 12;
  if (v < LIMIT) {
    if (u->ex[v] >= 0) return u->ex[v];
    if (u->nx[v]) return -1;
  }
#if HAS_STLB
  else {
    word p = stlb_get(u, v, STLB_X);
    if (p >= 0) return p;
    if (p == -2) return -1;
  }
#endif
  wfield pte = probe(u, (uword)va);
  if ((pte & (PTE_P | PTE_U | PTE_X)) != (PTE_P | PTE_U | PTE_X)) {
    if (v < LIMIT) {
      if (u->rd[v] < 0 && u->wr[v] < 0) logv(u, v);
      u->nx[v] = 1;
    }
#if HAS_STLB
    else stlb_put(u, v, -1, STLB_NX);
#endif
    return -1;
  }
  return xlate(u, va, FK_FETCH);
}

/* the cached page, or a fill */
static word page(mmu *u, word va, int kind) {
  uword v = (uword)va >> 12;
  if (v < LIMIT) {
    word p = kind == FK_READ ? u->rd[v] : kind == FK_WRITE ? u->wr[v] : u->ex[v];
    if (p >= 0) return p;
  }
#if HAS_STLB
  else {
    word p = stlb_get(u, v, kind == FK_READ ? STLB_R : kind == FK_WRITE ? STLB_W : STLB_X);
    if (p >= 0) return p;
  }
#endif
  return xlate(u, va, kind);
}

static char *hex8(char *buf, uword v) {
  static const char h[] = "0123456789ABCDEF";
  buf[0] = '0'; buf[1] = 'x';
  for (int i = 0; i < 2 * WB; i++) buf[2 + i] = h[(v >> (4 * (2 * WB - 1) - 4 * i)) & 15];
  buf[2 + 2 * WB] = 0;
  return buf;
}

/* raise the recorded fault as TRAP_SEGV(FADDR): the machine's registers
 * are the faulting instruction's. With no handler the machine stops */
static void raise_(mmu *u) {
  machine *m = u->m;
  if (!m->trap_handler) {
    char a[24], b[24];
    const char *what = u->finfo & FK_WRITE ? "write to" : u->finfo & FK_FETCH ? "fetch from" : "read of";
    machine_emits(m, "libjs: page fault: "); machine_emits(m, what); machine_emits(m, " ");
    machine_emits(m, hex8(a, (uword)u->faddr)); machine_emits(m, " at pc "); machine_emits(m, hex8(b, (uword)u->fpc));
    machine_emits(m, ", and no trap handler. Halting.\n");
    m->vm = 0;
    eng_halt(m, -104);
    return;
  }
  eng_trap(m, TRAP_SEGV, u->faddr, m->trap_handler);
}

/* a fault found outside xlate: page 0 the IOPM refuses, or a fetch there */
static void refuse(mmu *u, word va, int kind) {
  u->faddr = va;
  u->finfo = kind;
  u->fpc = u->m->pc;
  u->faults++;
}

/* A device, reached by this task's load or store, about to use [addr,
 * addr + len): the task's own memory, or the fault it would have taken */
/* (c4pc-host --dma-transit N, for tests: every Nth check that would pass
 * refused all the same, its first page not mapped -- what a device finds
 * while C4IX moves the page, out of the task's space as it is copied
 * (src/c4ix/mmu.c mmu_move), and the kernel, which waited for the move,
 * finds it there again. C4IX runs the access again. A page is refused once
 * at most, as a move is over once it is done: one access may be many checks
 * (a flip's, a row at a time), every one made again when it runs again, and
 * refused every Nth time it would never be done. With N 1 every check is
 * refused, every time, and C4IX's tries must run out (test-c4pc-dmamove.sh).) */
#ifndef C4PC_WSECOND
int mmu_dma_transit;
u32 mmu_dma_refused;
static u32 dma_checks;
static u8 dma_moved[1u << 17];          /* a bit a page of 4 GB (past it, the page 4 GB lower's): refused once */
static int dma_transit(uva addr) {
  u32 pg = (u32)(addr >> 12) & 0xfffff;
  if (mmu_dma_transit == 1) return 1;
  if (__atomic_load_n(&dma_moved[pg >> 3], __ATOMIC_RELAXED) & (1u << (pg & 7))) return 0;
  if (__atomic_add_fetch(&dma_checks, 1, __ATOMIC_RELAXED) % (u32)mmu_dma_transit) return 0;
  return !(__atomic_fetch_or(&dma_moved[pg >> 3], (u8)(1u << (pg & 7)), __ATOMIC_RELAXED) & (1u << (pg & 7)));
}
#endif
i64 mmu_dma_check(mmu *u, uva addr, i32 len, int write, int pin) {
  machine *m = u->m;
  i64 pa = dma_phys(m, (uword)u->ptbr, addr, len, write, pin ? m->udir : 0);
#ifndef C4PC_WSECOND
  if (pa >= 0 && mmu_dma_transit > 0 && dma_transit(addr)) {
    __atomic_add_fetch(&mmu_dma_refused, 1, __ATOMIC_RELAXED);
    refuse(u, (word)addr, (write ? FK_WRITE : FK_READ) | FK_DMA);
    fault(u);
  }
#endif
  if (pa >= 0) return pa;
  refuse(u, (word)dma_bad, dma_kind(write));
  fault(u);
}

/* the bus, for user mode: a device it reaches checks the addresses it is
 * given against this task's space while the access lasts */
static word low_rd32(mmu *u, word x) {
  machine *m = u->m;
  if (m->smp && x >= LOCAL_BASE && x < LOCAL_END && (x & (WB - 1)) == 0) return m->local[(x - LOCAL_BASE) >> WSH];
  return eng_bus_rd32(m, (uword)x);
}
static word bus_rd32(mmu *u, word x) {
  u->m->dma_ctx = u;
  word v = low_rd32(u, x);
  u->m->dma_ctx = 0;
  return v;
}
static void bus_wr32(mmu *u, word x, word v) {
  u->m->dma_ctx = u;
  eng_bus_wr32(u->m, (uword)x, v);
  u->m->dma_ctx = 0;
}
static void bus_wr4(mmu *u, word x, word v) {
  u->m->dma_ctx = u;
  eng_bus_wr4(u->m, (uword)x, v);
  u->m->dma_ctx = 0;
}
static void bus_wr8(mmu *u, word x, word v) {
  u->m->dma_ctx = u;
  eng_bus_wr8(u->m, (uword)x, v & 0xff);
  u->m->dma_ctx = 0;
}

/* page 0 in user mode, where the IOPM allows */
static int low_ok(mmu *u, word x0, int kind) {
  u32 x = (uword)x0; word io = u->iopm;
  if (x < 0x100) return (io & IOPM_ROM) != 0 && kind == FK_READ;
  if (x < 0x200) return (io & IOPM_DEV) != 0;
  if (x < 0x400) return (io & IOPM_ROM) != 0 && kind == FK_READ;
  if (x < 0x480) return (io & IOPM_GUI) != 0;
  if (x < 0x500) return (io & IOPM_SND) != 0;
  if (x >= HV_BASE && x < HV_END) return (io & IOPM_DEV) != 0;   /* the hypervisor's (pc/hv.c) */
  if (x >= LOCAL_BASE && x < LOCAL_END) return (io & (kind == FK_READ ? IOPM_LOCAL : IOPM_LOCALW)) != 0;
  return 0;
}

/* ---------------------------------------------------------------- */
/* loads and stores for everything but the loop's inline paths: sys(), the
 * FPU, OPCD. A fault goes to the catch */
word mmu_ld8(mmu *u, word x) {
  if ((uword)x < 0x1000) {
    if (!low_ok(u, x, FK_READ)) { refuse(u, x, FK_READ | FK_PRESENT); fault(u); }
    if (u->m->smp && x >= LOCAL_BASE && x < LOCAL_END) return (int8_t)((u8 *)u->m->local)[x - LOCAL_BASE];
    return eng_bus_rd8s(u->m, (uword)x);
  }
  word p = page(u, x, FK_READ);
  if (p < 0) fault(u);
  if (u->m->dbg_wpr) dbg_wacc(u->m, (uword)p | ((uword)x & 4095), 1, 2, 0);
  return (int8_t)u->m->u8[(uword)p | ((uword)x & 4095)];
}
word mmu_ld32(mmu *u, word x) {
  if ((uword)x < 0x1000) {
    if (!low_ok(u, x, FK_READ)) { refuse(u, x, FK_READ | FK_PRESENT); fault(u); }
    return bus_rd32(u, x);
  }
  if (x & (WB - 1)) {
    uword w = 0;
    for (int k = 0; k < WB; k++) w |= (uword)(mmu_ld8(u, (word)((uword)x + (uword)k)) & 255) << (8 * k);
    return (word)w;
  }
  word p = page(u, x, FK_READ);
  if (p < 0) fault(u);
  if (u->m->dbg_wpr) dbg_wacc(u->m, (uword)p | ((uword)x & 4095), WB, 2, 0);
  return u->m->w[((uword)p | ((uword)x & 4095)) >> WSH];
}
void mmu_st8(mmu *u, word x, word v) {
  machine *m = u->m;
  if ((uword)x < 0x1000) {
    if (!low_ok(u, x, FK_WRITE)) { refuse(u, x, FK_WRITE | FK_PRESENT); fault(u); }
    if (m->smp && x >= LOCAL_BASE && x < LOCAL_END) { ((u8 *)m->local)[x - LOCAL_BASE] = (u8)v; return; }
    if (is_rom(x, 1)) { eng_rom_store(m, x, v & 0xff); return; }
    bus_wr8(u, x, v);
    return;
  }
  word p = page(u, x, FK_WRITE);
  if (p < 0) fault(u);
  if (m->dbg_wpw) dbg_wacc(m, (uword)p | ((uword)x & 4095), 1, 1, 0);
  m->u8[(uword)p | ((uword)x & 4095)] = (u8)v;
}
/* The physical address of the aligned word at X, for a write: an atomic's
 * (par.c), done on the arena's word with the host's atomics. A fault as
 * mmu_st32's; -1 for a word below 0x1000 or not aligned, which the caller
 * does the plain way */
word mmu_phys(mmu *u, word x) {
  if ((uword)x < 0x1000 || (x & (WB - 1))) return -1;
  word p = page(u, x, FK_WRITE);
  if (p < 0) fault(u);
  return (word)((uword)p | ((uword)x & 4095));
}
void mmu_st32(mmu *u, word x, word v) {
  machine *m = u->m;
  if ((uword)x < 0x1000) {
    if (!low_ok(u, x, FK_WRITE)) { refuse(u, x, FK_WRITE | FK_PRESENT); fault(u); }
    if (m->smp && x >= LOCAL_BASE && x < LOCAL_END && (x & (WB - 1)) == 0) { m->local[(x - LOCAL_BASE) >> WSH] = v; return; }
    if (is_rom(x, WB)) { eng_rom_store(m, x, v); return; }
    bus_wr32(u, x, v);
    return;
  }
  if (x & (WB - 1)) { for (int k = 0; k < WB; k++) mmu_st8(u, (word)((uword)x + (uword)k), v >> (8 * k)); return; }
  word p = page(u, x, FK_WRITE);
  if (p < 0) fault(u);
  if (m->dbg_wpw) dbg_wacc(m, (uword)p | ((uword)x & 4095), WB, 1, 0);
  m->w[((uword)p | ((uword)x & 4095)) >> WSH] = v;
}

/* LW, LWU and SW (docs/c4-32bit-access.md): four bytes, low first, at any
 * address; mmu_ld4's value is sign-extended, LW's. At a 32-bit word they
 * are mmu_ld32's and mmu_st32's own. At 64 bits an aligned access below
 * 0x1000 is a register's, whole, as mmu_ld32's is there; four bytes in one
 * page are one access; across a page edge they are four of mmu_ld8's or
 * mmu_st8's, and a fault at any of them is the instruction's */
word mmu_ld4(mmu *u, word x) {
  if (WB == 4) return mmu_ld32(u, x);
  machine *m = u->m;
  if ((uword)x < 0x1000) {
    if (!(x & 3) && !(m->smp && x >= LOCAL_BASE && x < LOCAL_END)) {
      if (!low_ok(u, x, FK_READ)) { refuse(u, x, FK_READ | FK_PRESENT); fault(u); }
      return (i32)bus_rd32(u, x);
    }
  } else if ((x & 4095) <= 4092) {
    word p = page(u, x, FK_READ);
    if (p < 0) fault(u);
    uword y = (uword)p | ((uword)x & 4095);
    if (m->dbg_wpr) dbg_wacc(m, y, 4, 2, 0);
    i32 v; memcpy(&v, m->u8 + y, 4);
    return v;
  }
  u32 v = 0;
  for (int k = 0; k < 4; k++) v |= (u32)(mmu_ld8(u, (word)((uword)x + (uword)k)) & 255) << (8 * k);
  return (i32)v;
}
void mmu_st4(mmu *u, word x, word v) {
  if (WB == 4) { mmu_st32(u, x, v); return; }
  machine *m = u->m;
  if ((uword)x < 0x1000) {
    if (!(x & 3) && !(m->smp && x >= LOCAL_BASE && x < LOCAL_END)) {
      if (!low_ok(u, x, FK_WRITE)) { refuse(u, x, FK_WRITE | FK_PRESENT); fault(u); }
      if (is_rom(x, 4)) { eng_rom_store(m, x, (i32)v); return; }
      bus_wr4(u, x, v);
      return;
    }
  } else if ((x & 4095) <= 4092) {
    word p = page(u, x, FK_WRITE);
    if (p < 0) fault(u);
    uword y = (uword)p | ((uword)x & 4095);
    if (m->dbg_wpw) dbg_wacc(m, y, 4, 1, 0);
    u32 w = (u32)v; memcpy(m->u8 + y, &w, 4);
    return;
  }
  for (int k = 0; k < 4; k++) mmu_st8(u, (word)((uword)x + (uword)k), v >> (8 * k));
}

/* ---------------------------------------------------------------- */
/* The block opcodes in user mode, a page at a time. A page the task may
 * not use faults part way, as a store loop would; what was done before it
 * stays done, and the instruction, run again once the kernel has brought
 * the page in, goes on from there (part) rather than from its first byte */
__attribute__((noinline)) static void block_part(mmu *u, word op, word sp, word d, word s, word n, word k) {
  u->part.has = 1; u->part.op = op; u->part.pc = u->m->pc; u->part.sp = sp; u->part.ptbr = u->ptbr;
  u->part.d = d; u->part.s = s; u->part.n = n; u->part.k = k;
}
__attribute__((noinline)) static void block_fault(mmu *u, void *outer, word op, word sp, word d, word s, word n, word k) {
  u->jb = outer;
  block_part(u, op, sp, d, s, n, k);
  fault(u);
}
int mmu_block(mmu *u, word op) {
  machine *m = u->m;
  u8 *const u8m = m->u8;
  word sp = m->sp;
  word d = mmu_ld32(u, sp + 2 * WB), s = mmu_ld32(u, sp + WB), n = mmu_ld32(u, sp);
  /* the same instruction again: same space, pc, stack and operands */
  volatile word k = 0;
  if (u->part.has && u->part.op == op && u->part.pc == m->pc && u->part.sp == sp && u->part.ptbr == u->ptbr &&
      u->part.d == d && u->part.s == s && u->part.n == n) k = u->part.k;
  u->part.has = 0;
  void *outer = u->jb;
  c4_jmp_buf jb;
  int lk = eng_lock_mark();
  if (c4_setjmp(jb)) { eng_lock_back(lk); block_fault(u, outer, op, sp, d, s, n, k); }   /* a fault in a load or store below */
  u->jb = &jb;
  if (op == OP_MSET) {
    word v = s & 0xff;
    while (k < n) {
      word x = (word)((uword)d + (uword)k);
      if ((uword)x < 0x1000) { mmu_st8(u, x, v); k = k + 1; continue; }
      word run = n - k < 4096 - (x & 4095) ? n - k : 4096 - (x & 4095);
      word p = page(u, x, FK_WRITE);
      if (p < 0) block_fault(u, outer, op, sp, d, s, n, k);
      if (m->dbg_wpw) dbg_wrange(m, (uword)p | ((uword)x & 4095), (uword)run, 1, DBG_HOW_MSET);
      memset(u8m + ((uword)p | ((uword)x & 4095)), v, (uword)run);
      k = k + run;
    }
    u->jb = outer;
    m->a = d;
    return STOP_BUDGET;
  }
  if (op == OP_MCMP) {
    word r = 0;
    for (; k < n; k = k + 1) {
      word c = (mmu_ld8(u, (word)((uword)d + (uword)k)) & 255) - (mmu_ld8(u, (word)((uword)s + (uword)k)) & 255);
      if (c) { r = c; break; }
    }
    u->jb = outer;
    m->a = r;
    return STOP_BUDGET;
  }
  /* MCPY: forward, byte by byte when the ranges overlap that way, else a
   * run at a time within both pages */
  if (n > 0) {
    if (d > s && (i64)d < (i64)s + n) {
      for (; k < n; k = k + 1) mmu_st8(u, (word)((uword)d + (uword)k), mmu_ld8(u, (word)((uword)s + (uword)k)));
    } else {
      while (k < n) {
        word x = (word)((uword)d + (uword)k), y = (word)((uword)s + (uword)k);
        if ((uword)x < 0x1000 || (uword)y < 0x1000) { mmu_st8(u, x, mmu_ld8(u, y)); k = k + 1; continue; }
        word run = n - k;
        if (4096 - (x & 4095) < run) run = 4096 - (x & 4095);
        if (4096 - (y & 4095) < run) run = 4096 - (y & 4095);
        word ps = page(u, y, FK_READ);
        if (ps < 0) block_fault(u, outer, op, sp, d, s, n, k);
        word pd = page(u, x, FK_WRITE);
        if (pd < 0) block_fault(u, outer, op, sp, d, s, n, k);
        if (m->dbg_wpw) dbg_wrange(m, (uword)pd | ((uword)x & 4095), (uword)run, 1, DBG_HOW_MCPY);
        if (m->dbg_wpr) dbg_wrange(m, (uword)ps | ((uword)y & 4095), (uword)run, 2, DBG_HOW_MCPY);
        memmove(u8m + ((uword)pd | ((uword)x & 4095)), u8m + ((uword)ps | ((uword)y & 4095)), (uword)run);
        k = k + run;
      }
    }
  }
  u->jb = outer;
  m->a = d;
  return STOP_BUDGET;
}

/* OPCD of one of the loop's own opcodes without an operand, in user mode:
 * engine.c's opcd over the translated loads and stores */
static void opcd(mmu *u, word op) {
  machine *mm = u->m;
  word sp = mm->sp, a = mm->a, x = 0;
  switch (op) {
    case OP_LEV: {
      word bp = mm->bp;
      word nbp = mmu_ld32(u, bp), npc = mmu_ld32(u, bp + WB);
      mm->bp = nbp; mm->pc = npc; sp = bp + 2 * WB;
      break;
    }
    case OP_LI: a = mmu_ld32(u, a); break;
    case OP_LC: a = mmu_ld8(u, a); break;
    case OP_SI: x = mmu_ld32(u, sp); mmu_st32(u, x, a); sp += WB; break;
    case OP_SC: x = mmu_ld32(u, sp); mmu_st8(u, x, a); sp += WB; a = (int8_t)a; break;
    case OP_LH: { word lo = mmu_ld8(u, a) & 255; a = lo | (word)((uword)mmu_ld8(u, (word)((uword)a + 1)) << 8); break; }
    case OP_LHU: { word lo = mmu_ld8(u, a) & 255; a = lo | ((mmu_ld8(u, (word)((uword)a + 1)) & 255) << 8); break; }
    case OP_SH: x = mmu_ld32(u, sp); mmu_st8(u, x, a); mmu_st8(u, (word)((uword)x + 1), a >> 8); sp += WB; break;
    case OP_LSR: x = mmu_ld32(u, sp); a = (word)((uword)x >> (a & (WBITS - 1))); sp += WB; break;
    case OP_LCU: a = mmu_ld8(u, a) & 255; break;
    case OP_LW: a = (i32)mmu_ld4(u, a); break;
    case OP_LWU: a = (word)(u32)mmu_ld4(u, a); break;
    case OP_SW: x = mmu_ld32(u, sp); mmu_st4(u, x, a); sp += WB; break;
    case OP_SXW: a = (word)(i32)a; break;
    case OP_PSH: mmu_st32(u, sp - WB, a); sp -= WB; break;
    case OP_LIP: a = mmu_ld32(u, a); mmu_st32(u, sp - WB, a); sp -= WB; break;
    case OP_ADDL: x = (word)((uword)mmu_ld32(u, sp) + (uword)a); a = mmu_ld32(u, x); sp += WB; break;
    case OP_POPA: a = mmu_ld32(u, sp); sp += WB; break;
    case OP_JMPA: mm->pc = a; break;
    case OP__JMP: mm->pc = mmu_ld32(u, sp); sp += WB; break;
    case OP__ADJ: sp = (word)((uword)sp + ((uword)mmu_ld32(u, sp) << WSH)); break;
    case OP_C4CY: a = (word)mm->cycle; break;
    default: {
      word t = mmu_ld32(u, sp); sp += WB;
      switch (op) {
        case OP_OR: a = t | a; break;
        case OP_XOR: a = t ^ a; break;
        case OP_AND: a = t & a; break;
        case OP_EQ: a = t == a; break;
        case OP_NE: a = t != a; break;
        case OP_LT: a = t < a; break;
        case OP_GT: a = t > a; break;
        case OP_LE: a = t <= a; break;
        case OP_GE: a = t >= a; break;
        case OP_SHL: a = (word)((uword)t << (a & (WBITS - 1))); break;
        case OP_SHR: a = t >> (a & (WBITS - 1)); break;
        case OP_ADD: a = (word)((uword)t + (uword)a); break;
        case OP_SUB: a = (word)((uword)t - (uword)a); break;
        case OP_MUL: a = (word)((uword)t * (uword)a); break;
        case OP_DIV: a = a == 0 ? 0 : a == -1 ? (word)((uword)0 - (uword)t) : t / a; break;
        case OP_MOD: a = a == 0 ? 0 : a == -1 ? 0 : t % a; break;
      }
    }
  }
  mm->sp = sp; mm->a = a;
}

/* the opcode at pc in user mode, for boundary's "TLEV is never
 * interrupted": -1 if it cannot be read */
word mmu_peek(mmu *u, word pc) {
  if ((uword)pc < 0x1000) return (uword)pc == TLEV_ADDR ? OP_TLEV : -1;
  uword v = (uword)pc >> 12;
  word p = v < LIMIT ? u->ex[v] : -1;
#if HAS_STLB
  if (v >= LIMIT) p = stlb_get(u, v, STLB_X);
#endif
  return p >= 0 ? u->m->w[((uword)p | ((uword)pc & 4095)) >> WSH] : -1;
}

/* ---------------------------------------------------------------- */
/* The loop's slow paths. Each is called with the machine's registers saved
 * as the instruction found them, and on a fault raises it: the caller
 * looks at m->mode, which the trap has made 0 */

/* the physical page at va if user mode may read and write it, filled (and
 * made dirty); -1, raising nothing, if not */
static word rw_page(mmu *u, word va) {
  if ((uword)va < 0x1000) return -1;
  uword v = (uword)va >> 12;
  if (v < LIMIT && u->wr[v] >= 0) return u->wr[v];
#if HAS_STLB
  if (v >= LIMIT) { word p = stlb_get(u, v, STLB_W); if (p >= 0) return p; }
#endif
  word pte = probe(u, (uword)va);
  if ((pte & (PTE_P | PTE_U | PTE_W)) != (PTE_P | PTE_U | PTE_W)) return -1;
  return xlate(u, va, FK_WRITE);
}

/* The stack window: [s_lo, s_lo + s_len) virtual, at s_off from physical,
 * pages user mode may read and write, around sp: kept if it still has a
 * word either side of sp, else made there, joined to the old one when they
 * are one run, and grown by up to STACK_GROW pages each way while the next
 * page follows on in physical memory. 0 if a word either side of sp is
 * not the task's to write */
/* always inline, as these four were when run_user was their one caller: it is now
 * compiled twice (mmu-loop.h), and its plain copy keeps them as it had them */
static inline __attribute__((always_inline)) int s_fix(mmu *u, word sp) {
  word lo = (sp - WB) & ~4095, hi = sp & ~4095;
  word p = rw_page(u, lo);
  if (p < 0) return 0;
  word off = p - lo;
  word wlo = lo, whi = lo + 4096;
  if (hi != lo) {
    word q = rw_page(u, hi);
    if (q < 0 || q - hi != off) return 0;
    whi = hi + 4096;
  }
  if (u->s_len && off == u->s_off && (i64)wlo <= (i64)u->s_lo + u->s_len && whi >= u->s_lo) {
    if (u->s_lo < wlo) wlo = u->s_lo;
    if (u->s_lo + u->s_len > whi) whi = u->s_lo + u->s_len;
  }
  for (int k = 0; k < STACK_GROW; k++) {
    word q = rw_page(u, wlo - 4096);
    if (q < 0 || q - (wlo - 4096) != off) break;
    wlo -= 4096;
  }
  for (int k = 0; k < STACK_GROW; k++) {
    word q = rw_page(u, whi);
    if (q < 0 || q - whi != off) break;
    whi += 4096;
  }
  u->s_lo = wlo; u->s_len = whi - wlo; u->s_off = off;
  return 1;
}

/* sp is outside the task's writable memory: the fault the next push or
 * pop would take, raised before the instruction runs */
static inline __attribute__((always_inline)) void stack_fault(mmu *u, word sp) {
  if (rw_page(u, sp - WB) < 0) refuse(u, sp - WB, FK_WRITE);
  else refuse(u, sp, FK_READ);
  raise_(u);
}

/* the catches: a fault in a load or store raises it (mmu.js sRd, pRd32 ...) */
#define CATCH_BEGIN(u) \
  void *outer_ = (u)->jb; c4_jmp_buf jb_; int lk_ = eng_lock_mark(); \
  if (c4_setjmp(jb_)) { eng_lock_back(lk_); (u)->jb = outer_; raise_(u); return 0; } \
  (u)->jb = &jb_;
#define CATCH_END(u) ((u)->jb = outer_)
__attribute__((noinline)) static word p_rd32(mmu *u, word x) { CATCH_BEGIN(u) word v = mmu_ld32(u, x); CATCH_END(u); return v; }
__attribute__((noinline)) static word p_rd8(mmu *u, word x) { CATCH_BEGIN(u) word v = mmu_ld8(u, x); CATCH_END(u); return v; }
__attribute__((noinline)) static int p_wr32(mmu *u, word x, word v) { CATCH_BEGIN(u) mmu_st32(u, x, v); CATCH_END(u); return 0; }
__attribute__((noinline)) static int p_wr8(mmu *u, word x, word v) { CATCH_BEGIN(u) mmu_st8(u, x, v); CATCH_END(u); return 0; }
/* a short, two bytes, low first: a fault at either raises it from the
 * instruction's start, which runs again from nothing (LH, SH) */
__attribute__((noinline)) static word p_rd16(mmu *u, word x) {
  CATCH_BEGIN(u)
  word lo = mmu_ld8(u, x) & 255;
  word v = lo | (word)((uword)mmu_ld8(u, (word)((uword)x + 1)) << 8);
  CATCH_END(u);
  return v;
}
__attribute__((noinline)) static int p_wr16(mmu *u, word x, word v) {
  CATCH_BEGIN(u)
  mmu_st8(u, x, v); mmu_st8(u, (word)((uword)x + 1), v >> 8);
  CATCH_END(u);
  return 0;
}
/* four bytes (LW, LWU, SW): a fault at any raises it from the instruction's
 * start, as p_rd16's does; p_rd4's value is sign-extended */
__attribute__((noinline)) static word p_rd4(mmu *u, word x) { CATCH_BEGIN(u) word v = mmu_ld4(u, x); CATCH_END(u); return v; }
__attribute__((noinline)) static int p_wr4(mmu *u, word x, word v) { CATCH_BEGIN(u) mmu_st4(u, x, v); CATCH_END(u); return 0; }
/* a frame word (bp-relative) or a stack word outside the window */
#define s_rd p_rd32
#define s_wr p_wr32

/* The code window: the run of pages around pc that may be run, mapped next
 * to each other in physical memory too, up to CODE_GROW pages each way.
 * c_len leaves out its last word, so that an instruction that starts
 * inside it has its operand inside too. The last CODE_WINS windows are
 * kept. Raises a fault (the caller looks at m->mode) if pc may not be run */
static inline __attribute__((always_inline)) void c_fill(mmu *u, word pc) {
  machine *m = u->m; i32 *w = u->cwins;
  if ((uword)pc < 0x1000) {
    /* the ROM's TLEV word, where trap frames return, and the CPUH word;
     * nothing else runs. The window is that word alone: c_len 0 */
    if ((uword)pc == TLEV_ADDR || (uword)pc == CPU_HALT_ADDR) {
      u->c_lo = pc; u->c_off = 0; u->c_len = 0;
      return;
    }
    refuse(u, pc, FK_FETCH); raise_(u); return;
  }
  for (int k = 0; k < u->ncwins; k++) {
    if ((uword)(pc - w[3 * k]) < (uword)w[3 * k + 1]) {
      u->c_lo = w[3 * k]; u->c_len = w[3 * k + 1]; u->c_off = w[3 * k + 2];
      return;
    }
  }
  word p = page(u, pc, FK_FETCH);
  if (p < 0) { raise_(u); return; }
  word vp = pc & ~4095, off = p - vp;
  word lo = vp, hi = vp + 4096;
  for (int k = 0; k < CODE_GROW; k++) {
    word q = x_page(u, lo - 4096);
    if (q < 0 || q - (lo - 4096) != off) break;
    lo -= 4096;
  }
  for (int k = 0; k < CODE_GROW; k++) {
    word q = x_page(u, hi);
    if (q < 0 || q - hi != off) break;
    hi += 4096;
  }
  u->c_lo = lo; u->c_off = off; u->c_len = hi - lo - WB;
  /* kept, the newest first */
  int n = u->ncwins < CODE_WINS ? u->ncwins++ : CODE_WINS - 1;
  memmove(w + 3, w, (size_t)(3 * n) * 4);
  w[0] = lo; w[1] = hi - lo - WB; w[2] = off;
  /* the last word of the window, whose operand would be past its end */
  if ((uword)(pc - u->c_lo) >= (uword)u->c_len && has_operand(m->w[((uword)p | ((uword)pc & 4095)) >> WSH])) {
    word q = page(u, pc + WB, FK_FETCH);
    if (q < 0) { raise_(u); return; }
    /* an operand across a page boundary into memory that is not next to
     * the opcode's: a fault */
    refuse(u, pc + WB, FK_FETCH | 16); raise_(u);
  }
}

/* ---------------------------------------------------------------- */
static int run_user(mmu *u, i64 max_cycles);
static int run_user_dbg(mmu *u, i64 max_cycles);

/* up to max_cycles, in whichever loop the mode calls for: kernel mode is
 * the engine's loop; a TLEV into user mode leaves it with STOP_SWITCH,
 * and a trap leaves this one the same way */
int mmu_run(mmu *u, i64 max_cycles) {
  machine *m = u->m;
  i64 end = m->cycle + max_cycles;
  for (;;) {
    i64 left = end - m->cycle;
    if (left <= 0) return STOP_BUDGET;
    int s = !(m->mode && u->on) ? eng_run_plain(m, left) : USER_RUN(u, left);
    if (s != STOP_SWITCH) return s;
  }
}
/* ... the debugger's (dbg.c): the loops' copies with its looks */
int mmu_run_dbg(mmu *u, i64 max_cycles) {
  machine *m = u->m;
  i64 end = m->cycle + max_cycles;
  for (;;) {
    i64 left = end - m->cycle;
    if (left <= 0) return STOP_BUDGET;
    int s = !(m->mode && u->on) ? eng_run_plain_dbg(m, left) : USER_RUN_DBG(u, left);
    if (s != STOP_SWITCH) return s;
  }
}

/* calls into sys() from user mode: a fault anywhere in it comes back here,
 * raised from the instruction's own registers */
__attribute__((noinline)) static int sys_user(mmu *u, word op, word ip, word sp, word bp, word a) {
  machine *m = u->m;
  void *outer = u->jb; c4_jmp_buf jb; int lk = eng_lock_mark();
  if (c4_setjmp(jb)) {
    eng_lock_back(lk);
    u->jb = outer;
    m->pc = ip; m->sp = sp; m->bp = bp; m->a = a;
    u->fpc = ip;
    raise_(u);
    return STOP_BUDGET;
  }
  u->jb = &jb;
  int s = eng_sys(m, op);
  u->jb = outer;
  return s;
}
/* ... and the c4str accelerators (accel_fast), the same way out: 0 done
 * (or faulted: FAULTED() looks), -1 for sys_user */
__attribute__((noinline)) static int fast_user(mmu *u, word op, word ip, word sp, word bp, word a) {
  machine *m = u->m;
  void *outer = u->jb; c4_jmp_buf jb;
  if (c4_setjmp(jb)) {
    u->jb = outer;
    m->pc = ip; m->sp = sp; m->bp = bp; m->a = a;
    u->fpc = ip;
    raise_(u);
    return 0;
  }
  u->jb = &jb;
  int s = accel_fast(m, op);
  u->jb = outer;
  return s;
}
__attribute__((noinline)) static void opcd_user(mmu *u, word op, word ip, word sp, word bp, word a) {
  machine *m = u->m;
  void *outer = u->jb; c4_jmp_buf jb; int lk = eng_lock_mark();
  if (c4_setjmp(jb)) {
    eng_lock_back(lk);
    u->jb = outer;
    m->pc = ip; m->sp = sp; m->bp = bp; m->a = a;
    u->fpc = ip;
    raise_(u);
    return;
  }
  u->jb = &jb;
  opcd(u, op);
  u->jb = outer;
}

/* a double's FPU sub-op from the loop, or 0 for the long way: a page not
 * in the arrays, or a double across two. Nothing is done until all of it
 * is known, so the long way can start again from nothing */
static inline __attribute__((always_inline)) int fpu_user(mmu *u, word op, word pa, word pb, word pr) {
  if (op == 21) return 0;
  i32 *rd = u->rd, *wr = u->wr; int bit = 1 << (op - 17);
  word a = pa, ib = 0, ir = 0, p; uword v;
  if (FPU_A & bit) {
    if ((pa & (WB - 1)) != 0 || (pa & 4095) > 4088) return 0;
    v = (uword)pa >> 12; p = v < LIMIT ? rd[v] : -1;
    if (p < 0) return 0;
    a = (word)((uword)p | ((uword)pa & 4095));
  }
  if (FPU_B & bit) {
    if ((pb & (WB - 1)) != 0 || (pb & 4095) > 4088) return 0;
    v = (uword)pb >> 12; p = v < LIMIT ? rd[v] : -1;
    if (p < 0) return 0;
    ib = (word)((uword)p | ((uword)pb & 4095));
  }
  if (FPU_R & bit) {
    if ((pr & (WB - 1)) != 0 || (pr & 4095) > 4088) return 0;
    v = (uword)pr >> 12; p = v < LIMIT ? wr[v] : -1;
    if (p < 0) return 0;
    ir = (word)((uword)p | ((uword)pr & 4095));
  }
  word res;
  fpu_double_plain(u->m->u8, op, a, (uword)ib, (uword)ir, &res);
  u->fpu_v = res;
  return 1;
}

static i64 next_multiple(i64 cycle, word interval) { return (cycle / interval + 1) * interval; }

/* The user-mode loop: the engine's, with every access translated, its
 * cases one for one. What differs:
 *  - the fetch reads through the code window, and pushes and pops through
 *    the stack window, without looking: the top of the loop counts how far
 *    both are good for (c_fill, s_fix), and a jump, or an instruction that
 *    moves sp more than a word, ends the count (lim);
 *  - frame words are looked up in the stack window, and pointers in the
 *    arrays (rd, wr), with a slow path past either;
 *  - a slow path saves the registers as the instruction found them (pc its
 *    first word, sp before any pop) and leaves the loop when a fault has
 *    taken the machine into kernel mode.
 * mmu.js runs a copy of it without the windows' offsets while they are all
 * 0 (an identity map), which hands over to the general loop for good
 * (general) the first time a window is not: STOP_SWITCH, one cycle on, as
 * here when !general. */
#define RUN_NAME run_user
#define RUN_DBG 0
#include "mmu-loop.h"
#undef RUN_NAME
#undef RUN_DBG
#define RUN_NAME run_user_dbg
#define RUN_DBG 1
#include "mmu-loop.h"
#undef RUN_NAME
#undef RUN_DBG

#ifdef C4PC_WSECOND
/* plan-compat32: a 32-bit task's user mode on a 64-bit machine, its MMU the
 * 64-bit engine's (pte64: the kernel's 8-byte tables), its words 4 bytes:
 * this copy's loop, as it runs a 32-bit machine's. It comes back as that
 * does, STOP_SWITCH once a trap -- the 64-bit engine's (engine.c trap) --
 * has taken the machine into kernel mode, which the 64-bit mmu_run runs */
int mmu_run_compat(mmu *u, i64 max_cycles) { return run_user(u, max_cycles); }
#endif

/* the physical page at va for an accelerator's read or write (accel.c,
 * accel.js's mmu.page and throw FAULT) */
word mmu_frame(mmu *u, word va, int write) {
  word p = page(u, va, write ? FK_WRITE : FK_READ);
  if (p < 0) fault(u);
  return p;
}

/* [addr, addr + len) in the space at ptbr, one run of memory, or -1: no
 * fault (the display's ring drained by the host, gui-device.js ringDma) */
i64 mmu_dma_space(machine *m, u32 ptbr, uva addr, i32 len, int write) { return dma_phys(m, ptbr, addr, len, write, 0); }
word mmu_ptbr(mmu *u) { return u->ptbr; }
