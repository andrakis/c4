// t_life2.cpp -- X2b: temporaries of classes with destructors, destroyed at
// the end of their full expression, the last made first: in an expression
// statement (under an if without braces too), in a declaration's
// initializer, and in a return's value, after the value is kept and before
// the function's own objects; MySQL's String (...) and transaction (...).
// (Two in one call are built in the C compiler's order of the arguments,
// which g++ -m32's and c4lc's differ in, so each line has one.)
extern "C" int printf (const char *, ...);

static int log_n;
class String
{
public:
	int id;
	String (int i) : id (i) { printf ("%d String %d\n", ++log_n, id); }
	~String () { printf ("%d ~String %d\n", ++log_n, id); }
	int length () const { return id * 2; }
};

static int len (const String &s) { return s.length (); }
static int both (const String &a, const String &b) { return a.id + b.id; }

static int value (int x)
{
	String local (x);
	return len (String (x + 1)) + local.id;
}

int main ()
{
	int n = len (String (3));
	printf ("%d n %d\n", ++log_n, n);
	len (String (4));
	if (n)
		len (String (5));
	{
		String keep (7);
		int m = both (String (8), keep) + 1;
		printf ("%d m %d\n", ++log_n, m);
	}
	n = value (20);
	printf ("%d value %d\n", ++log_n, n);
	return 0;
}
