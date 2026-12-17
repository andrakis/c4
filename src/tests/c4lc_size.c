// c4lc_size.c -- what sizeof is, and what a call through a function pointer
// gives (c4lc-design 14.25). sizeof was an int, so that at 64 bits
// sizeof x * u, u an unsigned int, was cut to 32 bits; and a call through a
// function pointer gave an int whatever the pointer said it returned, so
// (*f)(x) * u was cut too, an unsigned result divided and compared as a
// signed one, and a pointer stepped by bytes. Two goldens, gcc -m32's and
// -m64's (c4lc-size-32.txt, -64.txt). In c4fc's subset too.
struct s { char c; long m; unsigned u; } gs[3];
struct ops { long (*lf)(long); unsigned (*uf)(unsigned); int *(*pf)(int); int (*nf)(int); };

int garr[6];
long id_l(long x) { return x; }
unsigned id_u(unsigned x) { return x; }
int id_i(int x) { return x; }
unsigned long big(void) { return (unsigned long)-16; }
unsigned ubig(void) { return (unsigned)-16; }
int *elem(int i) { return garr + i; }
struct s *elems(int i) { return gs + i; }
unsigned char ucf(int x) { return x; }
short shf(int x) { return x; }
static int narrow(int x, unsigned u) { return x * u > 100u; }
static int cutret(long x) { return x; }
static long wideparm(long x, unsigned u) { return x * u; }

long (*glf)(long) = id_l;
unsigned (*guf)(unsigned) = id_u;
unsigned (*gub)(void) = ubig;
long (*garrf[2])(long) = { id_l, id_l };
struct ops gops = { id_l, id_u, elem, id_i };
unsigned long gk = sizeof(long) * 3u;

// V in four 16-bit pieces, from the top
void out(char *name, long long v) {
	printf("%s %d %d %d %d\n", name, (int)(v >> 48 & 65535), (int)(v >> 32 & 65535),
		(int)(v >> 16 & 65535), (int)(v & 65535));
}
long apply(long (*f)(long), long x, unsigned u) { return (*f)(x) * u; }
long apply2(long (*f)(long), long x, unsigned u) { return f(x) * u; }

int main() {
	unsigned u, v;
	int i, *ip;
	long l;
	char buf[12];
	struct ops *op;
	long (*lf)(long);
	unsigned long (*ulf)(void);
	unsigned (*uf)(void);
	int *(*pf)(int);
	struct s *(*sf)(int);
	unsigned char (*ucp)(int);
	short (*shp)(int);
	int (*nf)(int);

	// sizeof against an unsigned int: size_t's arithmetic, not cut to 32 bits
	u = 4000000000u; v = 3; i = 5; l = -5;
	out("sz*u", sizeof buf * u); out("u*sz", u * sizeof buf); out("st*u", sizeof(short) * u);
	out("u+sz", u + sizeof buf * 100000000); out("sz-u", sizeof buf - u); out("u-sz", v - sizeof buf);
	out("u/sz", u / sizeof buf); out("u%sz", u % sizeof buf); out("sz/u", sizeof buf / v); out("sz%u", sizeof buf % 5u);
	out("(u-sz)/2", (v - sizeof buf) / 2); out("(u-sz)>>1", (v - sizeof buf) >> 1);
	out("u&~(sz-1)", (u + sizeof(int) - 1) & ~(sizeof(int) - 1));
	out("(i+sz)*u", (i + sizeof buf) * u); out("(sz+i)*u", (sizeof buf + i) * u);
	out("(sz/st)*u", sizeof buf / sizeof(short) * u); out("(sz<<1)*u", (sizeof buf << 1) * u);
	out("-sz", v * -sizeof buf); out("cond", (i ? sizeof buf : 1) * u); out("cond2", (i ? 2 : sizeof buf) * u);
	out("us", (unsigned short)65535 * sizeof buf * 65536u); out("fold", sizeof(short) * 4000000000u);
	out("gk", gk); out("sz+l", sizeof buf + l); out("sz*l", (long)(sizeof buf * l));
	printf("cmp %d %d %d %d\n", v < sizeof buf, u > sizeof buf, v - sizeof buf > 100, sizeof buf <= v);
	printf("cmp2 %d %d %d\n", u * sizeof buf > 4294967295u, v == sizeof buf - 9, sizeof buf - 13 > v);
	// a size known when compiled, however it is written
	printf("cmp3 %d %d %d %d\n", v < sizeof buf - 1, v >= sizeof garr / sizeof garr[0], u > sizeof(short) * 3 - 1, sizeof(short) - 2 < v);
	out("known/", u / (sizeof garr / sizeof garr[0])); out("known%", u % (sizeof buf - 1)); out("known-", (sizeof(short) - 3) / v);
	// and against an int, where nothing is negative
	printf("int %d %d %d\n", i < sizeof buf, (int)(100 / sizeof buf), (int)(sizeof garr / sizeof garr[0]));
	u = 2; u *= sizeof buf; out("*=", u); u -= sizeof buf * 3; out("-=", u);
	l = 7; l *= sizeof buf; out("l*=", l);

	// a long through a pointer, every way of calling one
	u = 2; l = -5; lf = id_l; op = &gops;
	out("lf", lf(l) * u); out("*lf", (*lf)(l) * u); out("glf", glf(l) * u); out("*glf", (*glf)(l) * u);
	out("garrf", garrf[1](l) * u); out("*garrf", (*garrf[i - 5])(l) * u);
	out("op->lf", op->lf(l) * u); out("gops.lf", gops.lf(l) * u); out("*op->lf", (*op->lf)(l) * u);
	out("cast", ((long (*)(long))op->lf)(l) * u);
	out("apply", apply(lf, l, u)); out("apply2", apply2(id_l, l, u));
	out("(f)", (id_l)(l) * u); out("(*f)", (*id_l)(l) * u); out("?f", (i ? lf : glf)(l) * u);
	out("lf+u", lf(l) + u); out("u-lf", u - lf(l));
	printf("lf %d %d\n", lf(l) < u, sizeof(lf(l)) == sizeof(long));
	// an int's stays one
	nf = id_i; out("nf", nf(i - 10) * u); out("op->nf", op->nf(i - 10) * u);
	// an unsigned: its division, its order, its shift
	uf = ubig; ulf = big;
	out("uf/3", uf() / 3); out("gub/3", gub() / 3); out("uf>>1", (*uf)() >> 1); out("uf+20", uf() + 20);
	out("ulf/3", ulf() / 3); out("ulf>>1", ulf() >> 1); out("ulf%7", (*ulf)() % 7);
	out("guf", guf(u - 3) % 10); out("op->uf", op->uf(u - 3) / 2);
	printf("uf %d %d %d %d\n", uf() > 5, ulf() > 5, (*ulf)() < 5, uf() > 0);
	// narrower ones
	ucp = ucf; shp = shf; out("ucp", ucp(300) * u); out("shp", shp(70000) * u); out("shp-", shp(-3) * 1L);
	// a pointer: its elements
	for (i = 0; i < 6; i++) garr[i] = i * 11;
	pf = elem; ip = pf(1) + 2;
	printf("pf %d %d %d %d\n", *ip, *pf(4), pf(2)[1], *((*pf)(1) + 1));
	printf("pf2 %d %d %d\n", (int)(pf(5) - pf(2)), *op->pf(3), *(op->pf(3) - 1));
	printf("(*elem) %d %d\n", *(*elem)(2), (*elem)(2)[2]);
	gs[1].u = 77; gs[2].m = -6; sf = elems;
	printf("sf %d %d %d\n", (int)sf(1)->u, (int)(*sf)(2)->m, (int)(sf(0) + 1)->u);
	*pf(3) = 99; printf("store %d\n", garr[3]);

	// a parameter's type is its own, inlined or not
	l = 4294967297L * 0 + 5; u = 2;
	printf("narrow %d %d %d\n", narrow(-l, u), narrow((long)-5, u), narrow(sizeof buf, u));
	l = -5; out("cutret", cutret(l) * u); out("cutretsz", cutret(sizeof buf) * 4000000000u);
	out("wideparm", wideparm(l, u)); i = -5; out("wideparm2", wideparm(i, u));
	return 0;
}
