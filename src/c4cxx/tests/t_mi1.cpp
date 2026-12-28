// t_mi1.cpp -- X2: classes in MySQL 5.1's shapes. handler : Sql_alloc, a
// polymorphic class over an empty base with its own operator new and
// delete, built in a MEM_ROOT by new (root) T and deleted through a
// virtual destructor (the deleting destructor); st_lex : Query_tables_list,
// a vtable pointer over a base with data, which is then at an offset; two
// bases with data, converted both ways and from 0; bases built and
// destroyed in order; my_decimal : decimal_t, a C struct named by a typedef,
// built as a copy and assigned by decimal_t::operator=
extern "C" int printf (const char *, ...);
typedef unsigned int size_t;

struct MEM_ROOT { char buf[512]; unsigned used, limit; };
static void *alloc_root (MEM_ROOT *r, size_t n)
{
	void *p;
	n = (n + 7) & ~7u;
	if (r->used + n > r->limit)
		return 0;
	p = r->buf + r->used;
	r->used += n;
	return p;
}
static MEM_ROOT root0;
static int trashed;

class Sql_alloc
{
public:
	static void *operator new (size_t size) throw () { return alloc_root (&root0, size); }
	static void *operator new (size_t size, MEM_ROOT *mem_root) throw () { return alloc_root (mem_root, size); }
	static void operator delete (void *ptr, size_t size) { trashed += (int) size; }
	static void operator delete (void *, MEM_ROOT *) {}
	Sql_alloc () {}
	~Sql_alloc () {}
};

static int log_n;
static void say (const char *s) { printf ("%d %s\n", ++log_n, s); }

class handler : public Sql_alloc
{
public:
	int ref;
	handler (int r) : ref (r) { say ("handler"); }
	virtual ~handler () { say ("~handler"); }
	virtual int table_type () { return 1; }
};

class ha_myisam : public handler
{
public:
	int extra[3];
	ha_myisam () : handler (7) { say ("ha_myisam"); }
	~ha_myisam () { say ("~ha_myisam"); }
	int table_type () { return 2; }
};

class Query_tables_list
{
public:
	int sql_command;
	int *query_tables;
	Query_tables_list () : sql_command (5), query_tables (0) { say ("Query_tables_list"); }
	~Query_tables_list () { say ("~Query_tables_list"); }
	int command () { return sql_command; }
};

struct st_lex : public Query_tables_list
{
	int select_number;
	st_lex () : select_number (3) { say ("st_lex"); }
	virtual ~st_lex () { say ("~st_lex"); }
	virtual int kind () { return 11; }
};

struct ilink { ilink *next; ilink () : next (0) {} };
struct Open_tables_state { int lock; int version; Open_tables_state () : lock (1), version (9) {} };
struct THDish : public ilink, public Open_tables_state
{
	int thread_id;
	THDish (int id) : ilink (), Open_tables_state (), thread_id (id) {}
};

static int version_of (Open_tables_state *s) { return s ? s->version : -1; }
static int lock_of (Open_tables_state &s) { return s.lock; }

typedef struct st_decimal_t { int intg, frac, len; } decimal_t;
struct my_decimal : public decimal_t
{
	int buffer[2];
	my_decimal () { intg = frac = len = 0; buffer[0] = buffer[1] = 0; }
	my_decimal (const my_decimal &rhs) : decimal_t (rhs) { buffer[0] = rhs.buffer[0]; buffer[1] = rhs.buffer[1]; }
	my_decimal &operator= (const my_decimal &rhs)
	{
		if (this == &rhs)
			return *this;
		decimal_t::operator= (rhs);
		buffer[0] = rhs.buffer[0];
		buffer[1] = rhs.buffer[1];
		return *this;
	}
};

int main ()
{
	MEM_ROOT small;
	small.used = 0;
	small.limit = 16;
	root0.used = 0;
	root0.limit = sizeof root0.buf;

	// new (root) T, and 0 from a full root: no object built
	{
		handler *h = new (&root0) ha_myisam;
		ha_myisam *none = new (&small) ha_myisam;
		printf ("type %d ref %d none %d used %u\n", h->table_type (), h->ref, none == 0, root0.used);
		delete h;
		printf ("trashed %d\n", trashed);
	}
	// a vtable pointer over a base with data
	{
		st_lex *lex = new st_lex;
		Query_tables_list *q = lex;
		st_lex *back = static_cast<st_lex *> (q);
		st_lex *back2 = (st_lex *) q;
		Query_tables_list *zero = (st_lex *) 0;
		printf ("lex %d %d %d %d %d %d\n", q->command (), lex->kind (), back == lex, back2 == lex, zero == 0,
		        (int) ((char *) q - (char *) lex));
		delete lex;
	}
	// two bases with data
	{
		THDish t (42);
		THDish *pt = &t, *none = 0;
		Open_tables_state *o = pt;
		printf ("thd %d %d %d %d %d\n", version_of (pt), version_of (none), lock_of (t), t.thread_id,
		        (THDish *) o == pt);
	}
	// a base by a typedef's name, copied, and its operator= by name
	{
		my_decimal a, b;
		a.intg = 4;
		a.buffer[1] = 8;
		my_decimal c (a);
		b = c;
		printf ("decimal %d %d %d\n", c.intg, b.intg, b.buffer[1]);
	}
	printf ("sizes %d %d %d %d\n", (int) sizeof (handler), (int) sizeof (st_lex), (int) sizeof (THDish), (int) sizeof (my_decimal));
	return 0;
}
