/* levels-test.c -- the 64-bit engine's third level and its tagged TLB, with
 * no C4IX (plan-bigva B2; make test-c4pc-levels).
 *
 *   c4pc-levels-test
 *
 * c4pc-host64w's machines, built as it builds them (host.c is in here, as
 * compat-test.c has it), each with a kernel of a few words: a trap handler
 * that notes each trap's frame and returns to user mode (a fault: it stops
 * there), and tables made by hand, three levels of 512 8-byte entries
 * (MMU_LEVELS 3). The cases:
 *   - a task whose code and data are at 40 GB, past the arrays the engine
 *     caches translations in (its table, stlb), and whose stack is at 1 GB -
 *     4 KB, in them: it reads, adds and writes its data, pushes, makes a
 *     system call, comes back and faults on a page nothing maps at 41 GB;
 *     A and D set; a device's view of each page (mmu_dma_space), the
 *     kernel's (kernel_phys, its pin), and nothing where nothing is;
 *   - MMU_VTOP: a page past it is not there; MMU_LEVELS 2: nothing past 1 GB;
 *   - two spaces at the same address, told apart by MMU_ASID: each its own
 *     page; a space's translations kept across a switch away and back
 *     (an entry changed under them is not seen) until its ASID is flushed,
 *     a page is (MMU_INVLPG), or all are (MMU_FLUSH); and a machine whose
 *     kernel never names a space, where a PTBR write drops them all;
 *   - a 32-bit task (MMU_WMODE 32) on the three-level tables: the 32-bit
 *     copy's loop walks them.
 * Exit 0 when every check holds. */
#define main host_main
#include "host.c"
#undef main


enum { R_CTL = 0x500, R_PTBR = 0x504, R_KSP = 0x508, R_FADDR = 0x50c, R_INVLPG = 0x518, R_FLUSH = 0x51c,
       R_WMODE = 0x53c, R_LEVELS = 0x5c4, R_VTOP = 0x5c8, R_ASID = 0x5cc };
enum { ASID_FLUSH = 0x1000 };
enum { P = 1, PW = 2, PU = 4, PX = 8, PA = 0x20, PD = 0x40, PPIN = 0x200 };
#define GB (1ULL << 30)
/* physical: the handler, its notes, the tables, the pages */
enum { HANDLER = 0x2000, NOTES = 0x3000, TOPA = 0x10000, MID40A = 0x11000, MID0A = 0x12000, PT40A = 0x13000, PT0A = 0x14000,
       TOPB = 0x15000, MID40B = 0x16000, MID0B = 0x17000, PT40B = 0x18000, PT0B = 0x19000, MID41A = 0x1a000, PT41A = 0x1b000,
       UCODE = 0x20000, USTK = 0x21000, DATAA = 0x22000, DATAB = 0x23000, DATAC = 0x24000, UCODE2 = 0x25000, DATA41 = 0x26000,
       KSTK = 0x40000 };
/* virtual */
static const uint64_t VCODE = 40 * GB + 0x400000, VDATA = 40 * GB + 0x500000, VSTK = GB - 4096, VNONE = 41 * GB,
                      V41 = 41 * GB + 0x500000;
static const uint64_t SP0 = GB - 4096 + 0x800;
enum { N_COUNT, N_T1, N_P1, N_SP1, N_A1, N_PC1, N_M1, N_T2, N_P2, N_SP2, N_A2, N_PC2, N_M2 };

static int fails;
static void check(int ok, const char *what) { printf("  %s  %s\n", ok ? "ok  " : "FAIL", what); if (!ok) fails++; }

static machine *m;
static i64 rd8(u32 pa) { return *(i64 *)(m->u8 + pa); }
static void wr8(u32 pa, i64 v) { *(i64 *)(m->u8 + pa) = v; }
static void wrw(u32 pa, int w, i64 v) { if (w == 8) wr8(pa, v); else *(i32 *)(m->u8 + pa) = (i32)v; }
static i64 rdw_(u32 pa, int w) { return w == 8 ? rd8(pa) : (i64)*(i32 *)(m->u8 + pa); }
static i64 mread(int x) { return mmu_read32(m->mmu, x); }
static void mwrite(int x, i64 v) { mmu_write32(m->mmu, x, v); }

/* the kernel, as compat-test.c's, in 8-byte words */
static void kernel(void) {
  i64 k[160];
  int n = 0;
#define K(x) (k[n++] = (x))
#define NOTE(i) (NOTES + 8 * (i))
  K(OP_ENT); K(0);
  K(OP_IMM); K(NOTE(N_COUNT)); K(OP_PSH);
  K(OP_IMM); K(NOTE(N_COUNT)); K(OP_LI); K(OP_PSH); K(OP_IMM); K(1); K(OP_ADD); K(OP_SI);
  K(OP_IMM); K(NOTE(N_COUNT)); K(OP_LI); K(OP_PSH); K(OP_IMM); K(1); K(OP_EQ);
  int bz = n; K(OP_BZ); K(0);
  K(OP_IMM); K(NOTE(N_T1)); int j = n; K(OP_JMP); K(0);
  k[bz + 1] = HANDLER + 8 * n;
  K(OP_IMM); K(NOTE(N_T2));
  k[j + 1] = HANDLER + 8 * n;
  K(OP_PSH);
  static const int slot[6] = { 8, 7, 3, 5, 2, 6 };   /* type, param, sp, a, pc, mode */
  for (int f = 0; f < 6; f++) {
    K(OP_LEA); K(-1); K(OP_LI);
    K(OP_PSH); K(OP_IMM); K(8 * f); K(OP_ADD); K(OP_PSH);
    K(OP_LEA); K(slot[f]); K(OP_LI); K(OP_SI);
  }
  K(OP_ADJ); K(1);
  K(OP_LEA); K(8); K(OP_LI); K(OP_PSH); K(OP_IMM); K(TRAP_SEGV); K(OP_EQ);
  int bz2 = n; K(OP_BZ); K(0);
  int stop = n; K(OP_JMP); K(HANDLER + 8 * stop);
  k[bz2 + 1] = HANDLER + 8 * n;
  K(OP_TLEV);
#undef K
#undef NOTE
  for (int i = 0; i < n; i++) wr8(HANDLER + 8 * i, k[i]);
}

static void program(u32 at, int w, const i64 *prog, int n) {
  memset(m->u8 + at, 0, 4096);
  for (int i = 0; i < n; i++) wrw(at + (u32)(w * i), w, prog[i]);
}

/* the entry of va in a three-level space: top, the mid table for its GB, its page table */
static u32 ent(u32 table, uint64_t va, int shift) { return table + 8 * (u32)((va >> shift) & 511); }
static void map3(u32 top, u32 mid, u32 pt, uint64_t va, u32 frame, int fl) {
  wr8(ent(top, va, 30), mid | P | PW | PU);
  wr8(ent(mid, va, 21), pt | P | PW | PU);
  wr8(ent(pt, va, 12), frame | fl);
}

static machine *fresh(void) {
  m = machine_new(16u << 20, NULL, 0, 0);
  mmu_new(m);
  memset(m->u8 + 0x10000, 0, 0x30000);
  kernel();
  m->trap_handler = HANDLER;
  mwrite(R_CTL, 1);
  mwrite(R_KSP, KSTK);
  return m;
}
/* the task at pc in user mode until it stops (its fault) */
static void run(uint64_t pc, uint64_t sp) {
  memset(m->u8 + NOTES, 0, 4096);
  m->pc = (word)pc; m->sp = (word)sp; m->bp = (word)sp; m->a = 0;
  m->mode = 1;
  for (int k = 0; k < 20; k++) machine_run(m, 100000);
}
static i64 note(int i) { return rd8(NOTES + 8 * i); }

static void case_far(void) {
  printf("three levels, a task at 40 GB with its stack at 1 GB - 4 KB:\n");
  fresh();
  check(mread(R_LEVELS) == 0x102, "MMU_LEVELS reads back two levels (0x102) at reset");
  map3(TOPA, MID40A, PT40A, VCODE, UCODE, P | PU | PX);
  map3(TOPA, MID40A, PT40A, VDATA, DATAA, P | PU | PW);
  map3(TOPA, MID0A, PT0A, VSTK, USTK, P | PU | PW);
  wr8(DATAA + 16, 1234);
  /* *VDATA+16 = *VDATA+16 + 1; push 77; the gate; a load from VNONE */
  i64 prog[] = { OP_IMM, (i64)(VDATA + 16), OP_PSH, OP_IMM, (i64)(VDATA + 16), OP_LI, OP_PSH, OP_IMM, 1, OP_ADD, OP_SI,
                 OP_IMM, 77, OP_PSH, OP_IMM, 200, OP_PSH, OP_OPCD, OP_IMM, (i64)VNONE, OP_LI, OP_JMP, (i64)VCODE };
  program(UCODE, 8, prog, (int)(sizeof prog / sizeof prog[0]));
  memset(m->u8 + USTK, 0, 4096);
  /* two levels see nothing past 1 GB */
  check(pte_word(m, TOPA, VDATA) < 0, "with two levels, no entry for 40 GB");
  mwrite(R_LEVELS, 3);
  check(mread(R_LEVELS) == 0x103, "MMU_LEVELS 3 reads back 0x103");
  mwrite(R_PTBR, TOPA);
  check(pte_word(m, TOPA, VDATA) == (PT40A + 8 * ((VDATA >> 12) & 511)) / 8, "the walk finds 40 GB's entry, three levels down");
  run(VCODE, SP0);
  char t[200];
  snprintf(t, sizeof t, "two traps, the gate and the fault (%lld)", (long long)note(N_COUNT)); check(note(N_COUNT) == 2, t);
  check(note(N_T1) == TRAP_ILLOP && note(N_P1) == 200, "the gate: TRAP_ILLOP 200, run from a page at 40 GB");
  snprintf(t, sizeof t, "1234 + 1 at 40 GB, read and written (%lld)", (long long)rd8(DATAA + 16)); check(rd8(DATAA + 16) == 1235, t);
  check(rd8(USTK + 0x800 - 8) == 77, "77 pushed at 1 GB - 4 KB (the arrays' page)");
  check(note(N_SP1) == (i64)(SP0 - 16), "the gate's frame: sp two words down (77, and the gate's 200)");
  snprintf(t, sizeof t, "the fault: TRAP_SEGV at 41 GB (0x%llx), FADDR the same", (unsigned long long)note(N_P2));
  check(note(N_T2) == TRAP_SEGV && (uint64_t)note(N_P2) == VNONE && (uint64_t)mread(R_FADDR) == VNONE, t);
  check((rd8(ent(PT40A, VCODE, 12)) & PA) && (rd8(ent(PT40A, VDATA, 12)) & (PA | PD)) == (PA | PD) &&
        (rd8(ent(PT0A, VSTK, 12)) & (PA | PD)) == (PA | PD), "A on the code page, A and D on the data and stack pages");
  /* the devices' and the kernel's views */
  check(mmu_dma_space(m, TOPA, VDATA + 16, 64, 1) == DATAA + 16, "a device's view of 40 GB: its frame");
  check(mmu_dma_space(m, TOPA, VSTK + 8, 64, 0) == USTK + 8, "... and of 1 GB - 4 KB");
  check(mmu_dma_space(m, TOPA, VNONE, 8, 0) == -1, "... and nothing at 41 GB");
  check(mmu_dma_space(m, TOPA, VCODE, 8, 1) == -1, "... nor a write to the code page");
  check(mmu_dma_space(m, TOPA, VDATA + 4000, 200, 0) == -1, "... nor a run into the next page, not mapped");
  check(kernel_phys(m, TOPA, VDATA + 5, 1) == DATAA + 5 && (rd8(ent(PT40A, VDATA, 12)) & PPIN), "the kernel's view of 40 GB, and its pin set");
  /* a device's use pins its page in the space it walked too, not only in the
   * kernel's map (here TOPB, which has nothing there): C4IX goes by a page's
   * own space's entry (plan-procspace P3) */
  m->udir = TOPB;
  check(mmu_dma_check(m->mmu, VSTK + 8, 64, 0, 1) == USTK + 8 && (rd8(ent(PT0A, VSTK, 12)) & PPIN), "a device's use of 1 GB - 4 KB, pinned in the space it walked");
  m->udir = 0;
  /* a swap slot past 20 bits reads back whole */
  wr8(ent(PT40A, VDATA + 0x1000, 12), ((i64)0x123456789 << 12) | 0x400);
  check((((uint64_t)kernel_pte(m, TOPA, VDATA + 0x1000) >> 12) & PTE_SLOT_MASK) == 0x123456789, "a page out's 36-bit slot, whole");
  /* VTOP */
  map3(TOPA, MID41A, PT41A, V41, DATA41, P | PU | PW);
  check(pte_word(m, TOPA, V41) >= 0, "a page at 41 GB is there below the reach");
  mwrite(R_VTOP, 41 * GB);
  check((uint64_t)mread(R_VTOP) == 41 * GB, "MMU_VTOP reads back 41 GB");
  check(pte_word(m, TOPA, V41) < 0 && mmu_dma_space(m, TOPA, V41, 8, 0) == -1, "... and with it, nothing at 41 GB");
  check(pte_word(m, TOPA, VDATA) >= 0, "... while 40 GB is still there");
  mwrite(R_VTOP, 0);
  check(pte_word(m, TOPA, (uint64_t)512 * GB) < 0, "nothing at 512 GB, the reach");
}

/* two spaces with the task's data at the same address; the task stores
 * what it read there in its stack, and stops */
static i64 run_space(u32 top) {
  mwrite(R_PTBR, top);
  wr8(USTK + 0x800 - 8, -1);
  run(VCODE, SP0);
  return rd8(USTK + 0x800 - 8);
}
static void spaces(void) {
  map3(TOPA, MID40A, PT40A, VCODE, UCODE2, P | PU | PX);
  map3(TOPA, MID40A, PT40A, VDATA, DATAA, P | PU | PW);
  map3(TOPA, MID0A, PT0A, VSTK, USTK, P | PU | PW);
  map3(TOPB, MID40B, PT40B, VCODE, UCODE2, P | PU | PX);
  map3(TOPB, MID40B, PT40B, VDATA, DATAB, P | PU | PW);
  map3(TOPB, MID0B, PT0B, VSTK, USTK, P | PU | PW);
  wr8(DATAA, 111); wr8(DATAB, 222); wr8(DATAC, 333);
  i64 prog[] = { OP_IMM, (i64)VDATA, OP_LI, OP_PSH, OP_IMM, (i64)VNONE, OP_LI, OP_JMP, (i64)VCODE };
  program(UCODE2, 8, prog, (int)(sizeof prog / sizeof prog[0]));
  mwrite(R_LEVELS, 3);
}
static void remap_a(u32 frame) { wr8(ent(PT40A, VDATA, 12), frame | P | PU | PW | PA | PD); }

static void case_asid(void) {
  char t[200];
  printf("two spaces at one address, by ASID:\n");
  fresh(); spaces();
  mwrite(R_ASID, 1);
  i64 a = run_space(TOPA);
  mwrite(R_ASID, 2);
  i64 b = run_space(TOPB);
  snprintf(t, sizeof t, "each space its own page: %lld and %lld", (long long)a, (long long)b); check(a == 111 && b == 222, t);
  check(mread(R_ASID) == 2, "MMU_ASID reads back the running one");
  remap_a(DATAC);
  mwrite(R_ASID, 1);
  a = run_space(TOPA);
  snprintf(t, sizeof t, "space 1's translation kept across the switch to 2 and back (%lld: the page before)", (long long)a);
  check(a == 111, t);
  mwrite(R_ASID, 1 | ASID_FLUSH);
  a = run_space(TOPA);
  snprintf(t, sizeof t, "ASID_FLUSH drops it (%lld)", (long long)a); check(a == 333, t);
  mwrite(R_ASID, 2);
  b = run_space(TOPB);
  snprintf(t, sizeof t, "... and space 2's is its own still (%lld)", (long long)b); check(b == 222, t);
  remap_a(DATAA);
  mwrite(R_ASID, 1);
  mwrite(R_PTBR, TOPA);
  mwrite(R_INVLPG, (i64)VDATA);
  a = run_space(TOPA);
  snprintf(t, sizeof t, "MMU_INVLPG drops the page (%lld)", (long long)a); check(a == 111, t);
  remap_a(DATAC);
  mwrite(R_FLUSH, 1);
  a = run_space(TOPA);
  snprintf(t, sizeof t, "MMU_FLUSH drops every space's (%lld)", (long long)a); check(a == 333, t);
  remap_a(DATAA);
  mwrite(R_ASID, 2);
  run_space(TOPB);
  mwrite(R_ASID, 1);
  mwrite(R_FLUSH, 1);
  mwrite(R_ASID, 2);
  remap_a(DATAA);
  wr8(ent(PT40B, VDATA, 12), DATAC | P | PU | PW | PA | PD);
  b = run_space(TOPB);
  snprintf(t, sizeof t, "... space 2's among them, flushed while 1 ran (%lld)", (long long)b); check(b == 333, t);

  /* more spaces than ways at one page: the oldest goes, nobody's frame is wrong */
  {
    static const u32 tops[6] = { TOPA, TOPB, 0x30000, 0x31000, 0x32000, 0x33000 };
    int good = 1;
    for (int k = 2; k < 6; k++) {
      /* tables from 0x60000, four pages a space: clear of the kernel's stack */
      u32 t0 = tops[k], mid = 0x60000 + 0x4000 * (u32)(k - 2), pt = mid + 0x1000, mid0 = mid + 0x2000, pt0 = mid + 0x3000;
      memset(m->u8 + t0, 0, 4096); memset(m->u8 + mid, 0, 0x4000);
      map3(t0, mid, pt, VCODE, UCODE2, P | PU | PX);
      map3(t0, mid, pt, VDATA, 0x50000 + 0x1000 * (u32)k, P | PU | PW);
      map3(t0, mid0, pt0, VSTK, USTK, P | PU | PW);
      wr8(0x50000 + 0x1000 * (u32)k, 1000 + k);
    }
    wr8(ent(PT40B, VDATA, 12), DATAB | P | PU | PW | PA | PD);
    remap_a(DATAA);
    mwrite(R_FLUSH, 1);
    for (int round = 0; round < 2; round++)
      for (int k = 0; k < 6; k++) {
        mwrite(R_ASID, 10 + k);
        i64 v = run_space(tops[k]), want = k == 0 ? 111 : k == 1 ? 222 : 1000 + k;
        if (v != want) { good = 0; printf("    space %d read %lld, not %lld\n", k, (long long)v, (long long)want); }
      }
    check(good, "six spaces at one page, four ways: each reads its own, twice round");
  }
  /* the generations wearing round: the table is cleared, nothing old comes back */
  m->mmu->gen = 0xffffffeeu;
  remap_a(DATAA);
  mwrite(R_ASID, 1 | ASID_FLUSH);
  a = run_space(TOPA);
  remap_a(DATAC);
  int k = 0;
  for (; k < 40 && m->mmu->gen > 0x1000; k++) { mwrite(R_ASID, (2 + k) | ASID_FLUSH); }
  mwrite(R_ASID, 1);
  i64 a2 = run_space(TOPA);
  snprintf(t, sizeof t, "generations worn round (%d flushes, now %u): %lld before, %lld after, the old entry gone",
           k, (unsigned)m->mmu->gen, (long long)a, (long long)a2);
  check(a == 111 && a2 == 333 && m->mmu->gen < 0x1000, t);

  printf("a kernel that never names a space:\n");
  fresh(); spaces();
  a = run_space(TOPA);
  b = run_space(TOPB);
  check(a == 111 && b == 222, "each space its own page");
  remap_a(DATAC);
  a = run_space(TOPA);
  snprintf(t, sizeof t, "a PTBR write drops every translation (%lld)", (long long)a); check(a == 333, t);
}

static void case_w32(void) {
  printf("a 32-bit task on three-level tables (MMU_WMODE 32):\n");
  fresh();
  if (!(mwrite(R_WMODE, 32), mread(R_WMODE) == 32)) { check(0, "MMU_WMODE takes 32: the 32-bit copy is linked in"); return; }
  const uint64_t vc = 0x400000, vs = 0x401000, vn = 0x500000, sp = 0x401800;
  map3(TOPA, MID0A, PT0A, vc, UCODE, P | PU | PX);
  map3(TOPA, MID0A, PT0A, vs, USTK, P | PU | PW);
  i64 prog[] = { OP_IMM, 0x7fffffff, OP_PSH, OP_IMM, 1, OP_ADD, OP_PSH, OP_IMM, 200, OP_PSH, OP_OPCD,
                 OP_IMM, (i64)vn, OP_LI, OP_JMP, (i64)vc };
  program(UCODE, 4, prog, (int)(sizeof prog / sizeof prog[0]));
  memset(m->u8 + USTK, 0, 4096);
  mwrite(R_LEVELS, 3);
  mwrite(R_PTBR, TOPA);
  run(vc, sp);
  char t[200];
  snprintf(t, sizeof t, "the gate and the fault (%lld traps; %lld, then %lld at 0x%llx)", (long long)note(N_COUNT),
           (long long)note(N_T1), (long long)note(N_T2), (unsigned long long)note(N_P2));
  check(note(N_COUNT) == 2 && note(N_T1) == TRAP_ILLOP && note(N_T2) == TRAP_SEGV && (uint64_t)note(N_P2) == vn, t);
  check(rdw_(USTK + 0x800 - 4, 4) == (i64)INT32_MIN, "0x7fffffff + 1 in its own word, pushed through the three levels");
}

int main(void) {
  case_far();
  case_asid();
  case_w32();
  printf("%s\n", fails ? "levels-test: FAILED" : "levels-test: passed");
  return fails ? 1 : 0;
}
