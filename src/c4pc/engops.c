/* engops.c -- a machine's engine as a table (c4pc.h struct engops;
 * plan-mixedword): what the devices, the platform and the hypervisor ask
 * of a machine's own engine. Built with the engine's modules, so that in
 * c4pcw64.elf the 32-bit copy (C4PC_WSECOND) has one too, w32_eng_ops.
 * The few calls whose types are the word's go through a function of this
 * file's, the same types at either word. */
#include "c4pc.h"

static i64 eo_kernel_pte(machine *m, u32 udir, u32 x) { return kernel_pte(m, udir, x); }
static i64 eo_mmu_ptbr(mmu *u) { return mmu_ptbr(u); }
static void eo_dbg_wacc(machine *m, uint64_t pa, u32 n, int acc, int how) { dbg_wacc(m, (uword)pa, n, acc, how); }
static void eo_dbg_wrange(machine *m, uint64_t pa, uint64_t n, int acc, int how) { dbg_wrange(m, (uword)pa, (uword)n, acc, how); }

const struct engops eng_ops = {
  WB, WSH, WBITS,
  machine_new, machine_boot, machine_run, mmu_new, smp_new,
  par_start_on, par_aps, par_pause, par_wait0, par_ap_take, par_after, par_shutdown,
  machine_clock, kernel_phys, eo_kernel_pte, mmu_dma_check, mmu_dma_space, eo_mmu_ptbr,
  eo_dbg_wacc, eo_dbg_wrange,
};

/* a machine's engine where there is one engine: this one (pc/hv.c has the
 * hypervisor's, a guest's by its id) */
__attribute__((weak)) const struct engops *eng_of(machine *m) { (void)m; return &eng_ops; }

/* the struct the devices read is laid out the same at either word: the
 * MMU is reached through its first field, its machine */
_Static_assert(__builtin_offsetof(mmu, m) == 0, "dev.c reaches an MMU's machine at its start");
#ifdef C4PC_WSECOND
_Static_assert(sizeof(wfield) == 8, "the second copy keeps the first's layout");
#endif
