/* blood.c -- Blood's accelerators (games/blood/c4/accel.mjs) in C: the
 * engine's innermost loops, chocolate-blood's a_asm.c (A.ASM in C), with
 * A.ASM's packed coordinates as a_asm.c keeps them. c4/inc/c4accel.h is
 * the game's side (BA_*); each does what accel.mjs does, the same pixels
 * in the same order and the same state after. Pixels are written as they
 * are made and vplce last: none reads what it writes, so a fault part of
 * the way runs it again to the same end. */
#include "../accel.h"
#if WB == 4                            /* the 32-bit machine's games (c4pc.h) */

/* BA_HLINE4 (cnt, pofs, edx, esi, edi, asm1, asm2, sublo, subhi, al, bl,
 * tex, pal): hlineasm4, right to left; the 64-bit pair (l, h) stepped
 * down by sub with a borrow */
static i32 hline4(machine *m) {
  i32 a[13]; acc_args(m, 13, a);
  i32 cnt = a[0], pofs = a[1], edx = a[2], esi = a[3], edi = a[4], a1 = a[5], a2 = a[6];
  u32 sublo = (u32)a[7], subhi = (u32)a[8];
  i32 al = a[9], bl = a[10], tex = a[11], pal = a[12];
  i32 aln = (32 - al) & 255, bln = (32 - bl) & 255;
  u32 mask = LSR(0xffffffffu, 32 - al - bl);
  RW(rt); RW(rp); RW(wr);
#define PX2(s, d) rd8(&rp, pal + rd8(&rt, tex + (i32)(SHL(LSR(s, aln), bl) | LSR(d, bln))) + pofs)
#define PX(o) rd8(&rp, pal + rd8(&rt, tex + (i32)(o)) + pofs)
  i32 ebp = cnt + 1;
  if (ebp <= 8) {
    while (ebp) {
      wr8(&wr, edi, PX2(esi, edx));
      esi -= a1; edx -= a2; edi--; ebp--;
    }
    return 0;
  }
  if ((edi & 1) == 0) {
    wr8(&wr, edi, PX2(esi, edx));
    esi -= a1; edx -= a2; edi--; ebp--;
  }
  if ((edi & 2) == 0) {
    i32 bh = PX2(esi, edx);
    esi -= a1; edx -= a2;
    i32 b2 = PX2(esi, edx);
    esi -= a1; edx -= a2;
    wr8(&wr, edi - 1, b2); wr8(&wr, edi, bh);
    edi -= 2; ebp -= 2;
  }
  u32 l = (u32)esi, h = (u32)edx;
  h = (h & ~255u) | (LSR(l, aln) & 255);
  l = (u32)SHL(l, al);
  edi++;
  for (;;) {
    i32 col[4];
    for (int k = 3; k >= 0; k--) {           /* d, c, b, a */
      u32 o = ((u32)SHL(h, bl) | LSR(h, 32 - bl)) & mask;
      u32 lo = l - sublo;
      h = h - subhi - (l < sublo ? 1u : 0u);
      l = lo;
      if (k == 3) edi -= 4;
      col[k] = PX(o);
    }
    ebp -= 4;
    if ((u32)ebp < 0xfffffffcu) {
      wr8(&wr, edi, col[0]); wr8(&wr, edi + 1, col[1]); wr8(&wr, edi + 2, col[2]); wr8(&wr, edi + 3, col[3]);
      continue;
    }
    if (ebp & 2) {
      wr8(&wr, edi + 2, col[2]); wr8(&wr, edi + 3, col[3]);
      col[3] = col[1];
      edi -= 2;
    }
    if (ebp & 1) wr8(&wr, edi + 3, col[3]);
    return 0;
  }
#undef PX2
#undef PX
}

/* the four columns' arrays, from their addresses */
static void four(rw_t *r, i32 p, i32 *v) { for (int k = 0; k < 4; k++) v[k] = rd32(r, p + 4 * k); }

/* BA_VLINE4 (edi, ylk, pv, pi, pb, pp, al, aln, aln16, almask, bpl):
 * vlineasm4, four columns in a 64-bit sum and a 16-bit one; vplce after */
static i32 vline4(machine *m) {
  i32 a[11]; acc_args(m, 11, a);
  i32 edi = a[0], ylk = a[1], pv = a[2], pi = a[3], pb = a[4], pp = a[5], al = a[6], aln = a[7], aln16 = a[8],
      almask = a[9], bpl = a[10];
  RW(r32); RW(rt); RW(rp); RW(wr);
  i32 vp[4], vi[4], buf[4], pal[4];
  four(&r32, pv, vp); four(&r32, pi, vi); four(&r32, pb, buf); four(&r32, pp, pal);
  i32 v1 = edi + ylk;
  edi -= v1;
#define ROT(x) ((u32)SHL(x, aln) | LSR(x, 32 - aln))
  u32 va = ROT(vi[3]), vb = ROT(vi[1]);
  u32 add1l = va & 0xffff0000u, add1h = ((u32)vi[2] & 0xfffffe00u) + (va & 0x1ff);
  u32 add2l = (vb >> 16) & 0xffff, add2h = ((u32)vi[0] & 0xfffffe00u) + (vb & 0x1ff);
  va = ROT(vp[3]); vb = ROT(vp[1]);
#undef ROT
  u32 l = (va & 0xffff0000u) | (vb >> 16);
  u32 h = ((u32)vp[2] & 0xfffffe00u) + (va & 0x1ff);
  u32 h2 = ((u32)vp[0] & 0xfffffe00u) + (vb & 0x1ff);
  do {
    u32 o0 = LSR(h2, al), o1 = h2 & (u32)almask, o2 = LSR(h, al), o3 = h & (u32)almask;
    u32 nl = l + add1l;
    h = h + add1h + (nl < l ? 1u : 0u);
    l = nl;
    u32 lw = ((l & 0xffff) + add2l) & 0xffff;
    l = (l & 0xffff0000u) | lw;
    if (lw < add2l) h2++;
    h2 += add2h;
    o0 = (o0 & ~255u) | (u32)rd8(&rt, buf[0] + (i32)o0);
    o1 = (o1 & ~255u) | (u32)rd8(&rt, buf[1] + (i32)o1);
    o2 = (o2 & ~255u) | (u32)rd8(&rt, buf[2] + (i32)o2);
    o3 = (o3 & ~255u) | (u32)rd8(&rt, buf[3] + (i32)o3);
    i32 at = v1 + edi;
    wr8(&wr, at, rd8(&rp, pal[0] + (i32)o0));
    wr8(&wr, at + 1, rd8(&rp, pal[1] + (i32)o1));
    wr8(&wr, at + 2, rd8(&rp, pal[2] + (i32)o2));
    wr8(&wr, at + 3, rd8(&rp, pal[3] + (i32)o3));
    edi += bpl;
  } while (edi < 0);
  RW(w32);
  wr32(&w32, pv + 8, (i32)h);
  wr32(&w32, pv, (i32)h2);
  wr32(&w32, pv + 12, (i32)((u32)SHL(h, al) + LSR(l, aln)));
  wr32(&w32, pv + 4, (i32)((u32)SHL(h2, al) + (LSR(l, aln16) & 0xffff)));
  return 0;
}

/* BA_MVLINE4 (ecx, edi, pv, pi, pb, pp, al, bpl): mvlineasm4, texel 255
 * left out; its counters in vplce[0]'s low byte and asm3's */
static i32 mvline4(machine *m) {
  i32 a[8]; acc_args(m, 8, a);
  i32 ecx = a[0], edi = a[1], pv = a[2], pi = a[3], pb = a[4], pp = a[5], al = a[6], bpl = a[7];
  RW(r32); RW(rt); RW(rp); RW(wr);
  i32 p[4], vi[4], buf[4], pal[4];
  four(&r32, pv, p); four(&r32, pi, vi); four(&r32, pb, buf); four(&r32, pp, pal);
  u32 p0 = (u32)p[0], p1 = (u32)p[1], p2 = (u32)p[2], p3 = (u32)p[3];
  u32 i0 = (u32)(vi[0] & ~255), i1 = (u32)(vi[1] & ~255), i2 = (u32)vi[2], i3 = (u32)vi[3];
  p0 = (p0 & ~255u) | (u32)((ecx + 1) & 255);
  i32 blocks = ((ecx >> 8) + 1) & 255;
  edi -= bpl;
  do {
    for (;;) {
      u32 cl = ((p0 & 255) - 1) & 255;
      p0 = (p0 & ~255u) | cl;
      if (!cl) break;
      u32 o0 = LSR(p0, al), o1 = LSR(p1, al), o2 = LSR(p2, al), o3 = LSR(p3, al);
      i32 t0 = rd8(&rt, buf[0] + (i32)o0), t1 = rd8(&rt, buf[1] + (i32)o1);
      i32 t2 = rd8(&rt, buf[2] + (i32)o2), t3 = rd8(&rt, buf[3] + (i32)o3);
      o0 = (o0 & ~255u) | (u32)t0; o1 = (o1 & ~255u) | (u32)t1;
      o2 = (o2 & ~255u) | (u32)t2; o3 = (o3 & ~255u) | (u32)t3;
      p0 += i0; p1 += i1; p2 += i2; p3 += i3;
      i32 ca = rd8(&rp, pal[0] + (i32)o0), cb = rd8(&rp, pal[1] + (i32)o1);
      i32 cc = rd8(&rp, pal[2] + (i32)o2), cd = rd8(&rp, pal[3] + (i32)o3);
      edi += bpl;
      if (t0 < 255) wr8(&wr, edi, ca);
      if (t1 < 255) wr8(&wr, edi + 1, cb);
      if (t2 < 255) wr8(&wr, edi + 2, cc);
      if (t3 < 255) wr8(&wr, edi + 3, cd);
    }
    blocks = (blocks - 1) & 255;
  } while (blocks);
  RW(w32);
  wr32(&w32, pv, (i32)p0); wr32(&w32, pv + 4, (i32)p1); wr32(&w32, pv + 8, (i32)p2); wr32(&w32, pv + 12, (i32)p3);
  return 0;
}

/* BA_VLINE1 (eax, ebx, ecx, edx, esi, edi, al, bpl): vlineasm1, ecx + 1
 * pixels; the coordinate after */
static i32 vline1(machine *m) {
  i32 a[8]; acc_args(m, 8, a);
  i32 inc = a[0], pal = a[1], n = a[2], v = a[3], buf = a[4], edi = a[5], al = a[6], bpl = a[7];
  RW(rt); RW(rp); RW(wr);
  n++;
  edi -= bpl;
  do {
    u32 o = LSR(v, al);
    v += inc;
    edi += bpl;
    wr8(&wr, edi, rd8(&rp, pal + rd8(&rt, buf + (i32)o)));
  } while (--n);
  return v;
}

/* BA_MVLINE1: mvlineasm1, texel 255 left out */
static i32 mvline1(machine *m) {
  i32 a[8]; acc_args(m, 8, a);
  i32 inc = a[0], pal = a[1], n = a[2], v = a[3], buf = a[4], edi = a[5], al = a[6], bpl = a[7];
  RW(rt); RW(rp); RW(wr);
  do {
    u32 o = LSR(v, al);
    v += inc;
    i32 c = rd8(&rt, buf + (i32)o);
    if (c != 255) wr8(&wr, edi, rd8(&rp, pal + c));
    edi += bpl;
  } while (--n >= 0);
  return v;
}

const acc_fn acc_blood[] = {hline4, vline4, mvline4, vline1, mvline1};
const int acc_blood_n = sizeof acc_blood / sizeof acc_blood[0];
#endif
