// t_arr1.cpp -- X2: arrays of objects with constructors and destructors, as
// a class's member (item.h's my_decimal dec_buf[3]) and as locals, built in
// order and destroyed last first; members of an anonymous union set by a
// constructor's init list (partition_info's list_array); an implicit copy
// constructor of a class whose member has its own (Create_field (*this))
extern "C" int printf (const char *, ...);

static int log_n;
struct Dec
{
	int id;
	static int made;
	Dec () : id (++made) { printf ("%d Dec %d\n", ++log_n, id); }
	Dec (const Dec &o) : id (o.id + 100) { printf ("%d copy Dec %d\n", ++log_n, id); }
	~Dec () { printf ("%d ~Dec %d\n", ++log_n, id); }
};
int Dec::made;

struct Holder
{
	int tag;
	Dec dec_buf[3];
	union { long long *range_int_array; int *list_array; };
	Holder () : tag (7), list_array (0) { printf ("%d Holder\n", ++log_n); }
	~Holder () { printf ("%d ~Holder\n", ++log_n); }
};

struct Create_field
{
	const char *field_name;
	Dec charset;
	int length;
	Create_field () : field_name ("a"), length (4) {}
	Create_field *clone () const { return new Create_field (*this); }
};

int main ()
{
	{
		Holder h;
		printf ("holder %d %d %d %d\n", h.tag, h.dec_buf[0].id, h.dec_buf[2].id, h.list_array == 0);
	}
	{
		Dec local[2];
		printf ("local %d %d\n", local[0].id, local[1].id);
	}
	{
		Create_field f;
		Create_field *g = f.clone ();
		printf ("clone %s %d %d\n", g->field_name, g->charset.id, g->length);
		delete g;
	}
	return 0;
}
