// p_members.cpp -- X1: MySQL 5.1's forms that c4cxx parses and refuses, for
// now, after parsing: pointers to data members (set_var.h's ulong SV::*) and
// to member functions (item.h's Item_processor) with .* and ->*, placement
// and class-argument new (new (thd->mem_root) Item_int), class operator new
// and delete, explicit destructor calls, and calling a base's operator= by
// name. test-cxx.sh checks that g++ and c4cxx -parse both take it.
typedef unsigned int size_t;	// gcc -m32's, as operator new wants
#define offsetof(t, m) __builtin_offsetof (t, m)

struct MEM_ROOT { char *p; };
void *alloc_root (MEM_ROOT *, size_t);

struct Sql_alloc
{
	static void *operator new (size_t size) throw () { return alloc_root (0, size); }
	static void *operator new (size_t size, MEM_ROOT *root) throw () { return alloc_root (root, size); }
	static void operator delete (void *ptr, size_t size) { (void) ptr; (void) size; }
	static void operator delete (void *, MEM_ROOT *) {}
};

struct SV { unsigned long max_join_size, sort_buff; };
struct sys_var { unsigned long SV::*offset; sys_var (unsigned long SV::*o) : offset (o) {} };
static sys_var v_join (&SV::max_join_size);

class Item : public Sql_alloc
{
public:
	int n;
	virtual ~Item () {}
	virtual bool remove_processor (unsigned char *) { return false; }
};
typedef bool (Item::*Item_processor) (unsigned char *arg);

struct decimal_t { int intg; };
struct my_decimal : public decimal_t
{
	my_decimal &operator= (const my_decimal &rhs) { decimal_t::operator= (rhs); return *this; }
};

struct table_def { ~table_def () {} };
struct holder { table_def def; };

unsigned long get (SV *sv, sys_var *v) { return sv->*(v->offset); }

bool walk (Item *i, Item_processor p, unsigned char *a) { return (i->*p) (a); }

Item *make (MEM_ROOT *root)
{
	Item *i = new (root) Item;
	Item *j = new Item;
	(void) j;
	return i;
}

void done (holder *h, Item *i)
{
	h->def.table_def::~table_def ();
	i->~Item ();
	walk (i, &Item::remove_processor, 0);
}
