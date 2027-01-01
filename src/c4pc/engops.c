/* engops.c -- a machine's engine as a table (c4pc.h struct engops;
 * plan-mixedword): what the devices, the platform and the hypervisor ask
 * of a machine's own engine. Built with the engine's modules, so that in
 * c4pcw64.elf the 32-bit copy (C4PC_WSECOND) has one too, w32_eng_ops.
 * The few calls whose types are the word's go through a function of this
 * file's, the same types at either word. */
#include "c4pc.h"

static i64 eo_kernel_pte(machine *m, u32 udir, uva x) { return kernel_pte(m, udir, x); }
static i64 eo_mmu_ptbr(mmu *u) { return mmu_ptbr(u); }
static void eo_dbg_wacc(machine *m, uint64_t pa, u32 n, int acc, int how) { dbg_wacc(m, (uword)pa, n, acc, how); }
static void eo_dbg_wrange(machine *m, uint64_t pa, uint64_t n, int acc, int how) { dbg_wrange(m, (uword)pa, (uword)n, acc, how); }

const struct engops eng_ops = {
  WB, WSH, WBITS,
  machine_new, machine_boot, machine_run, mmu_new, smp_new,
  par_start_on, par_aps, par_pause, par_wait0, par_ap_take, par_after, par_shutdown,
  machine_clock, kernel_phys, eo_kernel_pte, mmu_dma_check, mmu_dma_space, eo_mmu_ptbr,
  eo_dbg_wacc, eo_dbg_wrange, mmu_free,
};

/* where this copy lays out what the other copy's code and the devices read
 * of a machine: c4pcw64.elf's hypervisor holds its two engines' against
 * each other as it starts (pc/hv.c), and stops if they differ */
#define OFF(f) (u32)__builtin_offsetof(struct machine, f)
const u32 eng_layout[] = {
  (u32)sizeof(struct machine), OFF(u8), OFF(w), OFF(size), OFF(pc), OFF(sp), OFF(bp), OFF(a), OFF(mode),
  OFF(cycle), OFF(skipped), OFF(trap_handler), OFF(cycle_interval), OFF(sigh), OFF(pending_signal), OFF(tt), OFF(irq_hold),
  OFF(accel), OFF(tty), OFF(gui), OFF(snd), OFF(heap), OFF(syms), OFF(halted), OFF(status), OFF(img_code), OFF(rx),
  OFF(sleep_ms), OFF(wall), OFF(cycles_per_ms), OFF(paused_ms), OFF(pit_ms), OFF(drives), OFF(fds), OFF(disk_flags),
  OFF(tap_on), OFF(swap_pages), OFF(swap_dev), OFF(swap_lk), OFF(blk), OFF(bq), OFF(on_byte), OFF(hv_rd), OFF(hv_id),
  OFF(net), OFF(mmu), OFF(uwin), OFF(dma_ctx), OFF(dv), OFF(smp), OFF(cpu_id), OFF(acc_k), OFF(local), OFF(ipi_pending),
  OFF(wait_addr), OFF(cpu_status), OFF(wake_at), OFF(par_ap), OFF(dbgp), OFF(dbg_skip), OFF(dbg_wpw), OFF(dbg_wst),
  OFF(dbg_howarg), OFF(dbg_ring),
};
const u32 eng_layout_n = sizeof eng_layout / sizeof eng_layout[0];

/* a machine's engine where there is one engine: this one (pc/hv.c has the
 * hypervisor's, a guest's by its id) */
__attribute__((weak)) const struct engops *eng_of(machine *m) { (void)m; return &eng_ops; }

/* the struct the devices read is laid out the same at either word: the
 * MMU is reached through its first field, its machine */
_Static_assert(__builtin_offsetof(mmu, m) == 0, "dev.c reaches an MMU's machine at its start");
#ifdef C4PC_WSECOND
_Static_assert(sizeof(wfield) == 8, "the second copy keeps the first's layout");
#endif
