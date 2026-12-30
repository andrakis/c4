/* engine-loop.h -- engine.c's interpreter loop: every guest's, and C4IX's
 * kernel mode under the MMU, which leaves it with STOP_SWITCH at a TLEV
 * into user mode.
 *
 * engine.c includes it twice: as eng_run_plain (RUN_DBG 0), and as
 * eng_run_plain_dbg (RUN_DBG 1), the debugger's (dbg.c,
 * plan-debugger.md), which looks before each instruction at
 * a byte of the breakpoints' page table, or at the byte that says an
 * access or a catch is due (m->dbg_wst), and stops there for one. The
 * look is before the cycle is counted and boundary() runs, so a stop
 * leaves the machine as a run that ended there on its budget does. The
 * debugger's copy also keeps the branch ring at each fetch, and sends a
 * load or store to a watched page the slow way, which looks at the
 * watchpoints (NW, NR: nothing in the plain copy). The plain copy is the
 * loop as it was, to the instruction: a change here is checked by
 * comparing its code (plan-debugger D2). */
int RUN_NAME(machine *m, i64 max_cycles) {
  if (m->dv->halted) return STOP_HALT;
  word *const mw = m->w;
  u8 *const mu = m->u8;
  const uword wm = ENG_WMASK(m);
#define MW(x) mw[((uword)(x) >> WSH) & wm]
  word pc = m->pc, sp = m->sp, bp = m->bp, a = m->a;
  i64 cycle = m->cycle;
  const i64 end = cycle + max_cycles;
  word interval = m->cycle_interval;
  i64 next_irq = interval > 0 ? next_multiple(cycle, interval) : 0;
  int chk = need_checks(m);
  i64 next_chk = 0, lim = -1;
  int stop = STOP_BUDGET;
  word op = 0, x = 0;
  word glo = guard_lo(m);
#if RUN_DBG
  const u8 *const bpk = m->dbg_bpk, *const wpw = m->dbg_wtw, *const wpr = m->dbg_wtr;
  word *const rg = m->dbg_ring;
  word ipc = rg[130], rx = 0;
#define NW(x) && !wpw[((uword)(x) >> 12) & 0xfffff]
#define NR(x) && !wpr[((uword)(x) >> 12) & 0xfffff]
#else
#define NW(x)
#define NR(x)
#endif
#define SAVE() (m->pc = pc, m->sp = sp, m->bp = bp, m->a = a, m->cycle = cycle)
#define LOAD() (pc = m->pc, sp = m->sp, bp = m->bp, a = m->a)
#define RECHECK() do { glo = guard_lo(m); interval = m->cycle_interval; \
    next_irq = interval > 0 ? next_multiple(cycle, interval) : 0; \
    chk = need_checks(m); next_chk = 0; lim = -1; } while (0)

  for (;;) {
#if RUN_DBG
    if ((bpk[((uword)pc >> 12) & 0xfffff] | m->dbg_wst) && dbg_at_k(m, pc, sp, bp, a, cycle, ipc)) { stop = STOP_DEBUG; goto out; }
#endif
    if (++cycle > lim) {
      if (cycle > end) { --cycle; break; }
      if (chk && cycle >= next_chk) {
        SAVE();
        next_chk = boundary(m, cycle, next_irq);
        next_irq = m->b_next_irq;
        if (m->b_fired) {
          LOAD();
          interval = m->cycle_interval;
          chk = need_checks(m);
        }
      }
      lim = chk && next_chk - 1 < end ? next_chk - 1 : end;
    }

#if RUN_DBG
    /* the ring: a pc that is not the last instruction's next, nor where it
     * was, is a control transfer (dbg-loops.js RING_AT) */
    rx = pc - ipc;
    if (rx != WB && rx != 2 * WB && rx != 0) {
      int k = (int)rg[128];
      rg[k] = ipc; rg[k + 1] = pc; rg[128] = (k + 2) & 127;
      if (rg[129] < 64) rg[129]++;
    }
    ipc = pc;
#endif
    op = MW(pc);
    pc += WB;
    switch (op) {
      case OP_LEA: a = (word)((uword)bp + ((uword)MW(pc) << WSH)); pc += WB; break;
      case OP_IMM: a = MW(pc); pc += WB; break;
      case OP_JMP: pc = MW(pc); break;
      case OP_JSR: sp -= WB; MW(sp) = pc + WB; pc = MW(pc); break;
      case OP_BZ: pc = a ? pc + WB : MW(pc); break;
      case OP_BNZ: pc = a ? MW(pc) : pc + WB; break;
      case OP_ENT: sp -= WB; MW(sp) = bp; bp = sp; sp = (word)((uword)sp - ((uword)MW(pc) << WSH)); pc += WB; break;
      case OP_ADJ: sp = (word)((uword)sp + ((uword)MW(pc) << WSH)); pc += WB; break;
      case OP_LEV: sp = bp; bp = MW(sp); pc = MW(sp + WB); sp += 2 * WB; break;
      case OP_LI:
        if ((a & (WB - 1)) == 0 && a >= 0x1000 && a < glo NR(a)) a = mw[(uword)a >> WSH];
        else { SAVE(); a = m_ldw(m, a); if (m->dv->halted) { stop = STOP_HALT; goto out; } }
        break;
      case OP_LC:
        if (a >= 0x1000 && a < glo NR(a)) a = (int8_t)mu[a];
        else { SAVE(); a = m_ld8(m, a); if (m->dv->halted) { stop = STOP_HALT; goto out; } }
        break;
      case OP_SI:
        x = MW(sp); sp += WB;
        if ((x & (WB - 1)) == 0 && x >= 0x1000 && x < glo NW(x)) mw[(uword)x >> WSH] = a;
        else { SAVE(); m_stw(m, x, a); if (m->dv->halted) { stop = STOP_HALT; goto out; } RECHECK(); }
        break;
      case OP_SC:
        x = MW(sp); sp += WB;
        if (x >= 0x1000 && x < glo NW(x)) mu[x] = (u8)a;
        else { SAVE(); m_st8(m, x, a); if (m->dv->halted) { stop = STOP_HALT; goto out; } RECHECK(); }
        a = (int8_t)a;
        break;
      case OP_LH:
        if (a >= 0x1000 && a < glo - 1 NR(a) NR(a + 1)) a = (int16_t)(mu[a] | mu[a + 1] << 8);
        else { SAVE(); a = m_ld16(m, a); if (m->dv->halted) { stop = STOP_HALT; goto out; } }
        break;
      case OP_LHU:
        if (a >= 0x1000 && a < glo - 1 NR(a) NR(a + 1)) a = mu[a] | mu[a + 1] << 8;
        else { SAVE(); a = m_ld16(m, a) & 0xffff; if (m->dv->halted) { stop = STOP_HALT; goto out; } }
        break;
      case OP_SH:
        x = MW(sp); sp += WB;
        if (x >= 0x1000 && x < glo - 1 NW(x) NW(x + 1)) { mu[x] = (u8)a; mu[x + 1] = (u8)(a >> 8); }
        else { SAVE(); m_st16(m, x, a); if (m->dv->halted) { stop = STOP_HALT; goto out; } RECHECK(); }
        break;
      case OP_LSR: a = (word)((uword)MW(sp) >> (a & (WBITS - 1))); sp += WB; break;
      case OP_LCU:
        if (a >= 0x1000 && a < glo NR(a)) a = mu[a];
        else { SAVE(); a = m_ld8(m, a) & 255; if (m->dv->halted) { stop = STOP_HALT; goto out; } }
        break;
      /* four bytes, low first, at any address (docs/c4-32bit-access.md) */
      case OP_LW:
        if (a >= 0x1000 && a < glo - 3 NR(a) NR(a + 3)) { i32 v; memcpy(&v, mu + a, 4); a = v; }
        else { SAVE(); a = (i32)m_ld4(m, a); if (m->dv->halted) { stop = STOP_HALT; goto out; } }
        break;
      case OP_LWU:
        if (a >= 0x1000 && a < glo - 3 NR(a) NR(a + 3)) { u32 v; memcpy(&v, mu + a, 4); a = (word)v; }
        else { SAVE(); a = (word)(u32)m_ld4(m, a); if (m->dv->halted) { stop = STOP_HALT; goto out; } }
        break;
      case OP_SW:
        x = MW(sp); sp += WB;
        if (x >= 0x1000 && x < glo - 3 NW(x) NW(x + 3)) { u32 v = (u32)a; memcpy(mu + x, &v, 4); }
        else { SAVE(); m_st4(m, x, a); if (m->dv->halted) { stop = STOP_HALT; goto out; } RECHECK(); }
        break;
      case OP_SXW: a = (word)(i32)a; break;
      case OP_PSH: sp -= WB; MW(sp) = a; break;
      case OP_OR: a = MW(sp) | a; sp += WB; break;
      case OP_XOR: a = MW(sp) ^ a; sp += WB; break;
      case OP_AND: a = MW(sp) & a; sp += WB; break;
      case OP_EQ: a = MW(sp) == a; sp += WB; break;
      case OP_NE: a = MW(sp) != a; sp += WB; break;
      case OP_LT: a = MW(sp) < a; sp += WB; break;
      case OP_GT: a = MW(sp) > a; sp += WB; break;
      case OP_LE: a = MW(sp) <= a; sp += WB; break;
      case OP_GE: a = MW(sp) >= a; sp += WB; break;
      case OP_SHL: a = (word)((uword)MW(sp) << (a & (WBITS - 1))); sp += WB; break;
      case OP_SHR: a = MW(sp) >> (a & (WBITS - 1)); sp += WB; break;
      case OP_ADD: a = (word)((uword)MW(sp) + (uword)a); sp += WB; break;
      case OP_SUB: a = (word)((uword)MW(sp) - (uword)a); sp += WB; break;
      case OP_MUL: a = (word)((uword)MW(sp) * (uword)a); sp += WB; break;
      case OP_DIV: { word t = MW(sp); a = a == 0 ? 0 : a == -1 ? (word)((uword)0 - (uword)t) : t / a; sp += WB; break; }
      case OP_MOD: { word t = MW(sp); a = a == 0 ? 0 : a == -1 ? 0 : t % a; sp += WB; break; }

      case OP_LDL: a = MW((uword)bp + ((uword)MW(pc) << WSH)); pc += WB; break;
      case OP_LDG: x = MW(pc); pc += WB; if ((x & (WB - 1)) == 0 && x >= 0x1000 NR(x)) a = mw[((uword)x >> WSH) & wm]; else { m->cycle = cycle; a = m_ldw(m, x); } break;
      case OP_PSHL: a = MW((uword)bp + ((uword)MW(pc) << WSH)); pc += WB; sp -= WB; MW(sp) = a; break;
      case OP_PSHG: x = MW(pc); pc += WB; if ((x & (WB - 1)) == 0 && x >= 0x1000 NR(x)) a = mw[((uword)x >> WSH) & wm]; else { m->cycle = cycle; a = m_ldw(m, x); } sp -= WB; MW(sp) = a; break;
      case OP_LEAP: a = (word)((uword)bp + ((uword)MW(pc) << WSH)); pc += WB; sp -= WB; MW(sp) = a; break;
      case OP_IMMP: a = MW(pc); pc += WB; sp -= WB; MW(sp) = a; break;
      case OP_LIP:
        if ((a & (WB - 1)) == 0 && a >= 0x1000 && a < glo NR(a)) a = mw[(uword)a >> WSH];
        else { SAVE(); a = m_ldw(m, a); if (m->dv->halted) { stop = STOP_HALT; goto out; } }
        sp -= WB; MW(sp) = a;
        break;
      case OP_ADDL:
        x = (word)((uword)MW(sp) + (uword)a); sp += WB;
        if ((x & (WB - 1)) == 0 && x >= 0x1000 && x < glo NR(x)) a = mw[(uword)x >> WSH];
        else { SAVE(); a = m_ldw(m, x); if (m->dv->halted) { stop = STOP_HALT; goto out; } }
        break;
      case OP_STL: MW((uword)bp + ((uword)MW(pc) << WSH)) = a; pc += WB; break;
      case OP_POPA: a = MW(sp); sp += WB; break;

      case OP_JSRI: x = MW(pc); sp -= WB; MW(sp) = pc + WB; SAVE(); pc = m_ldw(m, x); break;
      case OP_JSRS: x = MW(pc); sp -= WB; MW(sp) = pc + WB; pc = MW((uword)bp + ((uword)x << WSH)); break;
      case OP_JMPA: pc = a; break;
      case OP__JMP: pc = MW(sp); sp += WB; break;
      case OP__ADJ: sp = (word)((uword)sp + ((uword)MW(sp) << WSH)); break;
      case OP_C4CY: a = (word)cycle; break;

      case OP_OPCD:
        op = MW(sp);
        if (has_operand(op)) {
          SAVE();
          opv_note(m, op);
          trap(m, TRAP_OPV, op, m->trap_handler);
          m->cycle_interval = 0; m->mode = 0;
          LOAD();
          interval = 0; next_irq = 0;
          chk = need_checks(m); next_chk = 0; lim = -1;
          a = (word)cycle;
          break;
        }
        if (is_plain_op(op)) {
          SAVE();
          opcd(m, op);
          LOAD();
          if (m->dv->halted) { stop = STOP_HALT; goto out; }
          interval = m->cycle_interval;
          next_irq = interval > 0 ? next_multiple(cycle, interval) : 0;
          chk = need_checks(m); next_chk = 0; lim = -1;
          break;
        }
        goto fpu;

      case OP_FPU:
      fpu:
        if (op == OP_FPU) {
          x = MW(sp);
          if ((uword)(x - 1) < 8 && !m->no_fpu) { a = fpu_float(x, MW(sp + WB), MW(sp + 2 * WB)); break; }
          if ((uword)(x - 17) < 10 && x != 21 && !m->no_fpu) {
            /* a double's, if its addresses are all plain memory (c4m.js fpuPlain) */
            static const int FA = 0x2af, FB = 0x02f, FR = 0x14f;
            int bit = 1 << (x - 17);
            word pa = MW(sp + WB), pb = MW(sp + 2 * WB), pr = MW(sp + 3 * WB);
            int ok = 1;
            /* a double is 8 bytes: below glo with room for it */
            if ((FA & bit) && !((pa & (WB - 1)) == 0 && pa >= 0x1000 && pa < glo - (8 - WB))) ok = 0;
            if ((FB & bit) && !((pb & (WB - 1)) == 0 && pb >= 0x1000 && pb < glo - (8 - WB))) ok = 0;
            if ((FR & bit) && !((pr & (WB - 1)) == 0 && pr >= 0x1000 && pr < glo - (8 - WB))) ok = 0;
            if (ok) {
              word v;
              fpu_double_plain(mu, x, pa, (uword)pb, (uword)pr, &v);
              a = v;
              break;
            }
          }
        }
        /* fall through */
      default: {
        SAVE();
        if (op >= ACC_BASE && op < ACC_END && accel_fast(m, op) == 0) { a = m->a; break; }
        int s = sys(m, op);
        LOAD();
        cycle = m->cycle;
        RECHECK();
        if (s != STOP_BUDGET) { stop = s; goto out; }
        if (m->dv->halted) { stop = STOP_HALT; goto out; }
      }
    }
  }
out:
#if RUN_DBG
  rg[130] = ipc;
#endif
  SAVE();
  if (m->dv->halted) stop = STOP_HALT;
  return stop;
#undef MW
#undef SAVE
#undef LOAD
#undef RECHECK
#undef NW
#undef NR
}
