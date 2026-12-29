// c4lc_lp64d.c -- -mlp64's local arrays with initializers (plan-lp64 L7):
// a block-scope int, unsigned, int32_t, float or wchar_t array given a
// brace list or L"...", its elements 4 bytes apart, beside other locals
// that must keep their values. Under -mlp64 c4lc stored each element as
// a word, 8 bytes apart, past the array's end into its neighbours:
// PostgreSQL's index_build (`const int progress_index[] = {...}`) lost its
// save_nestlevel to it, and initdb stopped. Small lists (a store each) and
// long ones (a template copied in), every element and the zero fill. One
// golden (each line a truth): gcc -m64's and -m32's, the Lisp and lc64
// with and without -mlp64, lc32 at 32 bits.
#ifndef __c4_word__
#include <stdio.h>
#include <stddef.h>
#else
typedef int wchar_t;
#endif
typedef int int32_t;
typedef long int64;

static void ints(const char *what, const int *v, int n)
{
	int i;
	printf("%s:", what);
	for (i = 0; i < n; i++) printf(" %d", v[i]);
	printf("\n");
}
static void uints(const char *what, const unsigned *v, int n)
{
	int i;
	printf("%s:", what);
	for (i = 0; i < n; i++) printf(" %u", v[i]);
	printf("\n");
}

// index_build's shape: ints around a block with two const arrays
static void progress(void)
{
	unsigned int save_userid = 10;
	int save_sec_context = 20;
	int save_nestlevel = 2;
	{
		const int progress_index[] = { 1, 7, 9, 10, 14, 15 };
		const int64 progress_vals[] = { 3, 1, 0, 0, 0, 0 };
		int i;
		ints("progress_index", progress_index, 6);
		for (i = 0; i < 6; i++) printf(" %ld", progress_vals[i]);
		printf("\n");
	}
	printf("progress neighbours: %u %d %d\n", save_userid, save_sec_context, save_nestlevel);
}

static void small(void)
{
	int a = 1;
	int e[3] = { 40, 50 };
	int b = 2;
	unsigned u[] = { 4000000000u, 5 };
	int c = 3;
	int32_t t[2] = { -1, 2147483647 };
	int d = 4;
	short s[] = { 100, -200, 300 };
	int f = 5;
	char ch[] = { 'x', 'y', 'z', 0 };
	int g = 6;
	ints("e", e, 3);
	uints("u", u, 2);
	ints("t", t, 2);
	printf("s: %d %d %d ch: %s\n", s[0], s[1], s[2], ch);
	printf("small neighbours: %d %d %d %d %d %d\n", a, b, c, d, f, g);
}

// enough elements for a template (g:LTMPL stores and more), and a long zero fill
static void large(void)
{
	int before = 7;
	int big[12] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12 };
	int mid = 8;
	unsigned fill[20] = { 0xdeadbeefu, 1, 0, 0, 0, 0, 0, 0, 0, 2 };
	int after = 9;
	ints("big", big, 12);
	uints("fill", fill, 20);
	printf("large neighbours: %d %d %d\n", before, mid, after);
}

static void floats(void)
{
	int x = 11;
	float fl[4] = { 1.5f, -2.25f, 1000.125f };
	int y = 12;
	printf("floats: %d %d %d %d\n", (int) (fl[0] * 1000), (int) (fl[1] * 1000), (int) (fl[2] * 1000), (int) (fl[3] * 1000));
	printf("floats neighbours: %d %d\n", x, y);
}

static void wide(void)
{
	int p = 13;
	wchar_t w[] = L"abc";
	int q = 14;
	wchar_t w8[8] = L"xy";
	int r = 15;
	printf("wide: %d %d %d %d\n", (int) w[0], (int) w[1], (int) w[2], (int) w[3]);
	printf("wide8: %d %d %d %d\n", (int) w8[0], (int) w8[1], (int) w8[2], (int) w8[7]);
	printf("wide neighbours: %d %d %d\n", p, q, r);
}

// each entry runs the stores again (not a static's one copy)
static int again(int k)
{
	int lo = k;
	int v[4] = { 1, 2, 3, 4 };
	int hi = -k;
	v[k & 3] = 100;
	return v[0] + v[1] + v[2] + v[3] + lo + hi;
}

int main(void)
{
	progress();
	small();
	large();
	floats();
	wide();
	printf("again: %d %d %d\n", again(0), again(1), again(6));
	return 0;
}
