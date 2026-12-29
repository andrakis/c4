/* mmu-loop.h -- mmu.c's user-mode loop (run_user): mmu.js's runUser.
 *
 * mmu.c includes it twice: as run_user (RUN_DBG 0), and as run_user_dbg
 * (RUN_DBG 1), the debugger's (dbg.c, plan-debugger.md),
 * which looks before each instruction at a byte of the user breakpoints'
 * page table -- the task's virtual addresses -- or at the byte that says
 * an access or a catch is due, and stops there for one, and keeps the
 * branch ring. A watched frame is never in the arrays (mmu.c xlate), so
 * its loads and stores take the slow way, which looks at the watchpoints.
 * The plain copy is the loop as it was. */
static int RUN_NAME(mmu *u, i64 max_cycles) {
  machine *m = u->m;
  word *const mw = m->w;
  u8 *const mu = m->u8;
  const u32 wm = ENG_WMASK(m);
#define MW(x) mw[((uword)(x) >> WSH) & wm]
  const i32 *const rd = u->rd, *const wr = u->wr;
  if (m->dv->halted) return STOP_HALT;
  const int ident = !u->general;
  word pc = m->pc, sp = m->sp, bp = m->bp, a = m->a;
  i64 cycle = m->cycle;
  const i64 end = cycle + max_cycles;
  word interval = m->cycle_interval;
  i64 next_irq = interval > 0 ? next_multiple(cycle, interval) : 0;
  int chk = eng_need_checks(m);
  i64 next_chk = 0, lim = -1, yy;
  int stop = STOP_BUDGET;
  word op = 0, x = 0, y = 0, p = 0; uword v = 0;
  word s_lo = u->s_lo, s_len = u->s_len, s_off = u->s_off;
  word c_lo = u->c_lo, c_len = u->c_len, c_off = u->c_off;
  m->vm = 1;
#if RUN_DBG
  const u8 *const bpu = m->dbg_bpu;
  word *const rg = m->dbg_ring;
  word ipc = rg[130], rx = 0;
#endif
#define SAVEP(P) (m->pc = (P), m->sp = sp, m->bp = bp, m->a = a, m->cycle = cycle)
#define LOAD() (pc = m->pc, sp = m->sp, bp = m->bp, a = m->a)
#define SWITCH_OUT() do { stop = STOP_SWITCH; goto out; } while (0)
#define FAULTED() do { if (!m->mode) SWITCH_OUT(); } while (0)
#define FAULTED_H() do { if (!m->mode || m->dv->halted) { stop = m->dv->halted ? STOP_HALT : STOP_SWITCH; goto out; } } while (0)
#define URECHECK() do { interval = m->cycle_interval; \
    next_irq = interval > 0 ? next_multiple(cycle, interval) : 0; \
    chk = eng_need_checks(m); next_chk = 0; lim = -1; } while (0)
  /* how far the code window is good for after a jump (no -1: the jump's own) */
#define CODE_LIM() do { if ((uword)(pc - c_lo) < (uword)c_len) { \
      yy = cycle + ((word)((uword)c_lo + (uword)c_len + WB - (uword)pc) >> (WSH + 1)); if (yy < lim) lim = yy; } else lim = -1; } while (0)
#define STACK_LIM() do { x = sp - s_lo; if (x < WB || x > s_len - WB) lim = -1; \
    else { yy = cycle + ((x < s_len - x ? x : s_len - x) >> WSH); if (yy < lim) lim = yy; } } while (0)
#define CW(x) MW((uword)(x) + (uword)c_off)
#define SW(x) MW((uword)(x) + (uword)s_off)

  for (;;) {
#if RUN_DBG
    if ((bpu[((uword)pc >> 12) & 0xfffff] | m->dbg_wst) && dbg_at_u(m, pc, sp, bp, a, cycle, ipc)) { stop = STOP_DEBUG; goto out; }
#endif
    if (++cycle > lim) {
      if (cycle > end) { --cycle; break; }
      if (chk && cycle >= next_chk) {
        SAVEP(pc);
        next_chk = eng_boundary(m, cycle, next_irq);
        next_irq = m->b_next_irq;
        if (m->b_fired) {
          LOAD();
          interval = m->cycle_interval;
          chk = eng_need_checks(m);
          FAULTED_H();
        }
      }
      /* the code window: pc has left it, or may have */
      if ((uword)(pc - c_lo) >= (uword)c_len) {
        SAVEP(pc);
        c_fill(u, pc);
        FAULTED_H();
        c_lo = u->c_lo; c_len = u->c_len; c_off = u->c_off;
        if (ident && c_off != 0) { u->general = 1; SWITCH_OUT(); }
      }
      /* the stack window: a word either side of sp */
      x = sp - s_lo;
      if (x < WB || x > s_len - WB) {
        SAVEP(pc);
        if (!s_fix(u, sp)) {
          stack_fault(u, sp);
          stop = m->dv->halted ? STOP_HALT : STOP_SWITCH;
          goto out;
        }
        s_lo = u->s_lo; s_len = u->s_len; s_off = u->s_off;
        if (ident && s_off != 0) { u->general = 1; SWITCH_OUT(); }
        x = sp - s_lo;
      }
      /* how many instructions run before the next look */
      lim = chk && next_chk - 1 < end ? next_chk - 1 : end;
      yy = cycle + ((word)((uword)c_lo + (uword)c_len + WB - (uword)pc) >> (WSH + 1)) - 1;
      if (yy < lim) lim = yy;
      yy = cycle + ((x < s_len - x ? x : s_len - x) >> WSH) - 1;
      if (yy < lim) lim = yy;
      if (lim < cycle) lim = cycle;
    }

#if RUN_DBG
    rx = pc - ipc;
    if (rx != WB && rx != 2 * WB && rx != 0) {
      int k = (int)rg[128];
      rg[k] = ipc; rg[k + 1] = pc; rg[128] = (k + 2) & 127;
      if (rg[129] < 64) rg[129]++;
    }
    ipc = pc;
#endif
    op = CW(pc);
    pc += WB;

    switch (op) {
      case OP_LEA: a = (word)((uword)bp + ((uword)CW(pc) << WSH)); pc += WB; break;
      case OP_IMM: a = CW(pc); pc += WB; break;
      case OP_JMP: pc = CW(pc); CODE_LIM(); break;
      case OP_JSR: sp -= WB; SW(sp) = pc + WB; pc = CW(pc); CODE_LIM(); break;
      case OP_BZ: if (a) pc += WB; else { pc = CW(pc); CODE_LIM(); } break;
      case OP_BNZ: if (a) { pc = CW(pc); CODE_LIM(); } else pc += WB; break;
      case OP_ENT:
        sp -= WB; SW(sp) = bp; bp = sp;
        sp = (word)((uword)sp - ((uword)CW(pc) << WSH)); pc += WB;
        STACK_LIM();
        break;
      case OP_ADJ: sp = (word)((uword)sp + ((uword)CW(pc) << WSH)); pc += WB; STACK_LIM(); break;
      case OP_LEV:
        if ((i64)(uword)(bp - s_lo) < (i64)s_len - WB) { x = SW(bp); y = SW(bp + WB); }
        else {
          SAVEP(pc - WB);
          x = s_rd(u, bp);
          FAULTED();
          y = s_rd(u, bp + WB);
          FAULTED();
        }
        sp = bp + 2 * WB; bp = x; pc = y;
        STACK_LIM();
        CODE_LIM();
        break;
      case OP_LI:
        v = (uword)a >> 12; p = v < LIMIT ? rd[v] : -1;
        if (p >= 0 && (a & (WB - 1)) == 0) a = mw[((uword)p | ((uword)a & 4095)) >> WSH];
        else { SAVEP(pc - WB); a = p_rd32(u, a); FAULTED(); }
        break;
      case OP_LC:
        v = (uword)a >> 12; p = v < LIMIT ? rd[v] : -1;
        if (p >= 0) a = (int8_t)mu[(uword)p | ((uword)a & 4095)];
        else { SAVEP(pc - WB); a = p_rd8(u, a); FAULTED(); }
        break;
      case OP_SI:
        x = SW(sp);
        v = (uword)x >> 12; p = v < LIMIT ? wr[v] : -1;
        if (p >= 0 && (x & (WB - 1)) == 0) { mw[((uword)p | ((uword)x & 4095)) >> WSH] = a; sp += WB; }
        else {
          SAVEP(pc - WB);
          p_wr32(u, x, a);
          FAULTED_H();
          sp += WB;
          /* a store into the device window can change what is pending */
          URECHECK();
        }
        break;
      case OP_SC:
        x = SW(sp);
        v = (uword)x >> 12; p = v < LIMIT ? wr[v] : -1;
        if (p >= 0) { mu[(uword)p | ((uword)x & 4095)] = (u8)a; sp += WB; }
        else {
          SAVEP(pc - WB);
          p_wr8(u, x, a);
          FAULTED_H();
          sp += WB;
          URECHECK();
        }
        a = (int8_t)a;
        break;
      /* 16 bits: both bytes in one page, or the long way */
      case OP_LH:
      case OP_LHU:
        v = (uword)a >> 12; p = v < LIMIT ? rd[v] : -1;
        if (p >= 0 && (a & 4095) != 4095) { y = (word)((uword)p | ((uword)a & 4095)); a = mu[y] | mu[y + 1] << 8; }
        else { SAVEP(pc - WB); a = p_rd16(u, a); FAULTED(); }
        if (op == OP_LH) a = (int16_t)a; else a = a & 0xffff;
        break;
      case OP_SH:
        x = SW(sp);
        v = (uword)x >> 12; p = v < LIMIT ? wr[v] : -1;
        if (p >= 0 && (x & 4095) != 4095) { y = (word)((uword)p | ((uword)x & 4095)); mu[y] = (u8)a; mu[y + 1] = (u8)(a >> 8); sp += WB; }
        else {
          SAVEP(pc - WB);
          p_wr16(u, x, a);
          FAULTED_H();
          sp += WB;
          URECHECK();
        }
        break;
      case OP_LSR: a = (word)((uword)SW(sp) >> (a & (WBITS - 1))); sp += WB; break;
      case OP_LCU:
        v = (uword)a >> 12; p = v < LIMIT ? rd[v] : -1;
        if (p >= 0) a = mu[(uword)p | ((uword)a & 4095)];
        else { SAVEP(pc - WB); a = p_rd8(u, a) & 255; FAULTED(); }
        break;
      /* 32 bits (docs/c4-32bit-access.md): four bytes in one page, or the long way */
      case OP_LW:
      case OP_LWU:
        v = (uword)a >> 12; p = v < LIMIT ? rd[v] : -1;
        if (p >= 0 && (a & 4095) <= 4092) { u32 w4; memcpy(&w4, mu + ((uword)p | ((uword)a & 4095)), 4); a = (word)(i32)w4; }
        else { SAVEP(pc - WB); a = p_rd4(u, a); FAULTED(); }
        if (op == OP_LWU) a = (word)(u32)a;
        break;
      case OP_SW:
        x = SW(sp);
        v = (uword)x >> 12; p = v < LIMIT ? wr[v] : -1;
        if (p >= 0 && (x & 4095) <= 4092) { u32 w4 = (u32)a; memcpy(mu + ((uword)p | ((uword)x & 4095)), &w4, 4); sp += WB; }
        else {
          SAVEP(pc - WB);
          p_wr4(u, x, a);
          FAULTED_H();
          sp += WB;
          URECHECK();
        }
        break;
      case OP_SXW: a = (word)(i32)a; break;
      case OP_PSH: sp -= WB; SW(sp) = a; break;
      case OP_OR: a = SW(sp) | a; sp += WB; break;
      case OP_XOR: a = SW(sp) ^ a; sp += WB; break;
      case OP_AND: a = SW(sp) & a; sp += WB; break;
      case OP_EQ: a = SW(sp) == a; sp += WB; break;
      case OP_NE: a = SW(sp) != a; sp += WB; break;
      case OP_LT: a = SW(sp) < a; sp += WB; break;
      case OP_GT: a = SW(sp) > a; sp += WB; break;
      case OP_LE: a = SW(sp) <= a; sp += WB; break;
      case OP_GE: a = SW(sp) >= a; sp += WB; break;
      case OP_SHL: a = (word)((uword)SW(sp) << (a & (WBITS - 1))); sp += WB; break;
      case OP_SHR: a = SW(sp) >> (a & (WBITS - 1)); sp += WB; break;
      case OP_ADD: a = (word)((uword)SW(sp) + (uword)a); sp += WB; break;
      case OP_SUB: a = (word)((uword)SW(sp) - (uword)a); sp += WB; break;
      case OP_MUL: a = (word)((uword)SW(sp) * (uword)a); sp += WB; break;
      case OP_DIV: { word t = SW(sp); a = a == 0 ? 0 : a == -1 ? (word)((uword)0 - (uword)t) : t / a; sp += WB; break; }
      case OP_MOD: { word t = SW(sp); a = a == 0 ? 0 : a == -1 ? 0 : t % a; sp += WB; break; }

      case OP_LDL:
        y = (word)((uword)bp + ((uword)CW(pc) << WSH));
        if ((uword)(y - s_lo) < (uword)s_len) a = SW(y);
        else { SAVEP(pc - WB); a = s_rd(u, y); FAULTED(); }
        pc += WB;
        break;
      case OP_LDG:
        x = CW(pc);
        v = (uword)x >> 12; p = v < LIMIT ? rd[v] : -1;
        if (p >= 0 && (x & (WB - 1)) == 0) a = mw[((uword)p | ((uword)x & 4095)) >> WSH];
        else { SAVEP(pc - WB); a = p_rd32(u, x); FAULTED(); }
        pc += WB;
        break;
      case OP_PSHL:
        y = (word)((uword)bp + ((uword)CW(pc) << WSH));
        if ((uword)(y - s_lo) < (uword)s_len) a = SW(y);
        else { SAVEP(pc - WB); a = s_rd(u, y); FAULTED(); }
        sp -= WB; SW(sp) = a; pc += WB;
        break;
      case OP_PSHG:
        x = CW(pc);
        v = (uword)x >> 12; p = v < LIMIT ? rd[v] : -1;
        if (p >= 0 && (x & (WB - 1)) == 0) a = mw[((uword)p | ((uword)x & 4095)) >> WSH];
        else { SAVEP(pc - WB); a = p_rd32(u, x); FAULTED(); }
        sp -= WB; SW(sp) = a; pc += WB;
        break;
      case OP_LEAP: a = (word)((uword)bp + ((uword)CW(pc) << WSH)); pc += WB; sp -= WB; SW(sp) = a; break;
      case OP_IMMP: a = CW(pc); pc += WB; sp -= WB; SW(sp) = a; break;
      case OP_LIP:
        v = (uword)a >> 12; p = v < LIMIT ? rd[v] : -1;
        if (p >= 0 && (a & (WB - 1)) == 0) a = mw[((uword)p | ((uword)a & 4095)) >> WSH];
        else { SAVEP(pc - WB); a = p_rd32(u, a); FAULTED(); }
        sp -= WB; SW(sp) = a;
        break;
      case OP_ADDL:
        x = (word)((uword)SW(sp) + (uword)a);
        v = (uword)x >> 12; p = v < LIMIT ? rd[v] : -1;
        if (p >= 0 && (x & (WB - 1)) == 0) a = mw[((uword)p | ((uword)x & 4095)) >> WSH];
        else { SAVEP(pc - WB); a = p_rd32(u, x); FAULTED(); }
        sp += WB;
        break;
      case OP_STL:
        y = (word)((uword)bp + ((uword)CW(pc) << WSH));
        if ((uword)(y - s_lo) < (uword)s_len) SW(y) = a;
        else { SAVEP(pc - WB); s_wr(u, y, a); FAULTED(); }
        pc += WB;
        break;
      case OP_POPA: a = SW(sp); sp += WB; break;

      case OP_JSRI:
        x = CW(pc);
        v = (uword)x >> 12; p = v < LIMIT ? rd[v] : -1;
        if (p >= 0 && (x & (WB - 1)) == 0) x = mw[((uword)p | ((uword)x & 4095)) >> WSH];
        else { SAVEP(pc - WB); x = p_rd32(u, x); FAULTED(); }
        sp -= WB; SW(sp) = pc + WB; pc = x; CODE_LIM();
        break;
      case OP_JSRS:
        y = (word)((uword)bp + ((uword)CW(pc) << WSH));
        if ((uword)(y - s_lo) < (uword)s_len) x = SW(y);
        else { SAVEP(pc - WB); x = s_rd(u, y); FAULTED(); }
        sp -= WB; SW(sp) = pc + WB; pc = x; CODE_LIM();
        break;
      case OP_JMPA: pc = a; CODE_LIM(); break;
      case OP__JMP: pc = SW(sp); sp += WB; CODE_LIM(); break;
      case OP__ADJ: sp = (word)((uword)sp + ((uword)SW(sp) << WSH)); STACK_LIM(); break;
      case OP_C4CY: a = (word)cycle; break;

      case OP_OPCD:
        op = SW(sp);
        if (has_operand(op)) {
          /* as the engine does: a (usually missed) OPV, then C4CY */
          SAVEP(pc);
          eng_opv_trap(m, op);
          LOAD();
          FAULTED();
          a = (word)cycle;
          lim = -1;
          break;
        }
        if (is_plain_op(op)) {
          SAVEP(pc);
          opcd_user(u, op, pc - WB, sp, bp, a);
          FAULTED_H();
          LOAD();
          URECHECK();
          break;
        }
        goto fpu;

      case OP_FPU:
      fpu:
        /* a float's, on the stack, if all of it is in the window (which
         * promises a word either side of sp, no more) */
        if (op == OP_FPU) {
          y = SW(sp);
          if ((uword)(y - 1) < 8 && !m->no_fpu && sp - s_lo <= s_len - 3 * WB) {
            a = fpu_float(y, SW(sp + WB), SW(sp + 2 * WB));
            break;
          }
          /* ... and a double's, if its addresses are in the arrays */
          if ((uword)(y - 17) < 10 && !m->no_fpu && sp - s_lo <= s_len - 4 * WB) {
            if (fpu_user(u, y, SW(sp + WB), SW(sp + 2 * WB), SW(sp + 3 * WB))) { a = u->fpu_v; break; }
          }
        }
        /* fall through */
      default: {
        SAVEP(pc);
        if (op >= ACC_BASE && op < ACC_END && fast_user(u, op, pc - WB, sp, bp, a) == 0) {
          FAULTED();
          a = m->a;
          break;
        }
        int s = sys_user(u, op, pc - WB, sp, bp, a);
        LOAD();
        cycle = m->cycle;
        URECHECK();
        if (s != STOP_BUDGET) { stop = s; goto out; }
        if (m->dv->halted) { stop = STOP_HALT; goto out; }
        FAULTED();
      }
    }
  }
out:
  /* a fault or a trap left the registers in the machine already */
  if (m->mode && m->vm) { m->pc = pc; m->sp = sp; m->bp = bp; m->a = a; }
#if RUN_DBG
  rg[130] = ipc;
#endif
  m->cycle = cycle;
  u->s_lo = s_lo; u->s_len = s_len; u->s_off = s_off;
  u->c_lo = c_lo; u->c_len = c_len; u->c_off = c_off;
  m->vm = 0;
  if (m->dv->halted) stop = STOP_HALT;
  return stop;
#undef MW
#undef SAVEP
#undef LOAD
#undef SWITCH_OUT
#undef FAULTED
#undef FAULTED_H
#undef URECHECK
#undef CODE_LIM
#undef STACK_LIM
#undef CW
#undef SW
}
