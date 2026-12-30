// t_cxx98a.cpp -- X1: C++98 grammar that MySQL 5.1 uses, typed and lowered:
// the named casts (to references too), a declaration as an if's condition,
// an unnamed namespace, `using Base::name`, a function typedef in a class,
// nested types named through two classes, members hiding names outside, a
// comma expression in ?:'s middle, and Base::f () called by name
extern "C" int printf (const char *, ...);

enum file_type { UNOPEN, FILE_BY_OPEN };	// a type outside, as my_sys.h's

struct Counter {
	int n;
	file_type file_type;	// a member of the type's own name hides it here
	Counter () : n (0), file_type (UNOPEN) {}
	void open () { file_type = FILE_BY_OPEN; n++; }
	int opened () const { return file_type == FILE_BY_OPEN; }
};

namespace {
	int hidden = 7;			// the unit's own, as a static
	int twice (int x) { return 2 * x; }
	struct Local { int v; };
}

struct Base {
	int b;
	Base () : b (1) {}
	int value () { return b * 10; }
	void bump () { b++; }
};

struct Derived : private Base {
	using Base::value;	// MYSQL_BIN_LOG's kind, of a private base
	using Base::bump;
	typedef int Mapper (int);	// Copy_field's Copy_func
	Mapper *map;
	Derived () : map (twice) {}
	int both () { return Base::value () + map (b); }
};

struct Outer {
	struct Mid {
		enum Kind { K_A = 3, K_B = 5 };
		struct Inner { int x; };
	};
	Mid::Kind kind () const { return Mid::K_B; }
};

static Outer::Mid::Inner make_inner (int x) { Outer::Mid::Inner i; i.x = x; return i; }

static int give (int v) { return v; }

static int tested;
static int test (int v) { tested++; return v; }

int main ()
{
	Counter c;
	Derived d;
	Outer o;
	Local l;
	int i = 300, *pi = &i, k = 0;
	const int *cp = pi;
	long addr;
	unsigned char uc;

	c.open ();
	printf ("counter %d %d\n", c.n, c.opened ());

	// named casts
	uc = static_cast<unsigned char> (i);
	*const_cast<int *> (cp) = 301;
	addr = reinterpret_cast<long> (pi);
	static_cast<int &> (i) += 1;
	const_cast<int &> (*cp) += 1;
	printf ("casts %d %d %d\n", (int) uc, i, addr == (long) pi);

	// if (T x = e)
	if (int e = give (5))
		printf ("if-decl %d\n", e);
	if (int z = give (0))
		printf ("not reached %d\n", z);
	else
		printf ("else %d\n", z);

	// the unnamed namespace
	l.v = twice (hidden);
	printf ("anon %d %d\n", hidden, l.v);

	// using Base::name of a private base, a function typedef in the class
	d.bump ();
	printf ("using %d %d\n", d.value (), d.both ());

	// nested types through two classes
	printf ("nested %d %d %d\n", (int) o.kind (), (int) Outer::Mid::K_A, make_inner (9).x);

	// a comma expression in ?:'s middle (SQLite's macros, c4lc_ternreuse.c)
	k = i ? (test (1), test (2)) : test (3);
	printf ("comma %d %d\n", k, tested);
	return 0;
}
