/* test-mb2.c -- pc/mb2.h on Linux (plan-hvweb W10.1, make test-mb2):
 * multiboot2's information, as GRUB's x86_64-efi build gives it, turned into
 * the v1 information pc.c and screen.c read. A made-up info block with each
 * tag c4pc takes (the command line, two modules, the basic memory, the
 * memory map, the framebuffer, ACPI's RSDP 1.0 and 2.0, an EFI system
 * table), and tags it skips; then one not well formed. Built -no-pie, so its
 * buffers sit below 4 GB as c4pc's bss does (v1's addresses are 32 bits). */
#include <stdio.h>
#include <string.h>
#include <stddef.h>
#include "pc/mb2.h"

static int fail, oks;
static void ok(int c, const char *m) { printf("  %s %s\n", c ? "ok   " : "FAIL ", m); if (c) oks++; else fail = 1; }

static unsigned char info[4096] __attribute__((aligned(8)));
static unsigned at;
static void w32(unsigned v) { memcpy(info + at, &v, 4); at += 4; }
static void tag(unsigned type, const void *body, unsigned n) {
  w32(type); w32(8 + n); memcpy(info + at, body, n); at += n; at = (at + 7) & ~7u;
}
static struct mb2_out o;

int main(void) {
  printf("test-mb2: multiboot2's tags as multiboot v1's information (pc/mb2.h)\n");
  ok(offsetof(struct mb2_v1, mmap_addr) == 48 && offsetof(struct mb2_v1, fb_addr) == 88 && offsetof(struct mb2_v1, fb_bpp) == 108 &&
     offsetof(struct mb2_v1, color) == 112, "v1's layout: the memory map's address at 48, the framebuffer's at 88, its depth 108, colours 112 (screen.c's)");
  at = 8;
  tag(1, "--hv --mmu -- --desktop", 24);
  { unsigned char b[8 + 12]; unsigned s = 0x200000, e = 0x300000; memcpy(b, &s, 4); memcpy(b + 4, &e, 4); memcpy(b + 8, "c4ix32.c4r", 11); tag(3, b, 19); }
  { unsigned char b[8 + 16]; unsigned s = 0x300000, e = 0x1300000; memcpy(b, &s, 4); memcpy(b + 4, &e, 4); memcpy(b + 8, "disk.tar drive", 15); tag(3, b, 23); }
  { unsigned b[2] = { 639, 1047552 }; tag(4, b, 8); }
  { unsigned char b[8 + 3 * 24]; unsigned es = 24, ev = 0; memcpy(b, &es, 4); memcpy(b + 4, &ev, 4);
    unsigned long long e[3][2] = { { 0, 0x9fc00 }, { 0x100000, 0x3ff00000 }, { 0x100000000ull, 0x40000000ull } };
    unsigned ty[3] = { 1, 1, 1 };
    for (int k = 0; k < 3; k++) { memcpy(b + 8 + 24 * k, &e[k][0], 8); memcpy(b + 16 + 24 * k, &e[k][1], 8); memcpy(b + 24 + 24 * k, &ty[k], 4); memset(b + 28 + 24 * k, 0, 4); }
    tag(6, b, 8 + 3 * 24); }
  tag(2, "GRUB 2.14", 10);                                /* the loader's name: not taken */
  { unsigned char b[30]; memset(b, 0, sizeof b);
    unsigned long long a = 0x80000000ull; unsigned p = 4096, wd = 1024, ht = 768;
    memcpy(b, &a, 8); memcpy(b + 8, &p, 4); memcpy(b + 12, &wd, 4); memcpy(b + 16, &ht, 4); b[20] = 32; b[21] = 1;
    b[24] = 16; b[25] = 8; b[26] = 8; b[27] = 8; b[28] = 0; b[29] = 8;
    tag(8, b, 30); }
  { unsigned char r[20]; memset(r, 0, sizeof r); memcpy(r, "RSD PTR ", 8); r[15] = 0; tag(14, r, 20); }
  { unsigned char r[36]; memset(r, 0, sizeof r); memcpy(r, "RSD PTR ", 8); r[15] = 2; tag(15, r, 36); }
  { unsigned long long st = 0x7fe00000ull; tag(12, &st, 8); }
  w32(0); w32(8);                                         /* the end */
  { unsigned total = at; memcpy(info, &total, 4); memset(info + 4, 0, 4); }
  ok(mb2_read(info, &o) == 0, "a block of 11 tags: read");
  ok((o.v1.flags & 4) && !strcmp((char *)(uintptr_t)o.v1.cmdline, "--hv --mmu -- --desktop"), "... the command line, copied (flag 4)");
  struct mb2_mod1 *m = (struct mb2_mod1 *)(uintptr_t)o.v1.mods_addr;
  ok((o.v1.flags & 8) && o.v1.mods_count == 2 && m[0].start == 0x200000 && m[0].end == 0x300000 && !strcmp((char *)(uintptr_t)m[0].string, "c4ix32.c4r") &&
     m[1].start == 0x300000 && !strcmp((char *)(uintptr_t)m[1].string, "disk.tar drive"), "... two modules: where, and their strings (disk.tar drive)");
  ok((o.v1.flags & 1) && o.v1.mem_lower == 639 && o.v1.mem_upper == 1047552, "... the basic memory (flag 1): 639 KB, 1047552 KB");
  const unsigned char *mp = (const unsigned char *)(uintptr_t)o.v1.mmap_addr;
  unsigned long long a2; unsigned sz, t2;
  memcpy(&sz, mp + 48, 4); memcpy(&a2, mp + 52, 8); memcpy(&t2, mp + 68, 4);
  ok((o.v1.flags & 0x40) && o.v1.mmap_length == 72 && sz == 20 && a2 == 0x100000000ull && t2 == 1,
     "... the memory map (flag 0x40): 3 entries in v1's form (size 20, then the address, the length, the type), the third above 4 GB");
  ok((o.v1.flags & (1u << 12)) && o.v1.fb_addr == 0x80000000ull && o.v1.fb_pitch == 4096 && o.v1.fb_width == 1024 && o.v1.fb_height == 768 &&
     o.v1.fb_bpp == 32 && o.v1.fb_type == 1 && o.v1.color[0] == 16 && o.v1.color[2] == 8 && o.v1.color[4] == 0,
     "... the framebuffer (flag 12): 1024x768x32 RGB at 2 GB, pitch 4096, red at 16, green 8, blue 0");
  ok(o.rsdp_len == 36 && o.rsdp[15] == 2 && !memcmp(o.rsdp, "RSD PTR ", 8), "... ACPI's RSDP: 2.0's (36 bytes) taken over 1.0's");
  ok(o.efi, "... an EFI system table: the machine is UEFI's");
  /* 1.0's RSDP alone */
  at = 8;
  { unsigned char r[20]; memset(r, 0, sizeof r); memcpy(r, "RSD PTR ", 8); tag(14, r, 20); }
  w32(0); w32(8);
  { unsigned total = at; memcpy(info, &total, 4); }
  ok(mb2_read(info, &o) == 0 && o.rsdp_len == 20 && !o.efi && !o.v1.flags, "only ACPI 1.0's RSDP: its 20 bytes; nothing else said");
  /* UEFI's GRUB: a memory map and no basic-memory tag: mem_upper from the map's
   * usable run from 1 MB (two entries that touch, one past a hole not counted) */
  at = 8;
  { unsigned char b[8 + 4 * 24]; unsigned es = 24, ev = 0; memcpy(b, &es, 4); memcpy(b + 4, &ev, 4);
    unsigned long long e[4][2] = { { 0, 0xa0000 }, { 0x100000, 0x700000 }, { 0x800000, 0x3f000000 }, { 0x40000000, 0x10000000 } };
    unsigned ty[4] = { 1, 1, 1, 1 };
    e[3][0] = 0x40000000ull; /* past a hole: 0x3f800000-0x40000000 */
    for (int k = 0; k < 4; k++) { memcpy(b + 8 + 24 * k, &e[k][0], 8); memcpy(b + 16 + 24 * k, &e[k][1], 8); memcpy(b + 24 + 24 * k, &ty[k], 4); memset(b + 28 + 24 * k, 0, 4); }
    tag(6, b, 8 + 4 * 24); }
  w32(0); w32(8);
  { unsigned total = at; memcpy(info, &total, 4); }
  ok(mb2_read(info, &o) == 0 && (o.v1.flags & 1) && o.v1.mem_upper == (0x3f800000u - 0x100000u) / 1024,
     "no basic-memory tag (UEFI's GRUB): mem_upper from the map, 1 MB to the first hole (two entries that touch as one)");
  /* not well formed */
  at = 8;
  w32(1); w32(4000);                                      /* a tag past the block's end */
  { unsigned total = 64; memcpy(info, &total, 4); }
  ok(mb2_read(info, &o) == -1, "a tag past the block's end: refused");
  { unsigned total = 4; memcpy(info, &total, 4); }
  ok(mb2_read(info, &o) == -1, "a block of 4 bytes: refused");
  printf("test-mb2: %d ok, %s\n", oks, fail ? "FAILED" : "passed");
  return fail;
}
