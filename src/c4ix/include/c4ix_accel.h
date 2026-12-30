// c4ix_accel.h -- C4IX's accelerators, from inside: loops its programs
// hand to the host, in C4IX's own JavaScript (src/c4ix/accel.mjs) and in
// c4pc's C (src/c4pc/accel.c, cxcrypt.c), one instruction however much
// they do (libjs/accel.js, docs/accel.md 7).
//
// ANNOUNCED, NEVER PROBED, as a game's (libjs/guest/accel.h): only where
// INFO says the machine has the loader, and only while the machine's switch
// for an operating system's accelerators is on (the option osAccel, the
// page's &osaccel=0, the desktop's Settings). Ask cx_find() before each
// piece of work, not once for good: the switch may turn between two. 0
// means none, and the program runs its own C, as on every other machine
// (native c4m, c4bb, C4DOS) and in every build but c4lc's.
//
//   if ((b = cx_find())) crc = cx_crc32(b, crc, buf, len);
//   else ... the loop ...
//
// cx_os(-1) is the switch as it is: 3 on, 2 off, 0 or 1 where the machine
// has no OS accelerators (bit 1: it has); cx_os(1) and cx_os(0) turn it,
// giving it as it was.
//
// THE CRYPTO PRIMITIVES (2-11; docs/c4ix-ssh.md S5, docs/c4ix-tls.md H2).
// Each is one primitive, not a protocol, so that Dropbear's libtomcrypt and
// curve25519.c, the libc's crypt and libtls's BearSSL call the same numbers. They are constant time on every machine that has them: nothing
// branches on a secret or looks a table up with one. Each gives the same
// bytes as the C it stands in for, which keeps running where they are none.
// A "32-bit value" is a word of the program, as c4lc stores an unsigned int
// (4 bytes, 8 on the 64-bit machine); a 64-bit value is 8 bytes, low first.
// An LP64 program (c4lc -mlp64, whose unsigned int is 4 bytes; plan-lp64 L6)
// finds them as "c4ix-lp64", where a 32-bit value is 4 bytes: cx_find asks
// for it under __c4_lp64__, and a machine that has none gives 0.
// in and out may be the same place, or apart, not otherwise overlapping.
//
//   cx_sha256(b, state, buf, n)   n 64-byte blocks of buf into state, 8
//                                 32-bit values (FIPS 180-4's H0..H7)
//   cx_sha512(b, state, buf, n)   n 128-byte blocks into state, 8 64-bit
//                                 values (SHA-384 too: its own H)
//   cx_chacha20(b, state, in, out, len, ctr64)
//                                 ChaCha20's keystream (RFC 8439, 20
//                                 rounds) xored from in into out, over the
//                                 whole 64-byte blocks of len, from state:
//                                 16 32-bit values, the block counter the
//                                 13th (index 12), and with ctr64 the 13th
//                                 and 14th as one 64-bit counter (the
//                                 original ChaCha, chacha20-poly1305@
//                                 openssh.com). Stops before a block whose
//                                 counter would wrap after it. Writes the
//                                 counter back; gives the blocks done
//   cx_poly1305(b, h, r, in, len, final)
//                                 Poly1305's whole 16-byte blocks of len
//                                 into h by r, each five 32-bit values of
//                                 26-bit limbs (poly1305-donna's 32-bit
//                                 form, libtomcrypt's); final: the padded
//                                 last block, without the 2^128 bit. The
//                                 limbs left are the C's to the bit
//   cx_aes(b, rk, rounds, in, out, n)
//                                 AES encryption (FIPS-197) of n 16-byte
//                                 blocks; rk the 4 * (rounds + 1) round-key
//                                 32-bit values w[i], each with its first
//                                 byte high (libtomcrypt's eK); rounds 10,
//                                 12 or 14, else -1
//   cx_aes_ctr(b, rk, rounds, ctr, in, out, n, pre)
//                                 AES in CTR mode over n whole 16-byte
//                                 blocks, xored from in into out; ctr 16
//                                 bytes, one big-endian number that wraps,
//                                 incremented before each block with pre
//                                 (libtomcrypt's ctr_encrypt, whose counter
//                                 is the last block's), else after it (NIST
//                                 SP 800-38A's, GCM's); written back.
//                                 rk and rounds as cx_aes's
//   cx_x25519(b, out, scalar, point)
//                                 RFC 7748's X25519, 32 bytes each: the
//                                 scalar clamped, the point's top bit
//                                 ignored
//   cx_ed25519_base(b, out, scalar)
//                                 the encoding of [scalar]B, Ed25519's
//                                 base point, the scalar 32 bytes (all 256
//                                 bits): a public key, a signature's R
//   cx_ed25519_check(b, out, s, h, a)
//                                 the encoding of [s]B - [h]A from A's (a,
//                                 32 bytes): a signature (R, s) on M is
//                                 good when it is R, h being SHA-512(R || A
//                                 || M) mod L. -1 where A is no point, as
//                                 TweetNaCl's unpackneg finds it (y >= p,
//                                 or no x), and out is not written
//   cx_ghash(b, y, h, data, len)  GCM's GHASH (SP 800-38D 6.4) over len
//                                 bytes of data, the last block filled out
//                                 with zeros, into y by h, 16 bytes each
//
// THE SIGNATURE CHECKS (12, 13; docs/c4ix-tls.md H2), for PUBLIC VALUES
// ONLY: a public key, a signature, a hash. They are not constant time, and
// nothing secret may be given to them.
//   cx_rsa_pub(b, x, xlen, n, nlen, e, elen)
//                                 x = x^e mod n, big-endian numbers, x in
//                                 place: 1, or 0 where n is even, x >= n or
//                                 x is not as long as n (its first zeros
//                                 passed over), and x is not written. -1
//                                 past 4096 bits, or an e past 64
//   cx_ecdsa_vrfy(b, curve, hash, hlen, q, sig, siglen)
//                                 1 where sig, r then s, half of siglen
//                                 each, is a signature of hash by the key
//                                 q, an uncompressed point (4, x, y); else
//                                 0. The curve by its number in TLS: 23
//                                 P-256, 24 P-384, -1 for any other
//
// Each probes all it reads and writes first, so a page that is not there
// faults before anything is written and the instruction runs again.

#ifndef __C4IX_ACCEL_H
#define __C4IX_ACCEL_H 1

enum { CX_INFO = 0x100000, CX_FIND = 0x1000, CX_OS = 0x1001 };

// the module's operations, by their place in its array
enum {
    CX_CRC32 = 0,       // (crc, buf, len): libarc's arc_crc32
    CX_INFLATE = 1,     // (state): libarc's codes() loop, as far as it safely goes
    CX_SHA256 = 2,      // (state, buf, n)
    CX_SHA512 = 3,      // (state, buf, n)
    CX_CHACHA20 = 4,    // (state, in, out, len, ctr64)
    CX_POLY1305 = 5,    // (h, r, in, len, final)
    CX_AES = 6,         // (rk, rounds, in, out, n)
    CX_X25519 = 7,      // (out, scalar, point)
    CX_ED25519_BASE = 8,    // (out, scalar)
    CX_ED25519_CHECK = 9,   // (out, s, h, a)
    CX_AES_CTR = 10,        // (rk, rounds, ctr, in, out, n, pre)
    CX_GHASH = 11,          // (y, h, data, len)
    CX_RSA_PUB = 12,        // (x, xlen, n, nlen, e, elen): public values only
    CX_ECDSA_VRFY = 13,     // (curve, hash, hlen, q, sig, siglen): public values only
    CX_RELOC = 14           // (blk): the loader's relocation pass, below
};

// CX_RELOC's block (C4IX's loader, loader.c reloc_run; docs/accel.md 7), RB_WORDS words.
// In: the code and its length in words; the data and the last byte offset a
// data word may start at; the patch records (type, place, value: three words
// each) and their count; the bases that a code address (-1, -3: base + value
// * word), a data address (-4) and a code word's data address (-2) add to;
// where to note the indices of symbol patches (type >= 0) and the room there;
// and RB_DONLY (only the data's patches, -3 and -4). Out: RB_BAD, the first
// patch whose place is outside its segment (a code word's for -1, -2 and
// symbols, a data word's below -2), which ends the pass with the ones before
// it done, or -1; RB_NS, the symbol patches seen, whether or not they fitted.
// Exactly the loader's C loop, which runs where the op is not.
enum { RB_CODE, RB_CODELEN, RB_DATA, RB_DLAST, RB_PATCHES, RB_N, RB_UBASE, RB_DBASE, RB_DCODE,
       RB_SIDX, RB_SCAP, RB_BAD, RB_NS, RB_DONLY, RB_WORDS };

// LIBC'S STRING LOOPS (plan-editors-speed, item 5): the "c4str" module
// (src/c4str/accel.mjs, c4pc's accel.c), libc's string.c's strlen, strchr,
// strrchr, strcmp, strncmp, memchr, strncasecmp and strcasecmp, each giving
// what the loop gives. A module of its own, so that a libc newer than its
// machine asks for it by name, gets 0 and runs its loops.
//   b = cs_find(); if (b) n = cs_strlen(b, s);
enum { CS_STRLEN = 0, CS_STRCHR = 1, CS_STRRCHR = 2, CS_STRCMP = 3, CS_STRNCMP = 4, CS_MEMCHR = 5,
       CS_STRNCASECMP = 6, CS_STRCASECMP = 7 };

#ifdef __c4_inttypes__
#define cs_find() ((__c4_info() & CX_INFO) ? __c4_opcode("c4str", CX_FIND) : 0)
#define cs_strlen(b, s) __c4_opcode((s), (b) + CS_STRLEN)
#define cs_strchr(b, s, c) __c4_opcode((s), (c), (b) + CS_STRCHR)
#define cs_strrchr(b, s, c) __c4_opcode((s), (c), (b) + CS_STRRCHR)
#define cs_strcmp(b, x, y) __c4_opcode((x), (y), (b) + CS_STRCMP)
#define cs_strncmp(b, x, y, n) __c4_opcode((x), (y), (n), (b) + CS_STRNCMP)
#define cs_memchr(b, s, c, n) __c4_opcode((s), (c), (n), (b) + CS_MEMCHR)
#define cs_strncasecmp(b, x, y, n) __c4_opcode((x), (y), (n), (b) + CS_STRNCASECMP)
#define cs_strcasecmp(b, x, y) __c4_opcode((x), (y), (b) + CS_STRCASECMP)
#ifdef __c4_lp64__
#define cx_find() ((__c4_info() & CX_INFO) ? __c4_opcode("c4ix-lp64", CX_FIND) : 0)
#else
#define cx_find() ((__c4_info() & CX_INFO) ? __c4_opcode("c4ix", CX_FIND) : 0)
#endif
#define cx_os(v) ((__c4_info() & CX_INFO) ? __c4_opcode((v), CX_OS) : 0)
#define cx_crc32(b, crc, buf, len) __c4_opcode((crc), (buf), (len), (b) + CX_CRC32)
#define cx_inflate(b, st) __c4_opcode((st), (b) + CX_INFLATE)
#define cx_sha256(b, st, buf, n) __c4_opcode((st), (buf), (n), (b) + CX_SHA256)
#define cx_sha512(b, st, buf, n) __c4_opcode((st), (buf), (n), (b) + CX_SHA512)
#define cx_chacha20(b, st, in, out, len, c64) __c4_opcode((st), (in), (out), (len), (c64), (b) + CX_CHACHA20)
#define cx_poly1305(b, h, r, in, len, fin) __c4_opcode((h), (r), (in), (len), (fin), (b) + CX_POLY1305)
#define cx_aes(b, rk, nr, in, out, n) __c4_opcode((rk), (nr), (in), (out), (n), (b) + CX_AES)
#define cx_x25519(b, out, k, u) __c4_opcode((out), (k), (u), (b) + CX_X25519)
#define cx_ed25519_base(b, out, s) __c4_opcode((out), (s), (b) + CX_ED25519_BASE)
#define cx_ed25519_check(b, out, s, h, a) __c4_opcode((out), (s), (h), (a), (b) + CX_ED25519_CHECK)
#define cx_aes_ctr(b, rk, nr, ctr, in, out, n, pre) __c4_opcode((rk), (nr), (ctr), (in), (out), (n), (pre), (b) + CX_AES_CTR)
#define cx_ghash(b, y, h, data, len) __c4_opcode((y), (h), (data), (len), (b) + CX_GHASH)
#define cx_rsa_pub(b, x, xlen, n, nlen, e, elen) __c4_opcode((x), (xlen), (n), (nlen), (e), (elen), (b) + CX_RSA_PUB)
#define cx_ecdsa_vrfy(b, cv, h, hlen, q, sig, slen) __c4_opcode((cv), (h), (hlen), (q), (sig), (slen), (b) + CX_ECDSA_VRFY)
#define cx_reloc(b, blk) __c4_opcode((blk), (b) + CX_RELOC)
#else
#define cs_find() 0
#define cs_strlen(b, s) 0
#define cs_strchr(b, s, c) 0
#define cs_strrchr(b, s, c) 0
#define cs_strcmp(b, x, y) 0
#define cs_strncmp(b, x, y, n) 0
#define cs_memchr(b, s, c, n) 0
#define cs_strncasecmp(b, x, y, n) 0
#define cs_strcasecmp(b, x, y) 0
#define cx_find() 0
#define cx_os(v) 0
#define cx_crc32(b, crc, buf, len) 0
#define cx_inflate(b, st) 0
#define cx_sha256(b, st, buf, n) 0
#define cx_sha512(b, st, buf, n) 0
#define cx_chacha20(b, st, in, out, len, c64) 0
#define cx_poly1305(b, h, r, in, len, fin) 0
#define cx_aes(b, rk, nr, in, out, n) (-1)
#define cx_x25519(b, out, k, u) 0
#define cx_ed25519_base(b, out, s) 0
#define cx_ed25519_check(b, out, s, h, a) (-1)
#define cx_aes_ctr(b, rk, nr, ctr, in, out, n, pre) (-1)
#define cx_ghash(b, y, h, data, len) 0
#define cx_rsa_pub(b, x, xlen, n, nlen, e, elen) (-1)
#define cx_ecdsa_vrfy(b, cv, h, hlen, q, sig, slen) (-1)
#define cx_reloc(b, blk) (-1)
#endif

#endif
