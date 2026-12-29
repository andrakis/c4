// t_x3b.cpp -- X3: member function pointers compared (item_cmpfunc.cc's
// func == &Arg_comparator::compare_string, and against 0) and set to 0
// (sql_class.cc's op= 0); a data member pointer's null; B::m in a class
// with an m of its own (Item_func_set_user_var's Item::name); a long long
// made a bool (set_var.cc); a virtual function returning a function
// pointer (sql_analyse.h's tree_walk_action collect_enum ())
extern "C" int printf (const char *, ...);

class Cmp;
typedef int (Cmp::*cmp_func) ();

class Cmp
{
public:
	int v;
	cmp_func func;
	Cmp (int x) : v (x), func (&Cmp::compare_string) {}
	int compare_string () { return v; }
	int compare_binary () { return -v; }
	virtual int compare_real () { return v * 10; }
	virtual ~Cmp () {}
	void set_binary ()
	{
		if (func == &Cmp::compare_string)
			func = &Cmp::compare_binary;
	}
	int run () { return (this->*func) (); }
};

typedef int (*walk_action) (void *, unsigned int, void *);
static int walk_count (void *, unsigned int n, void *) { return (int) n; }

struct Field_info
{
	virtual walk_action collect () { return 0; }
	virtual ~Field_info () {}
};

struct Field_str : public Field_info
{
	walk_action collect () { return walk_count; }
};

struct Opts { int a; int b; };

struct Named { const char *name; Named () : name ("item") {} };
struct Pair { const char *str; int length; };

struct User_var : public Named
{
	Pair name;
	User_var () { name.str = "var"; name.length = 3; }
	const char *field_name () { return Named::name; }
};

int main ()
{
	Cmp c (7);
	cmp_func none = 0, real = &Cmp::compare_real;
	printf ("%d", c.run ());
	c.set_binary ();
	printf (" %d", c.run ());
	c.set_binary ();
	printf (" %d", c.run ());
	printf (" %d %d %d", none == 0, real != 0, c.func == real);
	c.func = real;
	printf (" %d %d\n", c.func == real, c.run ());
	User_var u;
	printf ("%s %s %d\n", u.field_name (), u.name.str, u.name.length);
	c.func = 0;
	printf ("%d\n", c.func == 0);
	int Opts::*mp = 0, Opts::*mb = &Opts::b;
	Opts o = { 3, 4 };
	printf ("%d %d %d\n", mp == 0, mb != 0, o.*mb);
	unsigned long long options = 1ULL << 40;
	bool on = options & (1ULL << 40), off = options & 1ULL;
	printf ("%d %d\n", on, off);
	Field_str fs;
	Field_info *fi = &fs;
	walk_action w = fi->collect ();
	printf ("%d\n", w (0, 9, 0));
	return 0;
}
