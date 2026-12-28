// t_pm1.cpp -- X2: pointers to members as MySQL 5.1 has them: set_var.h's
// `ulong SV::*offset`, a table of them built by global constructors and
// read through .* on two objects (thd->variables.*offset and
// global_system_variables.*offset), handler.h's ha_statistic_increment
// (ulong SSV::*offset), and item.h's Item_processor, a pointer to a member
// function, virtual or not, called by Item::walk on a tree of items
extern "C" int printf (const char *, ...);
typedef unsigned long ulong;
typedef unsigned char uchar;

struct system_variables { ulong max_join_size; ulong sort_buff_size; ulong net_buffer_length; };
struct system_status_var { ulong ha_read_key_count; ulong ha_write_count; };
static system_variables global_system_variables = { 100, 200, 300 };

struct THD { int id; system_variables variables; system_status_var status_var; };

class sys_var_thd_ulong
{
public:
	const char *name;
	ulong system_variables::*offset;
	sys_var_thd_ulong (const char *n, ulong system_variables::*o) : name (n), offset (o) {}
	ulong value (THD *thd, int global) { return global ? global_system_variables.*offset : thd->variables.*offset; }
	void set (THD *thd, ulong v) { thd->variables.*offset = v; }
};

static sys_var_thd_ulong sys_max_join_size ("max_join_size", &system_variables::max_join_size);
static sys_var_thd_ulong sys_sort_buffer ("sort_buffer_size", &system_variables::sort_buff_size);
static sys_var_thd_ulong sys_net_buffer ("net_buffer_length", &system_variables::net_buffer_length);
static sys_var_thd_ulong *vars[] = { &sys_max_join_size, &sys_sort_buffer, &sys_net_buffer };

class handler
{
public:
	THD *thd;
	handler (THD *t) : thd (t) {}
	void ha_statistic_increment (ulong system_status_var::*offset) const { (thd->status_var.*offset)++; }
};

class Item;
typedef bool (Item::*Item_processor) (uchar *arg);

class Item
{
public:
	int v;
	Item *left, *right;
	Item (int x) : v (x), left (0), right (0) {}
	virtual ~Item () {}
	virtual bool count_processor (uchar *arg) { (*(int *) arg)++; return false; }
	virtual bool sum_processor (uchar *arg) { *(int *) arg += v; return false; }
	bool stop_at_processor (uchar *arg) { return v == *(int *) arg; }
	bool walk (Item_processor processor, uchar *arg)
	{
		if (left && left->walk (processor, arg))
			return true;
		if (right && right->walk (processor, arg))
			return true;
		return (this->*processor) (arg);
	}
};

class Item_double : public Item
{
public:
	Item_double (int x) : Item (x) {}
	bool sum_processor (uchar *arg) { *(int *) arg += 2 * v; return false; }
};

int main ()
{
	THD thd;
	int i, n = 0, sum = 0, stop = 5;
	thd.variables.max_join_size = 1;
	thd.variables.sort_buff_size = 2;
	thd.variables.net_buffer_length = 3;
	thd.status_var.ha_read_key_count = 0;
	thd.status_var.ha_write_count = 0;
	vars[1]->set (&thd, 22);
	for (i = 0; i < 3; i++)
		printf ("%s %lu %lu\n", vars[i]->name, vars[i]->value (&thd, 0), vars[i]->value (&thd, 1));
	{
		handler h (&thd);
		h.ha_statistic_increment (&system_status_var::ha_write_count);
		h.ha_statistic_increment (&system_status_var::ha_write_count);
		h.ha_statistic_increment (&system_status_var::ha_read_key_count);
		printf ("status %lu %lu\n", thd.status_var.ha_read_key_count, thd.status_var.ha_write_count);
	}
	{
		Item a (1), c (3);
		Item_double b (5);
		Item_processor p = &Item::sum_processor;
		a.left = &b;
		a.right = &c;
		a.walk (&Item::count_processor, (uchar *) &n);
		a.walk (p, (uchar *) &sum);
		printf ("walk %d %d %d\n", n, sum, (int) a.walk (&Item::stop_at_processor, (uchar *) &stop));
	}
	printf ("sizes %d %d\n", (int) sizeof (ulong system_variables::*), (int) sizeof (Item_processor));
	return 0;
}
