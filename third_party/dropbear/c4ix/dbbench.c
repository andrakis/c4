/* dbbench.c: how long each primitive Dropbear uses on C4IX takes
 * (docs/c4ix-ssh.md, S0's timing table). Counts the machine's cycles
 * (__c4_cycles, c4m's counter: the same on every machine that runs the
 * bytecode) and reports them, with the time they take at 200 MHz. Under
 * gcc it reports the host's own nanoseconds instead, for scale.
 *
 *   dbbench [-k] [-n N]
 *     -k     the post-quantum KEMs too (sntrup761, ML-KEM-768 where built)
 *     -n N   bytes for the bulk tests, in KB (default 16)
 *
 * The cycle counter is a word: at 32 bits it wraps after 2^32 cycles,
 * 21 s at 200 MHz. Past 15 s the machine's own milliseconds count instead
 * (gettimeofday: the date carried on by the machine's clock, which runs at
 * -hz's rate, so 200,000 cycles a millisecond when C4IX is booted with
 * -hz 200, as S0's runs are).
 */
#include "includes.h"
#include "dbutil.h"
#include "algo.h"
#include "curve25519.h"
#include "chachapoly.h"
#include "sntrup761.h"
#if DROPBEAR_MLKEM768
#include "mlkem768.h"
#endif
#include <sys/time.h>

#define MHZ 200

static unsigned int rcount;
void genrandom(unsigned char *buf, unsigned int len) {
	hash_state hs;
	unsigned char d[32], c[4];
	unsigned int n;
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

#if DROPBEAR_SNTRUP761
/* common-algo.c's, which this program does not link: sntrup761.c's
 * constant-time helpers read them (always zero) where there is no asm */
volatile int16_t crypto_int16_optblocker = 0;
volatile int32_t crypto_int32_optblocker = 0;
volatile int64_t crypto_int64_optblocker = 0;
#endif

/* compat.c's, which this program does not link: libcrux's ML-KEM reads
 * its little-endian words through them (glibc has them in endian.h, C4IX's
 * libc not). c4m is little-endian at both word sizes. */
#if DROPBEAR_MLKEM768 && !(defined(HAVE_HTOLE64) || defined(HAVE_DECL_HTOLE64))
uint64_t htole64(uint64_t inp) { return inp; }
uint64_t le64toh(uint64_t inp) { return inp; }
uint32_t htole32(uint32_t inp) { return inp; }
uint32_t le32toh(uint32_t inp) { return inp; }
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
	printf("dbbench: exit: ");
	vprintf(format, ap);
	printf("\n");
	va_end(ap);
	exit(99);
}

static unsigned int c0;
static long ms0;

static long now_ms(void) {
	struct timeval tv;
	gettimeofday(&tv, NULL);
	return (long)tv.tv_sec * 1000 + tv.tv_usec / 1000;
}

#ifdef __c4__
static unsigned int cycles(void) { return __c4_cycles(); }
#else
static unsigned int cycles(void) {
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (unsigned int)(ts.tv_sec * 1000000000u + ts.tv_nsec);
}
#endif

static void start(void) { ms0 = now_ms(); c0 = cycles(); }

/* one op, or bytes of bulk data when bytes > 0 */
static void stop(const char *name, int ops, int bytes) {
	unsigned int c = cycles() - c0;
	long ms = now_ms() - ms0;
#ifdef __c4__
	double cyc = ms > 15000 ? (double)ms * MHZ * 1000.0 : (double)c;
	double per = cyc / ops;
	printf("%-30s %12.0f cycles", name, per);
	if (bytes > 0)
		printf("  %7.1f cycles/byte  %8.1f KB/s at %d MHz", cyc / bytes,
		       (double)bytes / (cyc / (MHZ * 1e6)) / 1024.0, MHZ);
	else
		printf("  %8.3f s at %d MHz", per / (MHZ * 1e6), MHZ);
	printf("  (%ld ms on the machine's clock)\n", ms);
#else
	printf("%-30s %12u ns", name, c / ops);
	if (bytes > 0) printf("  %8.1f KB/s", (double)bytes * 1e9 / (double)c / 1024.0);
	printf("\n");
#endif
	fflush(stdout);
}

int main(int argc, char **argv) {
	static unsigned char buf[64 * 1024 + 64], out[64 * 1024 + 64];
	unsigned char k[32], u[32], q[32], pk[32], sk[32], sig[64], d[64], key[64];
	unsigned long slen, outlen;
	int kems = 0, kb = 16, i, n, aes, sha;
	hash_state hs;
	symmetric_CTR ctr;
	hmac_state hm;
	dropbear_chachapoly_state st;
	const struct dropbear_cipher_mode *m = &dropbear_mode_chachapoly;

	for (i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "-k")) kems = 1;
		else if (!strcmp(argv[i], "-n") && i + 1 < argc) kb = atoi(argv[++i]);
	}
	if (kb < 1 || kb > 64) kb = 16;
	n = kb * 1024;
	aes = register_cipher(&aes_desc);
	sha = register_hash(&sha256_desc);
	register_hash(&sha512_desc);
	for (i = 0; i < n; i++) buf[i] = i * 31 + 7;
	for (i = 0; i < 32; i++) { k[i] = i + 1; u[i] = 0; }
	u[0] = 9;
	for (i = 0; i < 64; i++) key[i] = i * 3;
	printf("dbbench: %d KB of bulk data%s\n", kb, kems ? ", with the KEMs" : "");

	start(); dropbear_curve25519_scalarmult(q, k, u); stop("x25519 scalar multiply", 1, 0);
	start(); dropbear_ed25519_make_key(pk, sk); stop("ed25519 key pair", 1, 0);
	start(); dropbear_ed25519_sign(buf, 100, sig, &slen, sk, pk); stop("ed25519 sign (100 bytes)", 1, 0);
	start(); i = dropbear_ed25519_verify(buf, 100, sig, 64, pk); stop("ed25519 verify (100 bytes)", 1, 0);
	if (i != 0) printf("dbbench: ed25519 verify FAILED\n");

	start(); sha256_init(&hs); sha256_process(&hs, buf, n); sha256_done(&hs, d); stop("sha256", 1, n);
	start(); sha512_init(&hs); sha512_process(&hs, buf, n); sha512_done(&hs, d); stop("sha512", 1, n);
	outlen = 32;
	start(); hmac_init(&hm, sha, key, 32); hmac_process(&hm, buf, n); hmac_done(&hm, d, &outlen); stop("hmac-sha2-256", 1, n);
	start(); ctr_start(aes, key, key + 16, 16, 0, CTR_COUNTER_BIG_ENDIAN, &ctr); ctr_encrypt(buf, out, n, &ctr); stop("aes128-ctr", 1, n);
	start(); ctr_start(aes, key, key + 16, 32, 0, CTR_COUNTER_BIG_ENDIAN, &ctr); ctr_encrypt(buf, out, n, &ctr); stop("aes256-ctr", 1, n);
	m->start(0, NULL, key, 64, 0, &st);
	buf[0] = (n - 4) >> 24; buf[1] = (n - 4) >> 16; buf[2] = (n - 4) >> 8; buf[3] = n - 4;
	start(); m->aead_crypt(3, buf, out, n, 16, &st, LTC_ENCRYPT); stop("chacha20-poly1305 (seal)", 1, n);
	start(); i = m->aead_crypt(3, out, buf, n, 16, &st, LTC_DECRYPT); stop("chacha20-poly1305 (open)", 1, n);
	if (i != CRYPT_OK) printf("dbbench: chacha20-poly1305 open FAILED\n");

	if (kems) {
		static unsigned char kpk[1200], ksk[2400], kc[1200], k1[32], k2[32];
		(void)kpk; (void)ksk; (void)kc; (void)k1; (void)k2;
#if DROPBEAR_SNTRUP761
		start(); crypto_kem_sntrup761_keypair(kpk, ksk); stop("sntrup761 key pair", 1, 0);
		start(); crypto_kem_sntrup761_enc(kc, k1, kpk); stop("sntrup761 enc", 1, 0);
		start(); crypto_kem_sntrup761_dec(k2, kc, ksk); stop("sntrup761 dec", 1, 0);
#endif
#if DROPBEAR_MLKEM768
		start(); crypto_kem_mlkem768_keypair(kpk, ksk); stop("mlkem768 key pair", 1, 0);
		start(); crypto_kem_mlkem768_enc(kc, k1, kpk); stop("mlkem768 enc", 1, 0);
		start(); crypto_kem_mlkem768_dec(k2, kc, ksk); stop("mlkem768 dec", 1, 0);
#endif
	}
	printf("dbbench: done\n");
	return 0;
}
