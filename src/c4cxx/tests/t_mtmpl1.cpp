// t_mtmpl1.cpp -- X2b: a member function template of a class (not of a
// template), declared in it and defined outside, called by its other member
// functions with its parameter deduced from an argument: MySQL's
// THD::binlog_prepare_pending_rows_event (..., static_cast<Write_rows_log_event *> (0));
// and enumerators of one name in two classes' enums
extern "C" int printf (const char *, ...);

struct Event
{
	int code;
	Event (int c) : code (c) {}
	virtual int size () const { return 1; }
	virtual ~Event () {}
};

struct Write_event : public Event
{
	enum { TYPE_CODE = 23 };
	Write_event () : Event (TYPE_CODE) {}
	int size () const { return 4; }
};

struct Delete_event : public Event
{
	enum { TYPE_CODE = 25 };
	Delete_event () : Event (TYPE_CODE) {}
	int size () const { return 8; }
};

class Session
{
public:
	int made;
	Session () : made (0) {}
	int write_row ();
	int delete_row ();
private:
	template <class EventT> Event *prepare (int need, EventT *hint);
};

template <class EventT> Event *Session::prepare (int need, EventT *hint)
{
	int const type_code = EventT::TYPE_CODE;
	Event *e = new EventT;
	made++;
	printf ("prepare %d %d size %d hint %d\n", need, type_code, e->size (), hint == 0);
	return e;
}

int Session::write_row ()
{
	Event *e = prepare (10, static_cast<Write_event *> (0));
	int r = e->code;
	delete e;
	return r;
}

int Session::delete_row ()
{
	Event *e = prepare (20, static_cast<Delete_event *> (0));
	Event *f = prepare (30, static_cast<Delete_event *> (0));
	int r = e->code + f->code;
	delete e;
	delete f;
	return r;
}

typedef unsigned long thread_id;

int main ()
{
	Session s;
	printf ("id %d\n", (int) thread_id ());	// T () of a scalar, 0 (mysqld.cc's my_thread_id ())
	int w = s.write_row ();
	int d = s.delete_row ();
	printf ("%d %d made %d\n", w, d, s.made);
	return 0;
}
