// t_mi2.cpp -- X2: a second polymorphic base, in MySQL 5.1's shapes:
// Statement : ilink, Query_arena and THD : Statement, Open_tables_state
// (sql_class.h); Item_splocal : Item_sp_variable, Settable_routine_parameter
// (item.h), whose set_value overrides the second base's: calls through the
// second base's pointer reach the derived class's functions through the
// secondary vtable's thunks, virtual calls of a second base's functions on
// the derived class go through its subobject, and casts both ways adjust
extern "C" int printf (const char *, ...);

static int log_n;
static void say (const char *s, int v) { printf ("%d %s %d\n", ++log_n, s, v); }

class ilink
{
public:
	ilink *next;
	ilink () : next (0) {}
	virtual ~ilink () { say ("~ilink", 0); }
	virtual int link_kind () { return 1; }
};

class Query_arena
{
public:
	int state;
	void *free_list;
	Query_arena () : state (3), free_list (0) {}
	virtual ~Query_arena () { say ("~Query_arena", state); }
	virtual int type () const { return 10; }
	virtual void cleanup_stmt () { say ("arena cleanup", state); }
	int arena_state () { return state; }
};

class Statement : public ilink, public Query_arena
{
public:
	int id;
	Statement (int i) : id (i) {}
	virtual ~Statement () { say ("~Statement", id); }
	int type () const { return 20; }
};

class Open_tables_state { public: int lock; Open_tables_state () : lock (5) {} };

class THD : public Statement, public Open_tables_state
{
public:
	int thread_id;
	THD (int t) : Statement (t * 10), thread_id (t) {}
	~THD () { say ("~THD", thread_id); }
	void cleanup_stmt () { say ("thd cleanup", thread_id); }
	int link_kind () { return 2; }
};

class Settable_routine_parameter
{
public:
	virtual ~Settable_routine_parameter () {}
	virtual bool set_value (int *out, int v) = 0;
	virtual int required () { return 0; }
};

class Item_sp_variable
{
public:
	int m_var_idx;
	Item_sp_variable (int i) : m_var_idx (i) {}
	virtual ~Item_sp_variable () {}
	virtual int val_int () { return m_var_idx; }
};

class Item_splocal : public Item_sp_variable, private Settable_routine_parameter
{
public:
	int last;
	Item_splocal (int i) : Item_sp_variable (i), last (0) {}
	Settable_routine_parameter *get_settable () { return this; }
	bool set_value (int *out, int v) { last = v; *out = v + m_var_idx; return true; }
	int val_int () { return 100 + last; }
};

static int arena_type (Query_arena *a) { return a->type (); }
static void cleanup (Query_arena *a) { a->cleanup_stmt (); }

int main ()
{
	{
		THD thd (7);
		Statement *st = &thd;
		Query_arena *qa = &thd;
		ilink *il = &thd;
		Open_tables_state *ots = &thd;
		THD *back = static_cast<THD *> (qa);
		printf ("types %d %d %d %d\n", qa->type (), st->type (), arena_type (&thd), thd.type ());
		printf ("links %d %d state %d %d lock %d\n", il->link_kind (), thd.link_kind (), thd.arena_state (), qa->arena_state (),
		        ots->lock);
		printf ("back %d %d\n", back == &thd, (THD *) ots == &thd);
		cleanup (qa);
		thd.cleanup_stmt ();
		st->cleanup_stmt ();
	}
	{
		Item_splocal sp (4);
		Settable_routine_parameter *p = sp.get_settable ();
		Item_sp_variable *v = &sp;
		int out = 0, r = p->set_value (&out, 6);
		printf ("set %d %d last %d\n", r, out, sp.last);
		printf ("val %d %d req %d\n", v->val_int (), sp.val_int (), p->required ());
	}
	{
		Statement *s = new Statement (3);
		delete s;
	}
	return 0;
}
