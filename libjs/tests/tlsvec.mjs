// tlsvec.mjs -- signatures for the checks C4IX's accelerators make
// (src/c4ix/include/c4ix_accel.h, CX_RSA_PUB and CX_ECDSA_VRFY): cxcrypt.mjs
// uses them on the page's, and tlskat in C4IX (docs/c4ix-tls.md, H2) reads
// them from a file. Keys and signatures are node's, made afresh each run;
// what must be refused is made from them here, and its answer is known by
// how it was made.
//   node tlsvec.mjs OUT [N]     the file: one case a line, its fields in hex
//     rsa N E X Y|-             X^E mod N is Y; - : refused
//     pkcs HASHLEN N E SIG HASH WANT     a PKCS#1 v1.5 signature of HASH
//     ecdsa CURVE HASH Q SIG WANT        SIG r then s
import crypto from 'node:crypto';
import { writeFileSync } from 'node:fs';
import { pathToFileURL } from 'node:url';

const big = b => BigInt('0x0' + Buffer.from(b).toString('hex'));
const bytes = (x, n) => Buffer.from(x.toString(16).padStart(2 * n, '0'), 'hex');
const b64 = s => Buffer.from(s, 'base64url');
const pow = (b, e, n) => { let r = 1n; for (b %= n; e; e >>= 1n) { if (e & 1n) r = r * b % n; b = b * b % n; } return r; };
const keys = {};
const rsaKey = (bits, e) => keys[`${bits} ${e}`] ||= crypto.generateKeyPairSync('rsa', { modulusLength: bits, publicExponent: e });
const RSA = [[2048, 65537], [3072, 65537], [4096, 65537], [2048, 3], [1024, 65537], [2050, 65537]];

export function rsaCases(N) {
  const out = [];
  for (let i = 0; i < Math.max(RSA.length, N / 4); i++) {
    const [bits, ex] = RSA[i % RSA.length], { publicKey } = rsaKey(bits, ex), j = publicKey.export({ format: 'jwk' });
    const n = b64(j.n), e = b64(j.e), nb = big(n), what = `${bits} e ${ex}`;
    const x = bytes(big(crypto.randomBytes(n.length + 8)) % nb, n.length), y = bytes(pow(big(x), big(e), nb), n.length);
    out.push({ what, n, e, x, y });
    if (i >= RSA.length) continue;
    out.push({ what: `${what}, zeros before n`, n: Buffer.concat([Buffer.alloc(5), n]), e: Buffer.concat([Buffer.alloc(1), e]), x, y });
    out.push({ what: `${what}, x = n - 1`, n, e, x: bytes(nb - 1n, n.length), y: bytes(nb - 1n, n.length) });
    out.push({ what: `${what}, x = 0`, n, e, x: Buffer.alloc(n.length), y: Buffer.alloc(n.length) });
    out.push({ what: `${what}, x = n`, n, e, x: n, y: null });
    out.push({ what: `${what}, x a byte short`, n, e, x: x.subarray(1), y: null });
    out.push({ what: `${what}, n even`, n: bytes(nb - 1n, n.length), e, x: Buffer.alloc(n.length, 1), y: null });
  }
  return out;
}
// signatures as a certificate's: the hash, and the padding round it
export function pkcsCases() {
  const out = [];
  for (const [bits, ex] of RSA.slice(0, 4)) for (const alg of ['sha256', 'sha384', 'sha512']) {
    const { publicKey, privateKey } = rsaKey(bits, ex), j = publicKey.export({ format: 'jwk' });
    const msg = crypto.randomBytes(50), hash = crypto.createHash(alg).update(msg).digest(), sig = crypto.sign(alg, msg, privateKey);
    const c = { n: b64(j.n), e: b64(j.e), hash, sig, want: 1, what: `${bits} ${alg}` };
    out.push(c);
    const bad = Buffer.from(sig); bad[bits >> 4] ^= 4;
    out.push({ ...c, sig: bad, want: 0, what: `${c.what}, the signature changed` });
    const h2 = Buffer.from(hash); h2[7] ^= 1;
    out.push({ ...c, hash: h2, want: 0, what: `${c.what}, another hash` });
  }
  return out;
}
const N256 = 0xffffffff00000000ffffffffffffffffbce6faada7179e84f3b9cac2fc632551n;
const N384 = 0xffffffffffffffffffffffffffffffffffffffffffffffffc7634d81f4372ddf581a0db248b0a77aecec196accc52973n;
const P256 = 2n ** 256n - 2n ** 224n + 2n ** 192n + 2n ** 96n - 1n, P384 = 2n ** 384n - 2n ** 128n - 2n ** 96n + 2n ** 32n - 1n;
export function ecdsaCases(N) {
  const out = [];
  for (let i = 0; i < Math.max(6, N); i++) {
    const [curve, name, cl, ord, p] = i % 2 ? [24, 'P-384', 48, N384, P384] : [23, 'P-256', 32, N256, P256];
    const alg = ['sha256', 'sha384', 'sha512'][i % 3];      // longer than the order, shorter, and as long
    const { publicKey, privateKey } = crypto.generateKeyPairSync('ec', { namedCurve: name });
    const j = publicKey.export({ format: 'jwk' }), msg = crypto.randomBytes(40);
    const q = Buffer.concat([Buffer.from([4]), b64(j.x), b64(j.y)]), hash = crypto.createHash(alg).update(msg).digest();
    const sig = crypto.sign(alg, msg, { key: privateKey, dsaEncoding: 'ieee-p1363' });
    const c = { curve, hash, q, sig, want: 1, what: `${name} ${alg} ${i}` }, r = big(sig.subarray(0, cl)), s = big(sig.subarray(cl));
    const mk = (r, s, n = cl) => Buffer.concat([bytes(r, n), bytes(s, n)]);
    const flip = (b, k, v = 1) => { const o = Buffer.from(b); o[k] ^= v; return o; };
    out.push(c);
    out.push({ ...c, sig: mk(r, ord - s), what: `${c.what}, s negated (as good)` });
    out.push({ ...c, sig: mk(r, s, cl + 1), what: `${c.what}, a zero before r and s` });
    const no = [['r changed', { sig: flip(sig, 9) }], ['s changed', { sig: flip(sig, cl + 9) }], ['another hash', { hash: flip(hash, 3) }],
      ['r zero', { sig: mk(0n, s) }], ['s zero', { sig: mk(r, 0n) }], ['r the order', { sig: mk(ord, s) }], ['s the order', { sig: mk(r, ord) }],
      ['r + the order', { sig: mk(r + ord, s, cl + 1) }], ['s + the order', { sig: mk(r, s + ord, cl + 1) }],
      ['an odd length', { sig: Buffer.concat([sig, Buffer.alloc(1)]) }],
      ['a key off the curve', { q: flip(q, 2 * cl) }], ['a key not uncompressed', { q: flip(q, 0, 2) }], ['a key of zeros', { q: Buffer.concat([Buffer.from([4]), Buffer.alloc(2 * cl)]) }],
      ['a key with x past p', { q: Buffer.concat([Buffer.from([4]), bytes(p, cl), b64(j.y)]) }]];
    for (const [what, d] of no) out.push({ ...c, ...d, want: 0, what: `${c.what}, ${what}` });
  }
  // the sum's odd cases: the key G or -G, so that G + Q doubles or is
  // infinity; and u1 G = -u2 Q, whose sum is infinity: never a signature
  const G = { 23: ['6b17d1f2e12c4247f8bce6e563a440f277037d812deb33a0f4a13945d898c296', '4fe342e2fe1a7f9b8ee7eb4a7c0f9e162bce33576b315ececbb6406837bf51f5'],
    24: ['aa87ca22be8b05378eb1c71ef320ad746e1d3b628ba79b9859f741e082542a385502f25dbf55296c3a545e3872760ab7', '3617de4a96262c6f5d9e98bf9292dc29f8f41dbd289a147ce9da3113b5f0b8c00a60b1ce1d7e819d7a431d7c90ea0e5f'] };
  for (const [curve, cl, n, p] of [[23, 32, N256, P256], [24, 48, N384, P384]]) {
    const gx = BigInt('0x' + G[curve][0]), gy = BigInt('0x' + G[curve][1]), inv = x => pow(x, n - 2n, n);
    for (const [d, y] of [[1n, gy], [n - 1n, p - gy]]) {
      const q = Buffer.concat([Buffer.from([4]), bytes(gx, cl), bytes(y, cl)]);
      const e = 5n + (big(crypto.randomBytes(cl)) >> 3n), hash = bytes(e, cl), r = gx % n;     // k = 1: R is G
      const s = (e + r * d) % n, what = `curve ${curve}, the key ${d === 1n ? '' : '-'}G`;
      out.push({ curve, hash, q, sig: Buffer.concat([bytes(r, cl), bytes(s, cl)]), want: 1, what });
      // e = -r d: u1 + u2 d = 0
      const e0 = (n - r * d % n) % n;
      out.push({ curve, hash: bytes(e0, cl), q, sig: Buffer.concat([bytes(r, cl), bytes(inv(7n), cl)]), want: 0, what: `${what}, the sum infinity` });
      // u1 = u2 with the key G: the first step adds G + Q
      const s2 = (r + r * d) % n;
      if (s2) out.push({ curve, hash: bytes(r, cl), q, sig: Buffer.concat([bytes(r, cl), bytes(s2, cl)]), want: 1, what: `${what}, u1 = u2` });
    }
  }
  return out;
}

if (import.meta.url === pathToFileURL(process.argv[1]).href) {
  const N = +(process.argv[3] || 6), h = b => Buffer.from(b).toString('hex'), o = [];
  for (const c of rsaCases(N)) o.push(`rsa ${h(c.n)} ${h(c.e)} ${h(c.x)} ${c.y ? h(c.y) : '-'}`);
  for (const c of pkcsCases()) o.push(`pkcs ${c.hash.length} ${h(c.n)} ${h(c.e)} ${h(c.sig)} ${h(c.hash)} ${c.want}`);
  for (const c of ecdsaCases(N)) o.push(`ecdsa ${c.curve} ${h(c.hash)} ${h(c.q)} ${h(c.sig)} ${c.want}`);
  writeFileSync(process.argv[2], o.join('\n') + '\n');
  console.log(`tlsvec: ${o.length} cases`);
}
