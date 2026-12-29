// t_tmpl2.cpp -- X3: a class template's nested struct and typedef, which C
// has at file scope, are each instance's own (Inst__name): sql_profile.h's
// Queue<T> and its struct queue_item, for two payload types in one unit
extern "C" int printf (const char *, ...);
extern "C" void *malloc (unsigned int);
extern "C" void free (void *);

template <class T> class Queue
{
private:
	struct queue_item
	{
		T *payload;
		struct queue_item *next;
	};
	struct queue_item *first, *last;
public:
	typedef T value_type;
	unsigned long elements;
	Queue () : first (0), last (0), elements (0) {}
	void push_back (T *payload)
	{
		struct queue_item *n = (struct queue_item *) malloc (sizeof (struct queue_item));
		n->payload = payload;
		n->next = 0;
		if (last)
			last->next = n;
		else
			first = n;
		last = n;
		elements++;
	}
	T *pop ()
	{
		struct queue_item *n = first;
		T *p;
		if (!n)
			return 0;
		first = n->next;
		if (!first)
			last = 0;
		p = n->payload;
		free (n);
		elements--;
		return p;
	}
	value_type *peek () { return first ? first->payload : 0; }
};

struct Measure { int at; };
struct Profile { const char *query; double secs; };

int main ()
{
	Queue<Measure> m;
	Queue<Profile> q;
	Measure a = { 1 }, b = { 2 };
	Profile p = { "select 1", 0.5 };
	m.push_back (&a);
	m.push_back (&b);
	q.push_back (&p);
	printf ("%lu %lu %d %s\n", m.elements, q.elements, m.peek ()->at, q.peek ()->query);
	int x = m.pop ()->at;
	int y = m.pop ()->at;
	printf ("%d %d %s\n", x, y, q.pop ()->query);
	printf ("%lu %d\n", m.elements, m.pop () == 0);
	return 0;
}
