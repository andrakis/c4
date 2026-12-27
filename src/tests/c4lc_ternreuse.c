// c4lc_ternreuse.c -- a tested value still in A (c4lc-design 14.33).
//
// BZ leaves A as it was, so after `p ?`, `p &&`, `if (p)`, `while (p)` and
// `for (; p;)` the code that falls through finds p's value there and need
// not load it again, when it reads p before it does anything else. Each of
// f1..f20 below uses globals of its own, so that test-c4lc can count, in
// c4rdump's patch listing, how often each global is referred to
// (src/c4sp/tests/ternreuse.sh): once where the value is taken from A, and
// as often as it is read where it must be read again -- a volatile, a
// call or a store between the test and the use, a test with a side
// effect, a name a block has declared again, a label the code can arrive
// at from elsewhere. What every function returns is gcc's answer
// (c4lc-ternreuse.txt). In c4fc's subset, which must emit the same bytes.

// p first: s6.p is s6's own address, and -O's IMM &s6+k would hide it
struct S { int *p; int x; struct S *next; };
struct B { unsigned lo : 3; unsigned hi : 5; };

int v0 = 40, v1 = 41, v2 = 42, alt = 77;

// taken from A: one reference in fN each (main stores some of them)
int *gp1 = &v0;
struct S s2 = { &v1, 12, 0 };
struct S *sp2 = &s2;
struct S *sp3 = &s2;
int *gp4 = &v2;
int arr5[4] = { 0, 0, 55, 0 };
int i5 = 2;
struct S s6 = { &v0, 13, 0 };
struct B b7 = { 5, 17 };
struct B *bp7 = &b7;
unsigned char uc8 = 200;
int *gp9 = &v1;
int *gp10 = &v2;
int *gp11 = &v0;

// read again: as many references as reads
volatile int vf12 = 3;
int * volatile vp13 = &v1;
volatile int *pv14 = &v2;
int *gp15 = &v0;
int n16 = 0;
int *gp17 = &v1;
int *gp18 = &v2;
struct S *l19;
struct S *l20;

int f1(void) { return gp1 ? *gp1 : -1; }
int f2(void) { return sp2 ? sp2->x : -2; }
int f3(void) { if (sp3 && sp3->x == 12) return 1; return 0; }
int f4(void) { if (gp4) return *gp4; return -4; }
int f5(void) { return arr5[i5] ? arr5[i5] : -5; }
int f6(void) { return s6.p ? *s6.p : -6; }
int f7(void) { return bp7->hi ? bp7->hi : -7; }
int f8(void) { return uc8 ? uc8 : -8; }
// nested: the inner test takes gp9 from A, and its arm *gp9
int f9(void) { return gp9 ? (*gp9 ? *gp9 : -1) : -9; }
// p ? p : q, and a call after the use, not before it
int add1(int x) { return x + 1; }
int f10(void) { return *(gp10 ? gp10 : &alt); }
int f11(void) { return gp11 ? add1(*gp11) : -11; }

// a volatile object, a volatile pointer, a pointer to volatile
int f12(void) { return vf12 ? vf12 : -12; }
int f13(void) { return vp13 ? *vp13 : -13; }
int f14(void) { return pv14 ? *pv14 : -14; }
// a call between: it moves gp15, so *gp15 is v1, not v0
void move15(void) { gp15 = &v1; }
int f15(void) { return gp15 ? (move15(), *gp15) : -15; }
// a test with a side effect, then a store in the arm before the use
int f16(void) { return n16++ ? n16 : n16 + 100; }
int f17(void) { return gp17 ? (gp17 = &alt, *gp17) : -17; }
// the name declared again in the block: the inner gp18 is read
int f18(void) {
	if (gp18) { static int *gp18 = &alt; return *gp18; }
	return -18;
}
// while: a local's walk down a list, taken from A each time round
int f19(void) {
	struct S *p; int n;
	n = 0; p = l19;
	while (p) p = p->next;
	for (p = l19; p; p = p->next) n = n + p->x;
	return n;
}
// a loop head between the test and the use: the jump back arrives with
// A holding (k > 0), not l20, so l20 is read again inside
int f20(void) {
	int n, k;
	n = 0; k = 4;
	if (l20) do {
		if (l20) { n = n + l20->x; l20 = l20->next; } else n = n + 1000;
		k = k - 1;
	} while (k > 0);
	return n;
}

// one at a time: f15, f16, f17 and f20 change what they read, and the
// order a call's arguments are worked out in is not C's to say
void show(char *what, int v) { printf("%s %d\n", what, v); }
void all8(void) {
	show("f1", f1()); show("f2", f2()); show("f3", f3()); show("f4", f4());
	show("f5", f5()); show("f6", f6()); show("f7", f7()); show("f8", f8());
}

int main() {
	struct S c, b, a;
	a.x = 1; a.next = &b; b.x = 2; b.next = &c; c.x = 3; c.next = 0;
	l19 = &a; l20 = &a;
	all8();
	show("f9", f9()); show("f10", f10()); show("f11", f11());
	show("f12", f12()); show("f13", f13()); show("f14", f14()); show("f15", f15());
	show("f16", f16()); show("f16", f16()); show("f17", f17()); show("f18", f18());
	show("f19", f19()); show("f20", f20());
	gp1 = 0; sp2 = 0; sp3 = 0; gp4 = 0; i5 = 0; s6.p = 0; bp7->hi = 0; uc8 = 0;
	all8();
	return 0;
}
