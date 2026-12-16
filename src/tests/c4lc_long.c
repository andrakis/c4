// c4lc_long.c -- a long (and a long long) against an unsigned int
// (c4lc-design 14.23). At 64 bits C makes the two a long, where it makes an
// int and an unsigned int unsigned; c4's int is a word too, and until
// 2026-12-17 its long was that int, so -5L * 2u was 4294967286. BearSSL's
// i31 moddiv lost every RSA key to it. Two goldens, gcc -m32's and -m64's
// (c4lc-long-32.txt, -64.txt): a long is 32 bits in the first. In c4fc's
// subset too, for C4FC_GEN_SWEEP.
int id(int x) { return x; }
long lid(long x) { return x; }
unsigned uid(unsigned x) { return x; }
long long llid(long long x) { return x; }
static long half(long x) { return x / 2; }
long gl = -7;
long ga[4] = { -1, -2L, 3, -4 };
static const long CL = -9;
struct s { char c; long m; unsigned u; } gs;

// V in four 16-bit pieces, from the top
void out(char *name, long long v) {
	printf("%s %d %d %d %d\n", name, (int)(v >> 48 & 65535), (int)(v >> 32 & 65535),
		(int)(v >> 16 & 65535), (int)(v & 65535));
}

int main() {
	long l, *lp;
	long long ll, pa;
	unsigned u, r;
	unsigned short us;
	int i, k;
	struct s ls;

	l = -5; ll = -5; u = 2; i = -5; us = 3;
	out("l*u", l * u); out("u*l", u * l); out("ll*u", ll * u); out("i*u", i * u);
	out("l+u", l + u); out("u+l", u + l); out("l-u", l - u); out("u-l", u - l);
	out("i+u", i + u); out("l/u", l / u); out("l%u", l % u); out("i/u", i / u);
	out("l&u", (l - 2) & u); out("l|u", l | u); out("l^u", l ^ u); out("ll|u", ll | u);
	printf("cmp %d %d %d %d %d %d\n", l < u, u > l, l == u, l >= u, ll < u, i < u);
	printf("cmp2 %d %d %d\n", l < 0u, l * u < 0, (long)u - l > 0);
	// an int's value stays an int's: a cast says which
	out("(int)l*u", (int)l * u); out("(long)i*u", (long)i * u); out("(long)u*i", (long)u * i);
	out("i*(u*1L)", i * (u * 1L)); out("-l*u", -l * u); out("~l+u", ~l + u);
	// shifts have their left operand's type
	out("l<<u", l << u); out("(l<<1)+u", (l << 1) + u); out("(l>>1)*u", (l >> 1) * u);
	out("(u<<1)*l", (u << 1) * l);
	// narrow and int operands join a long
	out("(l+us)*u", (l + us) * u); out("(i+l)*u", (i + l) * u); out("(i*i-40L)*u", (i * i - 40L) * u);
	// ?: and the comma
	for (k = 0; k < 2; k++) {
		out("?lu", k ? l : u); out("?ul", k ? u : l); out("?li*u", (k ? l : i) * u);
	}
	out("(u,l)*u", (u, l) * u);
	// assignment and the compound ones, BearSSL's line the last
	l = -5; l += u; out("+=", l); l *= u; out("*=", l); l -= u; out("-=", l);
	u = 7; u += l; out("u+=l", u); u = 2;
	pa = -1234567890123LL; r = 3; pa -= pa * ((r & 1) << 1); out("pa", pa);
	// where a long comes from: calls, globals, members, elements, pointers
	l = -5;
	out("lid", lid(l) * u); out("llid", llid(ll) * u); out("half", half(-10) * u);
	out("uid", lid(l) * uid(u)); out("id", id(i) * u);
	out("gl", gl * u); out("ga", ga[1] * u); out("CL", CL * u);
	gs.m = -6; gs.u = 2; out("gs", gs.m * gs.u); ls.m = -8; ls.u = 2; out("ls", ls.m + ls.u);
	lp = ga; out("*lp", *lp * u); out("lp[3]", lp[3] * u); out("*(lp+1)", *(lp + 1) - u);
	out("l++", l++ * u); out("--l", --l * u);
	// a pointer difference is a long
	lp = ga + 3; out("diff", (ga - lp) * u);
	// literals: an L, and what 32 bits cannot hold
	out("-3L*u", -3L * u); out("-3LL*u", -3LL * u); out("big*u", 1234567890123LL * u);
	out("fold", -3L * 2u); out("fold2", (5L - 8) * 2u); out("foldi", -3 * 2u);
	out("u*u", (u - 3) * 2u); out("u*u*1L", (u - 3) * 1L);
	return 0;
}
