// c4lc_fnret.c -- c4lc_size.c's calls through function pointers, where c4fc
// does not follow (c4lc-design 14.25): function typedefs, a pointer to a
// function pointer, a float, a struct and a long long that come back, and
// arguments converted through `F *p`. gcc -m32's and -m64's goldens.
typedef long LF(long);
typedef unsigned UF(void);
typedef double DF(double, int);
typedef int *PF(int);
typedef long (*LFN)(long);
typedef unsigned (*UFN)(void);
typedef long long XF(long long, int);
struct pt { int x; long y; int z; };
typedef struct pt MK(int, long);

int garr[6];
long id_l(long x) { return x; }
unsigned ubig(void) { return (unsigned)-16; }
double half(double x, int k) { return x / k; }
int *elem(int i) { return garr + i; }
struct pt mk(int x, long y) { struct pt p; p.x = x; p.y = y; p.z = x + 1; return p; }
long long wide(long long x, int k) { return x * k; }
int sum(struct pt p) { return p.x + (int)p.y + p.z; }
LFN pick(int i) { return i ? id_l : 0; }
struct vt { LF *lf; UF *uf; DF *df; PF *pf; MK *mk; XF *xf; UFN un; } vt = { id_l, ubig, half, elem, mk, wide, ubig };
LF *glf = id_l;

void out(char *name, long long v) {
	printf("%s %d %d %d %d\n", name, (int)(v >> 48 & 65535), (int)(v >> 32 & 65535),
		(int)(v >> 16 & 65535), (int)(v & 65535));
}
long apply(LF *f, long x, unsigned u) { return f(x) * u; }
unsigned third(UFN f) { return f() / 3; }

int main() {
	unsigned u;
	long l;
	int i;
	LF *lf, **plf;
	LFN fn, *pfn;
	UF *uf;
	UFN un;
	DF *df;
	PF *pf;
	MK *mp;
	XF *xf;
	struct pt p, (*mq)(int, long);
	double d;

	u = 2; l = -5; i = 1;
	for (i = 0; i < 6; i++) garr[i] = i * 11;
	lf = id_l; plf = &lf; fn = id_l; pfn = &fn; uf = ubig; un = ubig; df = half; pf = elem;
	mp = mk; mq = mk; xf = wide;
	out("lf", lf(l) * u); out("*lf", (*lf)(l) * u); out("*plf", (*plf)(l) * u); out("**plf", (**plf)(l) * u);
	out("fn", fn(l) * u); out("*pfn", (*pfn)(l) * u); out("glf", glf(l) * u); out("vt.lf", vt.lf(l) * u);
	out("apply", apply(lf, l, u)); out("pick", pick(1)(l) * u); out("?", (i ? id_l : 0)(l) * u);
	out("uf", uf() / 3); out("un", un() / 3); out("vt.uf", vt.uf() / 3); out("vt.un", (*vt.un)() >> 1); out("third", third(un));
	// a double through a function typedef, the arguments a prototype's
	d = df(7, 2); out("df", (long long)(d * 100)); out("*df", (long long)((*df)(9, 4) * 100));
	out("vt.df", (long long)(vt.df(i, 4) * 100)); out("(*half)", (long long)((*half)(5, 2) * 10));
	// a long long, two words at 32 bits
	out("xf", xf(5000000000LL, 3)); out("xf2", xf(-4, 3)); out("vt.xf", (*vt.xf)(5000000000LL, i));
	out("(*wide)", (*wide)(5000000000LL, 2));
	// pointers
	printf("pf %d %d %d\n", *pf(2), *(pf(1) + 2), vt.pf(3)[1]);
	// a struct
	p = mp(3, 4); printf("mp %d %d %d\n", p.x, (int)p.y, p.z);
	p = (*mq)(5, -6); printf("mq %d %d %d\n", p.x, (int)p.y, p.z);
	p = vt.mk(7, 8); printf("vt.mk %d %d %d\n", p.x, (int)p.y, p.z);
	p = (*mk)(1, 2); printf("*mk %d %d %d\n", p.x, (int)p.y, p.z);
	printf("sum %d %d %d\n", sum(mp(1, 2)), sum((*vt.mk)(3, 4)), vt.mk(9, 1).z);
	// a difference of pointers to the same kind of pointer
	{ LFN t[4]; LFN *a, *b; a = t + 3; b = t; printf("diff %d\n", (int)(a - b)); }
	{ long (*t[4])(long); long (**a)(long); long (**b)(long); a = t + 3; b = t + 1; printf("diff2 %d\n", (int)(a - b)); }
	return 0;
}
