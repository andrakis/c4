/* dbkat.c: known answers for the crypto Dropbear keeps on C4IX
 * (docs/c4ix-ssh.md, S0). Built by tools/db-build.sh beside
 * dropbearmulti, from the same units, and by gcc on the build host for
 * the digests that have no published vector.
 *
 *   libtomcrypt's own self-tests (its units built with LTC_TEST):
 *     AES, SHA-256, SHA-512, ChaCha20, Poly1305, CTR mode (ltc_ctr_kat.c), HMAC
 *   HMAC-SHA-256 and -512: RFC 4231 4.2, 4.3 and 4.7
 *   Poly1305: RFC 7539 2.5.2
 *   X25519: RFC 7748 5.2 and 6.1
 *   Ed25519: RFC 8032 7.1, tests 1-3, sign and verify, and the public
 *     key made from the seed
 *   chacha20-poly1305@openssh.com: a sealed packet's bytes, opened again,
 *     and a forged one refused
 *   sntrup761 (and ML-KEM-768 where built): keys, a ciphertext and the
 *     shared secret, from a fixed random stream; decapsulation agrees
 *
 * Prints "kat NAME ok" or "kat NAME FAIL ...", then "dbkat: N of M
 * failed"; the status is the number failed. dbkat -k FILE writes RFC 8032
 * test 1's key in Dropbear's format instead, for dropbearkey -y. */
#include "includes.h"
#include "dbutil.h"
#include "algo.h"
#include "curve25519.h"
#include "chachapoly.h"
#include "sntrup761.h"
#if DROPBEAR_MLKEM768
#include "mlkem768.h"
#endif

int ctr_kat(void);	/* ltc_ctr_kat.c */

static int runs, fails;

static void hex(const unsigned char *b, int n) {
	int i;
	for (i = 0; i < n; i++) printf("%02x", b[i]);
}

static int unhex(const char *s, unsigned char *out) {
	int n = 0, v;
	while (s[0] && s[1]) {
		sscanf(s, "%2x", &v);
		out[n++] = v;
		s += 2;
	}
	return n;
}

static void result(const char *name, int ok) {
	runs++;
	if (ok) printf("kat %s ok\n", name);
	else { fails++; printf("kat %s FAIL\n", name); }
}

static void want(const char *name, const unsigned char *got, const char *wanthex) {
	unsigned char w[256];
	int n = unhex(wanthex, w);
	runs++;
	if (memcmp(got, w, n) == 0) { printf("kat %s ok\n", name); return; }
	fails++;
	printf("kat %s FAIL got ", name); hex(got, n); printf("\n");
}

/* a digest that has no published vector: printed, and compared against
 * gcc's run of this program (dbkat.txt) */
static void digest(const char *name, const unsigned char *b, int n) {
	hash_state hs;
	unsigned char d[32];
	sha256_init(&hs);
	sha256_process(&hs, b, n);
	sha256_done(&hs, d);
	printf("sha256 %s ", name); hex(d, 16); printf("\n");
}

static void ltc(const char *name, int err) {
	runs++;
	if (err == CRYPT_OK) printf("kat ltc %s ok\n", name);
	else { fails++; printf("kat ltc %s FAIL: %s\n", name, error_to_string(err)); }
}

/* The random stream: SHA-256 of a counter, so every machine and gcc
 * draw the same bytes. Stands in for dbrandom.c, which dbkat does not
 * link. */
static unsigned int rcount;
static const unsigned char *fixed;	/* the next draw, when set */
void genrandom(unsigned char *buf, unsigned int len) {
	hash_state hs;
	unsigned char d[32], c[4];
	unsigned int n;
	if (fixed) { memcpy(buf, fixed, len); return; }
	while (len > 0) {
		STORE32H(rcount, c);
		rcount++;
		sha256_init(&hs);
		sha256_process(&hs, c, 4);
		sha256_done(&hs, d);
		n = len < 32 ? len : 32;
		memcpy(buf, d, n);
		buf += n;
		len -= n;
	}
}

/* what the crypto units call from dbutil.c and dbhelpers.c */
#if DROPBEAR_SNTRUP761
/* common-algo.c's, which this program does not link: sntrup761.c's
 * constant-time helpers read them (always zero) where there is no asm */
volatile int16_t crypto_int16_optblocker = 0;
volatile int32_t crypto_int32_optblocker = 0;
volatile int64_t crypto_int64_optblocker = 0;
#endif

/* dbutil.c's, which this program does not link */
int constant_time_memcmp(const void *a, const void *b, size_t n) {
	const char *xa = a, *xb = b;
	uint8_t c = 0;
	size_t i;
	for (i = 0; i < n; i++)
		c |= (xa[i] ^ xb[i]);
	return c;
}

void dropbear_exit(const char *format, ...) {
	va_list ap;
	va_start(ap, format);
	printf("dbkat: exit: ");
	vprintf(format, ap);
	printf("\n");
	va_end(ap);
	exit(99);
}

/* RFC 4231 4.2 and 4.3, through hmac_memory as hmac-sha2-* uses them */
static void hmacs(void) {
	unsigned char key[20], out[64];
	unsigned long n;
	int s256 = find_hash("sha256"), s512 = find_hash("sha512");
	memset(key, 0x0b, 20);
	n = 32;
	hmac_memory(s256, key, 20, (const unsigned char *)"Hi There", 8, out, &n);
	want("hmac-sha256 4231 #1", out, "b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7");
	n = 64;
	hmac_memory(s512, key, 20, (const unsigned char *)"Hi There", 8, out, &n);
	want("hmac-sha512 4231 #1", out, "87aa7cdea5ef619d4ff0b4241a1d6cb02379f4e2ce4ec2787ad0b30545e17cdedaa833b7d6b8a702038b274eaea3f4e4be9d914eeb61f1702e696c203a126854");
	n = 32;
	hmac_memory(s256, (const unsigned char *)"Jefe", 4, (const unsigned char *)"what do ya want for nothing?", 28, out, &n);
	want("hmac-sha256 4231 #2", out, "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843");
	n = 64;
	hmac_memory(s512, (const unsigned char *)"Jefe", 4, (const unsigned char *)"what do ya want for nothing?", 28, out, &n);
	want("hmac-sha512 4231 #2", out, "164b7a7bfcf819e2e395fbe73b56e0a387bd64222e831fd610270cd7ea2505549758bf75c05a994a6d034f65f8f0e6fdcaeab1a34d4a6b4b636e070a38bce737");
	{
		/* 4.7: a key longer than the hash's block, hashed first */
		static unsigned char lk[131];
		const char *d = "Test Using Larger Than Block-Size Key - Hash Key First";
		memset(lk, 0xaa, sizeof(lk));
		n = 32;
		hmac_memory(s256, lk, 131, (const unsigned char *)d, strlen(d), out, &n);
		want("hmac-sha256 4231 #6", out, "60e431591ee0b67f0d8a26aacbf5b77f8e0bc6213728c5140546040f0ee37f54");
		n = 64;
		hmac_memory(s512, lk, 131, (const unsigned char *)d, strlen(d), out, &n);
		want("hmac-sha512 4231 #6", out, "80b24263c7c1a3ebb71493c1dd7be8b49b46d1f41b4aeec1121b013783f8f3526b56d037e05f2598bd0fd2215d6a1e5295e64f73f63f0aec8b915a985d786598");
	}
}

/* RFC 7539 2.5.2, whole and in pieces, as chacha20-poly1305 feeds it */
static void poly(void) {
	unsigned char k[32], out[16];
	const char *m = "Cryptographic Forum Research Group";
	unsigned long n;
	poly1305_state st;
	unhex("85d6be7857556d337f4452fe42d506a80103808afb0db2fd4abff6af4149f51b", k);
	n = 16;
	poly1305_memory(k, 32, (const unsigned char *)m, strlen(m), out, &n);
	want("poly1305 7539 2.5.2", out, "a8061dc1305136c6c22b8baf0c0127a9");
	poly1305_init(&st, k, 32);
	poly1305_process(&st, (const unsigned char *)m, 5);
	poly1305_process(&st, (const unsigned char *)m + 5, strlen(m) - 5);
	n = 16;
	poly1305_done(&st, out, &n);
	want("poly1305 7539 2.5.2 in two pieces", out, "a8061dc1305136c6c22b8baf0c0127a9");
}

static void x25519(void) {
	unsigned char k[32], u[32], out[32], a[32], b[32], ab[32], ba[32];
	/* RFC 7748 5.2 */
	unhex("a546e36bf0527c9d3b16154b82465edd62144c0ac1fc5a18506a2244ba449ac4", k);
	unhex("e6db6867583030db3594c1a424b15f7c726624ec26b3353b10a903a6d0ab1c4c", u);
	dropbear_curve25519_scalarmult(out, k, u);
	want("x25519 5.2 #1", out, "c3da55379de9c6908e94ea4df28d084f32eccf03491c71f754b4075577a28552");
	unhex("4b66e9d4d1b4673c5ad22691957d6af5c11b6421e0ea01d42ca4169e7918ba0d", k);
	unhex("e5210f12786811d3f4b7959d0538ae2c31dbe7106fc03c3efc4cd549c715a493", u);
	dropbear_curve25519_scalarmult(out, k, u);
	want("x25519 5.2 #2", out, "95cbde9476e8907d7aade45cb4b873f88b595a68799fa152e6f8f7647aac7957");
	/* RFC 7748 5.2, one iteration from k = u = 9 */
	memset(k, 0, 32); k[0] = 9;
	memcpy(u, k, 32);
	dropbear_curve25519_scalarmult(out, k, u);
	want("x25519 5.2 iterated once", out, "422c8e7a6227d7bca1350b3e2bb7279f7897b87bb6854b783c60e80311ae3079");
	/* RFC 7748 6.1: Alice and Bob */
	memset(u, 0, 32); u[0] = 9;
	unhex("77076d0a7318a57d3c16c17251b26645df4c2f87ebc0992ab177fba51db92c2a", a);
	unhex("5dab087e624a8a4b79e17f8b83800ee66f3bb1292618b6fd1c2f8b27ff88e0eb", b);
	dropbear_curve25519_scalarmult(out, a, u);
	want("x25519 6.1 Alice's public key", out, "8520f0098930a754748b7ddcb43ef75a0dbf3a0d26381af4eba4a98eaa9b4e6a");
	dropbear_curve25519_scalarmult(ab, a, out);	/* Alice's own, as a check of reuse */
	dropbear_curve25519_scalarmult(out, b, u);
	want("x25519 6.1 Bob's public key", out, "de9edb7d7b7dc1b4d35b61c2ece435373f8343c85b78674dadfc7e146f882b4f");
	dropbear_curve25519_scalarmult(ba, a, out);
	want("x25519 6.1 the shared secret", ba, "4a5d9d5ba4ce2de1728e3bf480350f25e07e21c947d19e3376f09b3c1e161742");
}

struct edcase { const char *name, *seed, *pub, *msg, *sig; };
static const struct edcase edcases[] = {
	{"ed25519 8032 test 1",
	 "9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60",
	 "d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a",
	 "",
	 "e5564300c360ac729086e2cc806e828a84877f1eb8e5d974d873e065224901555fb8821590a33bacc61e39701cf9b46bd25bf5f0595bbe24655141438e7a100b"},
	{"ed25519 8032 test 2",
	 "4ccd089b28ff96da9db6c346ec114e0f5b8a319f35aba624da8cf6ed4fb8a6fb",
	 "3d4017c3e843895a92b70aa74d1b7ebc9c982ccf2ec4968cc0cd55f12af4660c",
	 "72",
	 "92a009a9f0d4cab8720e820b5f642540a2b27b5416503f8fb3762223ebdb69da085ac1e43e15996e458f3613d0f11d8c387b2eaeb4302aeeb00d291612bb0c00"},
	{"ed25519 8032 test 3",
	 "c5aa8df43f9f837bedb7442f31dcb7b166d38535076f094b85ce3a2e0b4458f7",
	 "fc51cd8e6218a1a38da47ed00230f0580816ed13ba3303ac5deb911548908025",
	 "af82",
	 "6291d657deec24024827e69c3abe01a30ce548a284743a445e3680d7db5ac3ac18ff9b538d16f290ae67f760984dc6594a7c15e9716ed28dc027beceea1ec40a"},
};

static void ed25519(void) {
	unsigned char seed[32], pub[32], msg[8], sig[64], s[64], pk[32];
	unsigned long slen;
	char name[64];
	int i, mlen;
	for (i = 0; i < (int)(sizeof(edcases) / sizeof(edcases[0])); i++) {
		const struct edcase *c = &edcases[i];
		unhex(c->seed, seed);
		unhex(c->pub, pub);
		mlen = unhex(c->msg, msg);
		unhex(c->sig, sig);
		/* the public key from the seed: make_key draws its seed from
		 * genrandom, so hand it this one */
		snprintf(name, sizeof(name), "%s public key", c->name);
		{
			unsigned char sk[32];
			fixed = seed;
			dropbear_ed25519_make_key(pk, sk);
			fixed = NULL;
			want(name, pk, c->pub);
		}
		snprintf(name, sizeof(name), "%s sign", c->name);
		slen = 0;
		dropbear_ed25519_sign(msg, mlen, s, &slen, seed, pub);
		want(name, s, c->sig);
		snprintf(name, sizeof(name), "%s verify", c->name);
		result(name, slen == 64 && dropbear_ed25519_verify(msg, mlen, sig, 64, pub) == 0);
		sig[5] ^= 0x10;
		snprintf(name, sizeof(name), "%s refuses a changed signature", c->name);
		result(name, dropbear_ed25519_verify(msg, mlen, sig, 64, pub) != 0);
	}
}

static void chachapoly(void) {
	unsigned char key[64], pkt[4 + 60 + 16], out[4 + 60 + 16], back[4 + 60 + 16];
	dropbear_chachapoly_state st;
	const struct dropbear_cipher_mode *m = &dropbear_mode_chachapoly;
	unsigned int len;
	int i, r;
	for (i = 0; i < 64; i++) key[i] = i * 7 + 1;
	for (i = 0; i < 64; i++) pkt[i] = 'a' + i % 26;
	pkt[0] = 0; pkt[1] = 0; pkt[2] = 0; pkt[3] = 60;
	r = m->start(0, NULL, key, 64, 0, &st);
	result("chacha20-poly1305 start", r == CRYPT_OK);
	r = m->aead_crypt(7, pkt, out, 64, 16, &st, LTC_ENCRYPT);
	result("chacha20-poly1305 seal", r == CRYPT_OK);
	digest("chacha20-poly1305 packet 7", out, 80);
	len = 0;
	r = m->aead_getlength(7, out, &len, 80, &st);
	result("chacha20-poly1305 length", r == CRYPT_OK && len == 60);
	r = m->aead_crypt(7, out, back, 64, 16, &st, LTC_DECRYPT);
	result("chacha20-poly1305 open", r == CRYPT_OK && memcmp(back, pkt, 64) == 0);
	out[20] ^= 1;
	r = m->aead_crypt(7, out, back, 64, 16, &st, LTC_DECRYPT);
	result("chacha20-poly1305 refuses a changed packet", r != CRYPT_OK);
}

static void kems(void) {
	/* the largest of each: ML-KEM-768's secret key is 2400 bytes */
	static unsigned char pk[1200], sk[2400], c[1200], k1[32], k2[32];
	(void)pk; (void)sk; (void)c; (void)k1; (void)k2;
#if DROPBEAR_SNTRUP761
	rcount = 1000;
	result("sntrup761 keypair", crypto_kem_sntrup761_keypair(pk, sk) == 0);
	digest("sntrup761 public key", pk, 1158);
	digest("sntrup761 secret key", sk, 1763);
	result("sntrup761 enc", crypto_kem_sntrup761_enc(c, k1, pk) == 0);
	digest("sntrup761 ciphertext", c, 1039);
	digest("sntrup761 shared secret", k1, 32);
	result("sntrup761 dec", crypto_kem_sntrup761_dec(k2, c, sk) == 0);
	result("sntrup761 the same secret both ends", memcmp(k1, k2, 32) == 0);
#endif
#if DROPBEAR_MLKEM768
	rcount = 2000;
	result("mlkem768 keypair", crypto_kem_mlkem768_keypair(pk, sk) == 0);
	digest("mlkem768 public key", pk, 1184);
	result("mlkem768 enc", crypto_kem_mlkem768_enc(c, k1, pk) == 0);
	digest("mlkem768 ciphertext", c, 1088);
	result("mlkem768 dec", crypto_kem_mlkem768_dec(k2, c, sk) == 0);
	result("mlkem768 the same secret both ends", memcmp(k1, k2, 32) == 0);
#endif
}

/* -k FILE: RFC 8032 7.1 test 1's key in Dropbear's private key format
 * (ed25519.c's buf_put_ed25519_priv_key: the string "ssh-ed25519", then
 * the string seed||public), for dropbearkey -y to read: a published test
 * vector, never a host key */
static int writekey(const char *path) {
	unsigned char k[83], seed[32], pub[32];
	FILE *f;
	unhex(edcases[0].seed, seed);
	unhex(edcases[0].pub, pub);
	STORE32H(11, k);
	memcpy(k + 4, "ssh-ed25519", 11);
	STORE32H(64, k + 15);
	memcpy(k + 19, seed, 32);
	memcpy(k + 51, pub, 32);
	if (!(f = fopen(path, "wb")) || fwrite(k, 1, 83, f) != 83) { printf("dbkat: cannot write %s\n", path); return 1; }
	fclose(f);
	printf("dbkat: RFC 8032's test key 1 written to %s\n", path);
	return 0;
}

int main(int argc, char **argv) {
	if (argc > 2 && !strcmp(argv[1], "-k")) return writekey(argv[2]);
	register_cipher(&aes_desc);
	register_hash(&sha256_desc);
	register_hash(&sha512_desc);
	ltc("aes", rijndael_test());
	ltc("sha256", sha256_test());
	ltc("sha512", sha512_test());
	ltc("chacha20", chacha_test());
	ltc("poly1305", poly1305_test());
	ltc("ctr", ctr_kat());
	ltc("hmac", hmac_test());
	hmacs();
	poly();
	x25519();
	ed25519();
	chachapoly();
	kems();
	printf("dbkat: %d of %d failed\n", fails, runs);
	return fails;
}
