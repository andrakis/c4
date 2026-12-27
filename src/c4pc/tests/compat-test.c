/* compat-test.c -- a 32-bit task on the 64-bit engine's MMU, with no C4IX
 * (plan-compat32 C1; make test-c4pc-compat-engine).
 *
 *   c4pc-compat-test
 *
 * c4pc-host64w's machines, built as it builds them (host.c is in here, as
 * fuzz.c has it), each with a kernel of a few words assembled below: page
 * tables of the machine's shape, a trap handler that notes what each trap's
 * frame says and returns to user mode (a fault: it stops), and one user page
 * of code and one of stack. Three cases:
 *   - a 64-bit machine, a 32-bit task (MMU_WMODE 32): the 32-bit copy's loop
 *     on the 64-bit engine's MMU and tables, its traps the 64-bit engine's;
 *   - a 64-bit machine, a 64-bit task (MMU_WMODE 0): the 64-bit loop;
 *   - a 32-bit machine of the 32-bit copy (as the hypervisor makes a 32-bit
 *     guest, plan-mixedword), its own 4-byte tables and kernel: the walk that
 *     now picks a shape at run time picks the 32-bit one.
 * In each the task must
 *   - add 0x7fffffff and 1 in its own word (negative at 32 bits, not at 64),
 *     push it and 77, and its stack move by its own word;
 *   - make a system call (IMM 200; PSH; OPCD, C4IX's gate): the trap's frame
 *     the kernel's, in the kernel's words, the task's a and mode in it;
 *   - come back from the kernel's TLEV and go on, in its own loop;
 *   - fault on a page no table maps: a SEGV at that address, FADDR set;
 *   - have set A on its code page's entry and D on its stack's.
 * And MMU_WMODE must read back 32 on the 64-bit machine (the 32-bit copy is
 * linked in here). Exit 0 when every check holds. */
#define main host_main
#include "host.c"
#undef main

/* the 32-bit copy's own (c4pcw64.elf and c4pc-host64w have it as w32_*) */
machine *w32_machine_new(u32 arena_bytes, drive **drives, int ndrives, double mhz);
mmu *w32_mmu_new(machine *m);
int w32_machine_run(machine *m, i64 max_cycles);
int32_t w32_mmu_read32(mmu *u, int32_t x);
void w32_mmu_write32(mmu *u, int32_t x, int32_t v);

enum { R_CTL = 0x500, R_PTBR = 0x504, R_KSP = 0x508, R_FADDR = 0x50c, R_WMODE = 0x53c };
enum { P = 1, PW = 2, PU = 4, PX = 8, PA = 0x20, PD = 0x40 };
/* physical: the kernel's handler, its notes, the tables, the user pages */
enum { HANDLER = 0x2000, NOTES = 0x3000, PDIR = 0x10000, PT = 0x11000, UCODE = 0x20000, USTK = 0x21000, KSTK = 0x40000 };
/* virtual: the user's code and stack, and a page nothing maps */
enum { VCODE = 0x400000, VSTK = 0x401000, VNONE = 0x500000, SP0 = 0x401800 };
/* the notes: traps, and the first and the last trap's type, param, the task's sp, a, pc, mode */
enum { N_COUNT, N_T1, N_P1, N_SP1, N_A1, N_PC1, N_M1, N_T2, N_P2, N_SP2, N_A2, N_PC2, N_M2 };

static int fails;
static void check(int ok, const char *what) { printf("  %s  %s\n", ok ? "ok  " : "FAIL", what); if (!ok) fails++; }

/* one case: the machine, its kernel's word (and its tables' entries: the
 * same), and its task's */
static machine *m;
static int kw, uw;
static i64 rd(u32 pa, int w) { return w == 8 ? *(i64 *)(m->u8 + pa) : (i64)*(i32 *)(m->u8 + pa); }
static void wr(u32 pa, int w, i64 v) { if (w == 8) *(i64 *)(m->u8 + pa) = v; else *(i32 *)(m->u8 + pa) = (i32)v; }

/* the kernel, in kw-byte words: a note of each trap from its frame (type
 * bp+8, param bp+7, mode bp+6, a bp+5, sp bp+3, pc bp+2, in its words), the
 * first trap's into N_*1 and every later one's into N_*2; a SEGV stops
 * there (JMP .), anything else goes back (TLEV) */
static void kernel(void) {
  i64 k[160];
  int n = 0;
#define K(x) (k[n++] = (x))
#define NOTE(i) (NOTES + kw * (i))
  K(OP_ENT); K(0);                                /* the handler's word and its locals */
  /* N_COUNT += 1 */
  K(OP_IMM); K(NOTE(N_COUNT)); K(OP_PSH);
  K(OP_IMM); K(NOTE(N_COUNT)); K(OP_LI); K(OP_PSH); K(OP_IMM); K(1); K(OP_ADD); K(OP_SI);
  /* base = count == 1 ? N_T1 : N_T2, kept on the stack */
  K(OP_IMM); K(NOTE(N_COUNT)); K(OP_LI); K(OP_PSH); K(OP_IMM); K(1); K(OP_EQ);
  int bz = n; K(OP_BZ); K(0);
  K(OP_IMM); K(NOTE(N_T1)); int j = n; K(OP_JMP); K(0);
  k[bz + 1] = HANDLER + kw * n;
  K(OP_IMM); K(NOTE(N_T2));
  k[j + 1] = HANDLER + kw * n;
  K(OP_PSH);                                      /* base, at bp - 1 word */
  static const int slot[6] = { 8, 7, 3, 5, 2, 6 };   /* type, param, sp, a, pc, mode */
  for (int f = 0; f < 6; f++) {
    /* *(base + f words) = bp[slot] */
    K(OP_LEA); K(-1); K(OP_LI);
    K(OP_PSH); K(OP_IMM); K(kw * f); K(OP_ADD); K(OP_PSH);
    K(OP_LEA); K(slot[f]); K(OP_LI); K(OP_SI);
  }
  K(OP_ADJ); K(1);
  K(OP_LEA); K(8); K(OP_LI); K(OP_PSH); K(OP_IMM); K(TRAP_SEGV); K(OP_EQ);
  int bz2 = n; K(OP_BZ); K(0);
  int stop = n; K(OP_JMP); K(HANDLER + kw * stop);
  k[bz2 + 1] = HANDLER + kw * n;
  K(OP_TLEV);
#undef K
#undef NOTE
  for (int i = 0; i < n; i++) wr(HANDLER + kw * i, kw, k[i]);
}

/* the task's program in uw-byte words: 0x7fffffff + 1 pushed, 77 pushed,
 * the gate, then a load from a page nothing maps */
static void user(void) {
  i64 prog[] = { OP_IMM, 0x7fffffff, OP_PSH, OP_IMM, 1, OP_ADD, OP_PSH, OP_IMM, 77,
                 OP_PSH, OP_IMM, 200, OP_PSH, OP_OPCD, OP_IMM, 5, OP_IMM, VNONE, OP_LI, OP_JMP, VCODE };
  memset(m->u8 + UCODE, 0, 4096);
  for (unsigned i = 0; i < sizeof prog / sizeof prog[0]; i++) wr(UCODE + uw * i, uw, prog[i]);
}

/* the tables, in the machine's shape: 512 entries of 8 bytes, a directory
 * entry 2 MB, or 1,024 of 4, 4 MB */
static int dshift(void) { return kw == 8 ? 21 : 22; }
static int ntab(void) { return 4096 / kw; }
static u32 pte_at(u32 va) { return PT + kw * ((va >> 12) & (ntab() - 1)); }
static void tables(void) {
  memset(m->u8 + PDIR, 0, 8192);
  wr(PDIR + kw * ((VCODE >> dshift()) & (ntab() - 1)), kw, PT | P | PW | PU);
  wr(pte_at(VCODE), kw, UCODE | P | PU | PX);
  wr(pte_at(VSTK), kw, USTK | P | PW | PU);
}

static int mread(int x) { return kw == 8 ? (int)mmu_read32(m->mmu, x) : w32_mmu_read32(m->mmu, x); }
static void mwrite(int x, int v) { if (kw == 8) mmu_write32(m->mmu, x, v); else w32_mmu_write32(m->mmu, x, v); }

static void one(const char *title, int machine_word, int task_word) {
  printf("%s:\n", title);
  kw = machine_word; uw = task_word;
  if (kw == 8) { m = machine_new(16u << 20, NULL, 0, 0); mmu_new(m); }
  else { m = w32_machine_new(16u << 20, NULL, 0, 0); w32_mmu_new(m); }
  memset(m->u8 + NOTES, 0, 4096);
  memset(m->u8 + USTK, 0, 4096);
  kernel(); tables(); user();
  mwrite(R_CTL, 1);
  mwrite(R_PTBR, PDIR);
  mwrite(R_KSP, KSTK);
  if (kw == 8) mwrite(R_WMODE, uw == 4 ? 32 : 0);
  int wm = kw == 8 ? mread(R_WMODE) : -1;
  m->trap_handler = HANDLER;
  m->pc = VCODE; m->sp = SP0; m->bp = SP0; m->a = 0;
  m->mode = 1;
  for (int k = 0; k < 20; k++) { if (kw == 8) machine_run(m, 100000); else w32_machine_run(m, 100000); }

  char t[200];
  i64 n[13];
  for (int i = 0; i < 13; i++) n[i] = rd(NOTES + kw * i, kw);
  if (kw == 8 && uw == 4) check(wm == 32, "MMU_WMODE reads back 32: the 32-bit engine is linked in");
  if (kw == 8 && uw == 8) check(wm == 0, "MMU_WMODE 0 reads back 0");
  snprintf(t, sizeof t, "two traps: the gate and the fault (%lld)", (long long)n[N_COUNT]); check(n[N_COUNT] == 2, t);
  snprintf(t, sizeof t, "the first, TRAP_ILLOP 200 (%lld %lld)", (long long)n[N_T1], (long long)n[N_P1]);
  check(n[N_T1] == TRAP_ILLOP && n[N_P1] == 200, t);
  snprintf(t, sizeof t, "its frame in the kernel's %d-byte words: the task's a (%lld), user mode (%lld)", kw, (long long)n[N_A1], (long long)n[N_M1]);
  check(n[N_A1] == 200 && n[N_M1] == 1, t);
  snprintf(t, sizeof t, "the task's sp moved by its own word: 0x%llx", (unsigned long long)n[N_SP1]);
  check(n[N_SP1] == SP0 - 3 * uw, t);
  i64 sum = rd(USTK + (SP0 - uw - VSTK), uw), s77 = rd(USTK + (SP0 - 2 * uw - VSTK), uw);
  snprintf(t, sizeof t, "0x7fffffff + 1 in its word: %lld, and 77 a word below (%lld)", (long long)sum, (long long)s77);
  check(sum == (uw == 4 ? (i64)INT32_MIN : (i64)0x80000000LL) && s77 == 77, t);
  snprintf(t, sizeof t, "the gate's return pc, past its OPCD (0x%llx)", (unsigned long long)n[N_PC1]);
  check(n[N_PC1] == VCODE + 14 * uw, t);
  snprintf(t, sizeof t, "back in user mode after TLEV, then the fault: TRAP_SEGV at 0x%llx", (unsigned long long)n[N_P2]);
  check(n[N_T2] == TRAP_SEGV && n[N_P2] == VNONE, t);
  check((u32)mread(R_FADDR) == VNONE, "FADDR says where");
  snprintf(t, sizeof t, "it went on after the gate: a the faulting load's address (0x%llx), sp as it was", (unsigned long long)n[N_A2]);
  check(n[N_A2] == VNONE && n[N_SP2] == SP0 - 3 * uw, t);
  check((rd(pte_at(VCODE), kw) & PA) != 0, "A set on the code page's entry");
  check((rd(pte_at(VSTK), kw) & (PA | PD)) == (PA | PD), "A and D set on the stack page's");
  if (kw == 8) check(rd(pte_at(VCODE), 8) >> 32 == 0 && rd(pte_at(VSTK), 8) >> 32 == 0, "the 8-byte entries' high words untouched");
}

int main(void) {
  one("a 64-bit machine, a 32-bit task", 8, 4);
  one("a 64-bit machine, a 64-bit task", 8, 8);
  one("a 32-bit machine of the 32-bit copy (a 32-bit guest's), a 32-bit task", 4, 4);
  printf("%s\n", fails ? "compat-test: FAILED" : "compat-test: passed");
  return fails ? 1 : 0;
}
