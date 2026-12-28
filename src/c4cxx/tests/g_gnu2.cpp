// g_gnu2.cpp -- X1: gcc's forms that glibc's headers and MySQL's code under
// __i386__ use, for the gcc oracle (no c4lc run): statement expressions,
// __extension__ in an expression, __alignof__, an asm statement, and
// __builtin_offsetof with members and an index after the first
extern "C" int printf (const char *, ...);

struct Stat { int a; struct { int x, y; } in; long com[8]; double d; };

static int calls;
static int f (int v) { calls++; return v; }

int main ()
{
	int v = __extension__ ({ int t = f (4); t * 3; });
	unsigned short cw = 0;
	__asm__ __volatile__ ("" : : : "memory");
	asm volatile ("fnstcw %0" : "=m" (*&cw));
	printf ("stmtexpr %d %d\n", v, calls);
	printf ("alignof %d %d %d\n", (int) __alignof__ (double), (int) __alignof__ (char), (int) __alignof__ (struct Stat));
	printf ("offsetof %d %d %d\n", (int) __builtin_offsetof (struct Stat, in.y), (int) __builtin_offsetof (struct Stat, com[(unsigned) 5]),
	        (int) __builtin_offsetof (struct Stat, d));
	printf ("cw %d\n", cw != 0);
	return 0;
}
