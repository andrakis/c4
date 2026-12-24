#include "mem.h"
#include "mmio.h"
#include "jit.h"

char *ram;
int ram_size, ram_mask;

void mem_init() { mem_init_mb(RAM_SIZE / 0x100000); }

// B1: c4pc's guests choose their memory, a power of two (vm.cfg's mb)
void mem_init_mb(int mb) {
    ram_size = mb * 0x100000;
    ram_mask = ram_size - 1;
    ram = malloc(ram_size);
    memset(ram, 0, ram_size);
}

// RAM vs MMIO is decided by bit 31 of the (already physical, past any
// DTLB translation) address -- jor1k's Read/WriteXBig do this as
// `addr >= 0` on a genuine JS int32, which is bit 31 in disguise.
// c4lc's `int` doesn't wrap at 32 bits, so an address a register
// happens to hold sign-extended (e.g. the UART base 0x90000000,
// stored via sext(..., 32) because it doesn't fit as a positive
// 32-bit value) can arrive here as a large *negative* 64-bit number
// instead of a small positive one -- "addr < 0" would still work by
// accident for that specific case, but `addr & 0x80000000` is the
// actual, width-independent test, and is what MMIO_BIT below uses.
enum { MMIO_BIT = 0x80000000 };

i32 ram_lw(i32 addr) {
    i32 a, b0, b1, b2, b3;
    if (addr & MMIO_BIT) return mmio_read32(addr);
    a = addr & ram_mask;
    b0 = ram[a] & 0xFF;
    b1 = ram[a + 1] & 0xFF;
    b2 = ram[a + 2] & 0xFF;
    b3 = ram[a + 3] & 0xFF;
    return ((u32)b0 << 24) | (b1 << 16) | (b2 << 8) | b3;
}

// The MMIO case composes from two 8-bit reads rather than a dedicated
// mmio_read16 -- see docs/c4or1k-design.md's M5 section: a genuine
// mmio_read16/virtio_read16 pair reproducibly crashed c4m itself deep
// inside a real Linux boot (a wild pointer dereference in c4m's own
// interpreter, unrelated to any actual out-of-bounds c4or1k access as
// far as could be determined), while this byte-composed form -- built
// entirely from the already-proven-correct 8-bit path -- does not.
i32 ram_lh(i32 addr) {
    i32 a, b0, b1;
    if (addr & MMIO_BIT) return (mmio_read8(addr) << 8) | mmio_read8(addr + 1);
    a = addr & ram_mask;
    b0 = ram[a] & 0xFF;
    b1 = ram[a + 1] & 0xFF;
    return (b0 << 8) | b1;
}

i32 ram_lb(i32 addr) {
    if (addr & MMIO_BIT) return mmio_read8(addr);
    return ram[addr & ram_mask] & 0xFF;
}

// M13: every RAM store bumps the JIT's per-page generation counter so
// a translated block over code that has since been overwritten (page
// cache reuse, program loading over 9p -- which also lands here, via
// virtio.c's ram_sb calls) self-invalidates on its next lookup. This
// is the entire write-side of the JIT's coherence story, which is why
// it lives here unconditionally rather than behind a check: mem_init/
// jit_init run before anything can store (main.c), so jit_pagegen is
// always allocated by the time these run.
void ram_sw(i32 addr, i32 val) {
    i32 a;
    if (addr & MMIO_BIT) { mmio_write32(addr, val); return; }
    a = addr & ram_mask;
#ifdef C4OR1K_JIT
    ++jit_pagegen[a >> 13];
#endif
    ram[a] = (val >> 24) & 0xFF;
    ram[a + 1] = (val >> 16) & 0xFF;
    ram[a + 2] = (val >> 8) & 0xFF;
    ram[a + 3] = val & 0xFF;
}

void ram_sh(i32 addr, i32 val) {
    i32 a;
    if (addr & MMIO_BIT) { mmio_write8(addr, (val >> 8) & 0xFF); mmio_write8(addr + 1, val & 0xFF); return; }
    a = addr & ram_mask;
#ifdef C4OR1K_JIT
    ++jit_pagegen[a >> 13];
#endif
    ram[a] = (val >> 8) & 0xFF;
    ram[a + 1] = val & 0xFF;
}

void ram_sb(i32 addr, i32 val) {
    i32 a;
    if (addr & MMIO_BIT) { mmio_write8(addr, val); return; }
    a = addr & ram_mask;
#ifdef C4OR1K_JIT
    ++jit_pagegen[a >> 13];
#endif
    ram[a] = val & 0xFF;
}

// Prints nwords words starting at base, one per line, for diffing
// against tools/or1k-oracle.js's identical dump of jor1k's ram.
void ram_dump(int base, int nwords) {
    int i;
    for (i = 0; i < nwords; ++i) {
        printf("m%d=%d\n", i, ram_lw(base + i * 4));
    }
}
