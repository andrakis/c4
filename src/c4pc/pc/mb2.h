/* mb2.h -- multiboot2's information as multiboot v1's (plan-hvweb W10.1,
 * ~/gate/plans/plan-hvweb-w10.md). A UEFI machine boots c4pc through
 * GRUB's x86_64-efi build, which hands it multiboot2's tags (EAX
 * 0x36d76289): this turns them into the v1 information pc.c and screen.c
 * already read (the memory, the command line, the modules, the memory map,
 * the framebuffer), copied into buffers of its own so the heap may be made
 * over the loader's, and keeps ACPI's RSDP (UEFI's firmware has it in its
 * tables, not in the BIOS area acpi.c otherwise searches). Header-only:
 * pc.c includes it; src/c4pc/tests/test-mb2.c tests it on Linux. */
#ifndef C4PC_MB2_H
#define C4PC_MB2_H
#include <stdint.h>
#include "../clib.h"                 /* not <string.h> (fortified: __memcpy_chk, which the bare libc has not) */

enum { MB2_MAGIC = 0x36d76289, MB2_NMOD = 16, MB2_NMAP = 64, MB2_CMD = 1024, MB2_STR = 2048 };

/* multiboot v1's information, as far as c4pc reads it (pc.c struct mb_info,
 * then screen.c's framebuffer fields at 88) */
struct mb2_v1 {
  uint32_t flags, mem_lower, mem_upper, boot_device, cmdline, mods_count, mods_addr, syms[4], mmap_length, mmap_addr;
  uint32_t drives_length, drives_addr, config_table, boot_loader_name, apm_table;
  uint32_t vbe_control_info, vbe_mode_info; uint16_t vbe_mode, vbe_seg, vbe_off, vbe_len;
  uint64_t fb_addr; uint32_t fb_pitch, fb_width, fb_height; uint8_t fb_bpp, fb_type;
  uint8_t pad[2];                      /* GRUB aligns v1's colour info to 4 (screen.c's mb_fb) */
  uint8_t color[6];                    /* red position, size; green; blue */
};
struct mb2_mod1 { uint32_t start, end, string, reserved; };
struct mb2_map1 { uint32_t size; uint64_t at, len; uint32_t type; } __attribute__((packed));

/* what came: v1's information, and the RSDP (0 if none) */
struct mb2_out {
  struct mb2_v1 v1;
  struct mb2_mod1 mods[MB2_NMOD];
  struct mb2_map1 map[MB2_NMAP];
  char cmd[MB2_CMD], strs[MB2_STR];
  uint8_t rsdp[36]; int rsdp_len;
  int efi;                             /* the loader said it was UEFI's (an EFI system table tag) */
};

static uint32_t mb2_r32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static uint64_t mb2_r64(const uint8_t *p) { uint64_t v; memcpy(&v, p, 8); return v; }

/* multiboot2's information at INFO into O: 0, or -1 if it is not well formed.
 * Pointers in O's v1 are to O's own buffers (32-bit addresses: c4pc's bss is
 * below 4 GB) */
static int mb2_read(const uint8_t *info, struct mb2_out *o) {
  uint32_t total = mb2_r32(info), at = 8, ns = 0;
  memset(o, 0, sizeof *o);
  if (total < 16 || total > (1u << 20)) return -1;
  while (at + 8 <= total) {
    const uint8_t *t = info + at;
    uint32_t type = mb2_r32(t), size = mb2_r32(t + 4);
    if (size < 8 || at + size > total) return -1;
    if (type == 0) break;
    if (type == 1 && size > 8) {                        /* the command line */
      uint32_t n = size - 8 < MB2_CMD - 1 ? size - 8 : MB2_CMD - 1;
      memcpy(o->cmd, t + 8, n); o->cmd[n] = 0;
      o->v1.cmdline = (uint32_t)(uintptr_t)o->cmd; o->v1.flags |= 4;
    } else if (type == 3 && size >= 16 && o->v1.mods_count < MB2_NMOD) {   /* a module */
      struct mb2_mod1 *m = &o->mods[o->v1.mods_count++];
      m->start = mb2_r32(t + 8); m->end = mb2_r32(t + 12);
      uint32_t n = 0;
      while (16 + n < size && t[16 + n]) n++;
      if (ns + n + 1 <= MB2_STR) { memcpy(o->strs + ns, t + 16, n); o->strs[ns + n] = 0; m->string = (uint32_t)(uintptr_t)(o->strs + ns); ns += n + 1; }
      o->v1.mods_addr = (uint32_t)(uintptr_t)o->mods; o->v1.flags |= 8;
    } else if (type == 4 && size >= 16) {               /* basic memory: KB below 1 MB, above */
      o->v1.mem_lower = mb2_r32(t + 8); o->v1.mem_upper = mb2_r32(t + 12); o->v1.flags |= 1;
    } else if (type == 6 && size >= 16) {               /* the memory map */
      uint32_t es = mb2_r32(t + 8), k = 0;
      if (es < 24) return -1;
      for (uint32_t p = 16; p + es <= size && k < MB2_NMAP; p += es, k++) {
        o->map[k].size = 20; o->map[k].at = mb2_r64(t + p); o->map[k].len = mb2_r64(t + p + 8); o->map[k].type = mb2_r32(t + p + 16);
      }
      o->v1.mmap_addr = (uint32_t)(uintptr_t)o->map; o->v1.mmap_length = k * (uint32_t)sizeof o->map[0]; o->v1.flags |= 0x40;
    } else if (type == 8 && size >= 32) {               /* the framebuffer */
      o->v1.fb_addr = mb2_r64(t + 8); o->v1.fb_pitch = mb2_r32(t + 16); o->v1.fb_width = mb2_r32(t + 20);
      o->v1.fb_height = mb2_r32(t + 24); o->v1.fb_bpp = t[28]; o->v1.fb_type = t[29];
      if (o->v1.fb_type == 1 && size >= 38) memcpy(o->v1.color, t + 32, 6);
      o->v1.flags |= 1u << 12;
    } else if ((type == 14 || type == 15) && size > 8) {   /* ACPI's RSDP: 1.0's (14), 2.0's (15, kept over 14's) */
      uint32_t n = size - 8 < 36 ? size - 8 : 36;
      if (type == 15 || !o->rsdp_len) { memcpy(o->rsdp, t + 8, n); o->rsdp_len = (int)n; }
    } else if (type == 11 || type == 12) o->efi = 1;    /* an EFI system table: UEFI's */
    at = (at + size + 7) & ~7u;
  }
  /* no basic-memory tag (GRUB's x86_64-efi gives none): mem_upper the usable
   * run from 1 MB in the memory map, its entries that touch or overlap one
   * another taken as one, below 4 GB */
  if (!(o->v1.flags & 1) && (o->v1.flags & 0x40)) {
    uint64_t end = 0x100000;
    int grew = 1;
    while (grew) {
      grew = 0;
      for (uint32_t k = 0; k < o->v1.mmap_length / sizeof o->map[0]; k++)
        if (o->map[k].type == 1 && o->map[k].at <= end && o->map[k].at + o->map[k].len > end) { end = o->map[k].at + o->map[k].len; grew = 1; }
    }
    if (end > 0xffffffffull) end = 0xfffff000ull;
    o->v1.mem_lower = 640; o->v1.mem_upper = (uint32_t)((end - 0x100000) / 1024);
    o->v1.flags |= 1;
  }
  return 0;
}
#endif
