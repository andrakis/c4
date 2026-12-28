# 4-byte loads and stores and a 4-byte sign extension: four opcodes

plan-lp64 (helios `~/gate/plans/plan-lp64.md`) gives c4lc's 64-bit target
an LP64 model under `-mlp64`: `int` and `unsigned` are 4 bytes, as gcc's
are, while `long` and pointers stay the 8-byte word. A 64-bit c4 machine
had no way to read or write 4 bytes alone, so step L1 adds four opcodes,
95 to 98, on every machine. Since 2026-12-28:

| | opcode | does | at a 32-bit word |
|---|---|---|---|
| 95 | `LW` | `a = *(int32_t *)a`, sign-extended to the word | `LI` |
| 96 | `LWU` | `a = *(uint32_t *)a`, zero-extended | `LI` |
| 97 | `SW` | `*(int32_t *)*sp++ = a`: the low four bytes, `a` unchanged | `SI` |
| 98 | `SXW` | `a = (int32_t)a`: bit 31 copied into the bits above it | nothing |

Four bytes, low first, at any address: as `LH` and `SH` (docs/c4-16bit.md)
the opcodes never need an aligned value. `SW` leaves `a` as `SI` and `SH`
do. None takes an operand word: they are plain opcodes, which `OPCD` can
run (`is_plain_op`, c4m.js `isPlainOp`). At a 32-bit word each is its
32-bit twin, so a 32-bit machine runs them as aliases; c4lc will never emit
them at 32 bits.

c4lc does not emit them yet (that is L2), so no image changes: every
existing program runs instruction for instruction as before.

## Why opcodes, not sequences

- **A 4-byte store cannot be made of word operations** without reading and
  writing back the 4 bytes beside it: not atomic, and wrong when another
  processor writes those bytes meanwhile.
- **A 4-byte load by `LI`** reads the 4 bytes after the value too, which
  faults at the end of a mapped page (and is a read the program never made).
- **`SXW`** is one instruction where `__c4_int32`'s re-extension is six
  (`PSH; IMM 32; SHL; PSH; IMM 32; SHR`); LP64 `int` arithmetic needs it
  after every `+ - * <<` that can leave 32 bits.
- L0 (the plan's section 11) measured what `LWU` alone takes out of today's
  64-bit programs: up to 8.3% of the instructions of an `unsigned`-heavy one
  (awk's arithmetic), the `LI; PSH; IMM 0xFFFFFFFF; AND` of every unsigned
  load; under 1% in the shell and vim.

## Every machine

| machine | where | how |
|---|---|---|
| c4m | `c4m.c` | four byte loads put together, the top byte's sign kept (`LW`) or masked (`LWU`, by `~((int)-1 << 16 << 16)`, all ones at 32 bits); `SW` four byte stores; `SXW` two shifts by the word's bits less 32, at 64 bits only. Plain C, no `unsigned` and no `short`, so plain c4 still compiles it |
| c4mpg | `c4mpg.c` | as c4m, with the guard's 4-byte range check |
| c4mp | `src/c4mp/vm.c`, `c4mp.h` | as c4m |
| c4pc | `src/c4pc/engine-loop.h`, `engine.c` | the loop: four bytes from the arena when they are below the guard (and, in the debugger's copy, on unwatched pages), else `m_ld4`/`m_st4`: an aligned 4-byte access below 0x1000 is a device register's, whole, as `LI`'s and `SI`'s are (the registers are 32 bits; `dev_wr4`, `eng_bus_wr4`); in the arena one access to a guard or a watchpoint; anything else four of `m_ld8`'s or `m_st8`'s. At a 32-bit word `m_ld4` is `m_ldw` and `m_st4` `m_stw`. `opcd` too |
| c4pc, MMU on | `src/c4pc/mmu-loop.h`, `mmu.c` | user mode: four bytes in one page through the page's translation, or `p_rd4`/`p_wr4` (`mmu_ld4`/`mmu_st4`): across a page edge byte by byte, and a fault at any byte raises it from the instruction's start, which runs again from nothing, as `LH`'s and `SH`'s do. `opcd` too |
| libjs | `libjs/c4m.js`, `mmu.js` | 32-bit images only: `LW` and `LWU` are case labels on `LI`'s code, `SW` on `SI`'s, `SXW` an empty case; `opcd()` the same |
| c4bb sim | `src/c4bb/hw/microcode.uc` | `LI`'s two microsteps, `SI`'s four, and `SXW` one step that only ends the op |
| oisc4 | `src/oisc4/oisc4.c` | its word is 8 bytes: `LW` the word at the address and two shifts through the math device (8 instructions), `LWU` the word and a mask (5), `SW` four byte stores (26), `SXW` the two shifts (7) |

`c4pcw64.elf`, `c4pc-host64w` and the 32-bit copy inside them
(`tools/c4pc-w32.sh`) build from the same source.

The name tables follow, appended as every opcode since 66 has been:
`load-c4r.c`, `c4l.c`, `src/c4cc/c4cc.c` (its token count one more,
15393), `src/c4sp/lisp/c4r.lisp`, `src/c4fc/emit.f` (`oLW` .. `oSXW`),
`src/c4bb/sim/devices.js` (the opcode-name ROM, now to 0x3EE),
`src/c4ix/user/desktop/explore.c`, `src/c4ix/ce/ce_ops.h` (written by
`tools/ce/ce-ops.mjs`), `libjs/web/opdoc.js` and
`src/c4bb/tools/opscan.mjs`. c4rdump and the debuggers name an opcode from
these tables, so they show the four.

## The test

`src/tests/c4lc_w32op.c` writes each opcode as `__c4_opcode(M + op, ...)`,
M a marker; `tools/opsub.py` finds what c4lc made of each call,
`IMM M+op; PSH; <args>; PSH; OPCD; ADJ n+1`, and rewrites it in place as
`PSH; ADJ 1; <args>; op; PSH; ADJ 1` (`PSH; ADJ 1` does nothing), so the
image runs the opcode itself with its argument in `a`. The program covers
every alignment of a 4-byte value, values with bit 31 set and clear, `SW`'s
neighbouring bytes and `a`, `SXW` around 2^31 and 2^32 and of negative
words, and values across a 4096-byte edge. gcc wrote the goldens,
`c4lc-w32op-64.txt` and (`-m32`) `c4lc-w32op-32.txt`.

`make test-c4lc` runs it (`src/tests/w32op.sh`), compiled plain and `-O`,
at 64 bits on c4m, c4mpg, c4mp and c4pc-host64w, and at 32 bits on c4m32,
c4pc-host, libjs and the c4bb sim; the c4pc hosts with the MMU and without
(a bare program runs in kernel mode, untranslated).
`src/c4pc/tests/test-c4ix-w32op.sh` (part of `test-c4pc`; `make
test-c4ix-w32op`) runs it as a C4IX program, where the MMU translates
every access: at 32 bits on c4pc-host, at 64 on c4pc-host64w, and the
32-bit program on the 64-bit kernel (compat32: c4pc-host64w's 32-bit
engine). The same lines, then a load in an unmapped page, a load across
the edge into one and a store across it, each of which must fault.

oisc4's four were checked by hand on a small program (the values of
each, against c4m's): oisc4 does not run c4lc's images in general (a
call to a `void` function, or `main` at code 0, ends the run, silently),
which is older than these opcodes.
