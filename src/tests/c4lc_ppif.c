// c4lc_ppif.c -- #if in intmax_t and uintmax_t: 64 bits, whatever the
// word (docs/busybox-port.md section 9, O2). Unsigned comparisons past
// INT_MAX, literals of all 64 bits with or without ll, -1 < 0u, the
// shifts, ~ % & | ^ ?: and unary +, and C's precedence. Each check is an
// #if whose answer is known. Built with c4lc's own preprocessor (-P) at
// 64 and 32 bits by test-c4lc, and with c4fc's by test-c4fc; gcc gives
// the same. Written by a script: one check a block, numbered.

#ifdef __GNUC__
#ifndef __c4__
#include <stdio.h>
#endif
#endif

#define ONE 1
#define WIDE 0x1FFFFFFFF
#define HALF 0xFFFFFFFF

int checks;
int fails;
void yes(int n) { checks = checks + 1; }
void no(int n) { checks = checks + 1; fails = fails + 1; printf("ppif: check %d gave the wrong answer\n", n); }

int main() {
    // 1: -1 < 0u is false
#if -1 < 0u
    no(1);
#else
    yes(1);
#endif
    // 2: -1 > 0u is true
#if -1 > 0u
    yes(2);
#else
    no(2);
#endif
    // 3: -1 < 0 is true
#if -1 < 0
    yes(3);
#else
    no(3);
#endif
    // 4: 0u - 1 > 0 is true
#if 0u - 1 > 0
    yes(4);
#else
    no(4);
#endif
    // 5: 2 - 3 < 0 is true
#if 2 - 3 < 0
    yes(5);
#else
    no(5);
#endif
    // 6: 2u - 3 > 0 is true
#if 2u - 3 > 0
    yes(6);
#else
    no(6);
#endif
    // 7: 0xFFFFFFFFFFFFFFFF == -1 is true
#if 0xFFFFFFFFFFFFFFFF == -1
    yes(7);
#else
    no(7);
#endif
    // 8: 0xFFFFFFFFFFFFFFFF > 0 is true
#if 0xFFFFFFFFFFFFFFFF > 0
    yes(8);
#else
    no(8);
#endif
    // 9: 0xFFFFFFFFFFFFFFFFULL == ~0ULL is true
#if 0xFFFFFFFFFFFFFFFFULL == ~0ULL
    yes(9);
#else
    no(9);
#endif
    // 10: 0xffffffffULL != 0xffffffffffffffffULL is true
#if 0xffffffffULL != 0xffffffffffffffffULL
    yes(10);
#else
    no(10);
#endif
    // 11: 0x7FFFFFFFFFFFFFFF > 0 is true
#if 0x7FFFFFFFFFFFFFFF > 0
    yes(11);
#else
    no(11);
#endif
    // 12: 0x7FFFFFFFFFFFFFFFu + 1 == 0x8000000000000000 is true
#if 0x7FFFFFFFFFFFFFFFu + 1 == 0x8000000000000000
    yes(12);
#else
    no(12);
#endif
    // 13: -0x7FFFFFFFFFFFFFFF - 1 < 0 is true
#if -0x7FFFFFFFFFFFFFFF - 1 < 0
    yes(13);
#else
    no(13);
#endif
    // 14: 0x8000000000000000 > 0x7FFFFFFFFFFFFFFF is true
#if 0x8000000000000000 > 0x7FFFFFFFFFFFFFFF
    yes(14);
#else
    no(14);
#endif
    // 15: 0xFFFFFFFF > 0x7FFFFFFF is true
#if 0xFFFFFFFF > 0x7FFFFFFF
    yes(15);
#else
    no(15);
#endif
    // 16: 0x80000000 > 0 is true
#if 0x80000000 > 0
    yes(16);
#else
    no(16);
#endif
    // 17: 2147483647 + 1 > 2147483647 is true
#if 2147483647 + 1 > 2147483647
    yes(17);
#else
    no(17);
#endif
    // 18: 4294967295 == 0xFFFFFFFF is true
#if 4294967295 == 0xFFFFFFFF
    yes(18);
#else
    no(18);
#endif
    // 19: 4294967296 > 4294967295 is true
#if 4294967296 > 4294967295
    yes(19);
#else
    no(19);
#endif
    // 20: (0u - 1) == 18446744073709551615u is true
#if (0u - 1) == 18446744073709551615u
    yes(20);
#else
    no(20);
#endif
    // 21: 01777777777777777777777 == 0xFFFFFFFFFFFFFFFF is true
#if 01777777777777777777777 == 0xFFFFFFFFFFFFFFFF
    yes(21);
#else
    no(21);
#endif
    // 22: 0x123456789ABCDEF0 != 0x123456789ABCDEF1 is true
#if 0x123456789ABCDEF0 != 0x123456789ABCDEF1
    yes(22);
#else
    no(22);
#endif
    // 23: 'A' == 65 is true
#if 'A' == 65
    yes(23);
#else
    no(23);
#endif
    // 24: (-1 < 0u) - 1 < 0 is true
#if (-1 < 0u) - 1 < 0
    yes(24);
#else
    no(24);
#endif
    // 25: !0u - 2 < 0 is true
#if !0u - 2 < 0
    yes(25);
#else
    no(25);
#endif
    // 26: (1u && 1u) - 2 < 0 is true
#if (1u && 1u) - 2 < 0
    yes(26);
#else
    no(26);
#endif
    // 27: 1 << 40 == 0x10000000000 is true
#if 1 << 40 == 0x10000000000
    yes(27);
#else
    no(27);
#endif
    // 28: (1u << 63) == 0x8000000000000000 is true
#if (1u << 63) == 0x8000000000000000
    yes(28);
#else
    no(28);
#endif
    // 29: 0x8000000000000000 >> 63 == 1 is true
#if 0x8000000000000000 >> 63 == 1
    yes(29);
#else
    no(29);
#endif
    // 30: -16 >> 2 == -4 is true
#if -16 >> 2 == -4
    yes(30);
#else
    no(30);
#endif
    // 31: (-1 >> 63) == -1 is true
#if (-1 >> 63) == -1
    yes(31);
#else
    no(31);
#endif
    // 32: 0xFF00 >> 8 == 0xFF is true
#if 0xFF00 >> 8 == 0xFF
    yes(32);
#else
    no(32);
#endif
    // 33: 1 << 3u == 8 is true
#if 1 << 3u == 8
    yes(33);
#else
    no(33);
#endif
    // 34: (4 >> 1u) - 3 < 0 is true
#if (4 >> 1u) - 3 < 0
    yes(34);
#else
    no(34);
#endif
    // 35: ~0 == -1 is true
#if ~0 == -1
    yes(35);
#else
    no(35);
#endif
    // 36: ~0 < 0 is true
#if ~0 < 0
    yes(36);
#else
    no(36);
#endif
    // 37: ~0u == 0xFFFFFFFFFFFFFFFF is true
#if ~0u == 0xFFFFFFFFFFFFFFFF
    yes(37);
#else
    no(37);
#endif
    // 38: ~0u > 0 is true
#if ~0u > 0
    yes(38);
#else
    no(38);
#endif
    // 39: ~0xFFFFFFFF == 0xFFFFFFFF00000000 is true
#if ~0xFFFFFFFF == 0xFFFFFFFF00000000
    yes(39);
#else
    no(39);
#endif
    // 40: ~0xFFFFFFFF == -0x100000000 is true
#if ~0xFFFFFFFF == -0x100000000
    yes(40);
#else
    no(40);
#endif
    // 41: +5 == 5 is true
#if +5 == 5
    yes(41);
#else
    no(41);
#endif
    // 42: - -5 == 5 is true
#if - -5 == 5
    yes(42);
#else
    no(42);
#endif
    // 43: -(-1) * -1 == -1 is true
#if -(-1) * -1 == -1
    yes(43);
#else
    no(43);
#endif
    // 44: -3 * 4 == -12 is true
#if -3 * 4 == -12
    yes(44);
#else
    no(44);
#endif
    // 45: 100000 * 100000 == 10000000000 is true
#if 100000 * 100000 == 10000000000
    yes(45);
#else
    no(45);
#endif
    // 46: 0x10000 * 0x10000 == 0x100000000 is true
#if 0x10000 * 0x10000 == 0x100000000
    yes(46);
#else
    no(46);
#endif
    // 47: 0x100000000u * 0x100000000 == 0 is true
#if 0x100000000u * 0x100000000 == 0
    yes(47);
#else
    no(47);
#endif
    // 48: 0xFFFFFFFFu * 0xFFFFFFFFu == 0xFFFFFFFE00000001 is true
#if 0xFFFFFFFFu * 0xFFFFFFFFu == 0xFFFFFFFE00000001
    yes(48);
#else
    no(48);
#endif
    // 49: 7 % 3 == 1 is true
#if 7 % 3 == 1
    yes(49);
#else
    no(49);
#endif
    // 50: -7 % 3 == -1 is true
#if -7 % 3 == -1
    yes(50);
#else
    no(50);
#endif
    // 51: 7 % -3 == 1 is true
#if 7 % -3 == 1
    yes(51);
#else
    no(51);
#endif
    // 52: -7 / 2 == -3 is true
#if -7 / 2 == -3
    yes(52);
#else
    no(52);
#endif
    // 53: 0xFFFFFFFFFFFFFFFF / 2 == 0x7FFFFFFFFFFFFFFF is true
#if 0xFFFFFFFFFFFFFFFF / 2 == 0x7FFFFFFFFFFFFFFF
    yes(53);
#else
    no(53);
#endif
    // 54: -2 / 2u == 0x7FFFFFFFFFFFFFFF is true
#if -2 / 2u == 0x7FFFFFFFFFFFFFFF
    yes(54);
#else
    no(54);
#endif
    // 55: 0xFFFFFFFFFFFFFFFF % 10 == 5 is true
#if 0xFFFFFFFFFFFFFFFF % 10 == 5
    yes(55);
#else
    no(55);
#endif
    // 56: 0x7FFFFFFFFFFFFFFF / -1 == -0x7FFFFFFFFFFFFFFF is true
#if 0x7FFFFFFFFFFFFFFF / -1 == -0x7FFFFFFFFFFFFFFF
    yes(56);
#else
    no(56);
#endif
    // 57: 0x123456789ABCDEF0 / 0x1000 == 0x123456789ABCD is true
#if 0x123456789ABCDEF0 / 0x1000 == 0x123456789ABCD
    yes(57);
#else
    no(57);
#endif
    // 58: 0xFFFFFFFFFFFFFFFF / 0x8000000000000001 == 1 is true
#if 0xFFFFFFFFFFFFFFFF / 0x8000000000000001 == 1
    yes(58);
#else
    no(58);
#endif
    // 59: 0xFFFFFFFFFFFFFFFF % 0x8000000000000001 == 0x7FFFFFFFFFFFFFFE is true
#if 0xFFFFFFFFFFFFFFFF % 0x8000000000000001 == 0x7FFFFFFFFFFFFFFE
    yes(59);
#else
    no(59);
#endif
    // 60: (6 & 3) == 2 is true
#if (6 & 3) == 2
    yes(60);
#else
    no(60);
#endif
    // 61: (6 | 3) == 7 is true
#if (6 | 3) == 7
    yes(61);
#else
    no(61);
#endif
    // 62: (6 ^ 3) == 5 is true
#if (6 ^ 3) == 5
    yes(62);
#else
    no(62);
#endif
    // 63: (0xF0F0F0F0F0F0F0F0 & 0x0FF00FF00FF00FF0) == 0x00F000F000F000F0 is true
#if (0xF0F0F0F0F0F0F0F0 & 0x0FF00FF00FF00FF0) == 0x00F000F000F000F0
    yes(63);
#else
    no(63);
#endif
    // 64: (0xF000000000000000 | 1) == 0xF000000000000001 is true
#if (0xF000000000000000 | 1) == 0xF000000000000001
    yes(64);
#else
    no(64);
#endif
    // 65: (0xFFFF0000FFFF0000 ^ 0xFFFFFFFFFFFFFFFF) == 0x0000FFFF0000FFFF is true
#if (0xFFFF0000FFFF0000 ^ 0xFFFFFFFFFFFFFFFF) == 0x0000FFFF0000FFFF
    yes(65);
#else
    no(65);
#endif
    // 66: (-1 & 0u) == 0 is true
#if (-1 & 0u) == 0
    yes(66);
#else
    no(66);
#endif
    // 67: (-1 | 0u) > 0 is true
#if (-1 | 0u) > 0
    yes(67);
#else
    no(67);
#endif
    // 68: (1 ? 2 : 3) == 2 is true
#if (1 ? 2 : 3) == 2
    yes(68);
#else
    no(68);
#endif
    // 69: (0 ? 2 : 3) == 3 is true
#if (0 ? 2 : 3) == 3
    yes(69);
#else
    no(69);
#endif
    // 70: (1 ? -1 : 0u) > 0 is true
#if (1 ? -1 : 0u) > 0
    yes(70);
#else
    no(70);
#endif
    // 71: (1 ? -1 : 0) < 0 is true
#if (1 ? -1 : 0) < 0
    yes(71);
#else
    no(71);
#endif
    // 72: (0 ? 1u : -1) > 0 is true
#if (0 ? 1u : -1) > 0
    yes(72);
#else
    no(72);
#endif
    // 73: (1 ? 0 ? 5 : 6 : 7) == 6 is true
#if (1 ? 0 ? 5 : 6 : 7) == 6
    yes(73);
#else
    no(73);
#endif
    // 74: 0 && 1 / 0 is false
#if 0 && 1 / 0
    no(74);
#else
    yes(74);
#endif
    // 75: 1 || 1 / 0 is true
#if 1 || 1 / 0
    yes(75);
#else
    no(75);
#endif
    // 76: (0 ? 1 / 0 : 2) == 2 is true
#if (0 ? 1 / 0 : 2) == 2
    yes(76);
#else
    no(76);
#endif
    // 77: (1 ? 2 : 1 % 0) == 2 is true
#if (1 ? 2 : 1 % 0) == 2
    yes(77);
#else
    no(77);
#endif
    // 78: 1 + 2 * 3 == 7 is true
#if 1 + 2 * 3 == 7
    yes(78);
#else
    no(78);
#endif
    // 79: 2 == 2 < 3 is false
#if 2 == 2 < 3
    no(79);
#else
    yes(79);
#endif
    // 80: 1 << 2 + 1 == 8 is true
#if 1 << 2 + 1 == 8
    yes(80);
#else
    no(80);
#endif
    // 81: 5 & 3 == 3 is true
#if 5 & 3 == 3
    yes(81);
#else
    no(81);
#endif
    // 82: (1 | 2 ^ 3 & 4) == 3 is true
#if (1 | 2 ^ 3 & 4) == 3
    yes(82);
#else
    no(82);
#endif
    // 83: 1 || 0 && 0 is true
#if 1 || 0 && 0
    yes(83);
#else
    no(83);
#endif
    // 84: 10 - 4 - 3 == 3 is true
#if 10 - 4 - 3 == 3
    yes(84);
#else
    no(84);
#endif
    // 85: 64 / 4 / 2 == 8 is true
#if 64 / 4 / 2 == 8
    yes(85);
#else
    no(85);
#endif
    // 86: defined(ONE) + defined ONE == 2 is true
#if defined(ONE) + defined ONE == 2
    yes(86);
#else
    no(86);
#endif
    // 87: UNDEFINED_NAME == 0 is true
#if UNDEFINED_NAME == 0
    yes(87);
#else
    no(87);
#endif
    // 88: WIDE > 0xFFFFFFFF is true
#if WIDE > 0xFFFFFFFF
    yes(88);
#else
    no(88);
#endif
    // 89: HALF * 2 + 1 == WIDE is true
#if HALF * 2 + 1 == WIDE
    yes(89);
#else
    no(89);
#endif
    printf("ppif: %d checks, %d wrong\n", checks, fails);
    return fails != 0;
}
