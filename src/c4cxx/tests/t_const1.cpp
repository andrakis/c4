// t_const1.cpp -- X2: overloads on const, as item.h's this_item () and
// this_item () const and sql_string.h's ptr (): the object's constness picks
// one, const objects only const ones, and inside a const member function
// `this` is const
extern "C" int printf (const char *, ...);

class Item
{
public:
	int v;
	Item (int x) : v (x) {}
	virtual ~Item () {}
	virtual Item *this_item () { return this; }
	virtual const Item *this_item () const { return this; }
	const char *which () { return "plain"; }
	const char *which () const { return "const"; }
	const char *ask () const { return which (); }
	const char *ask_plain () { return which (); }
};

class Item_sp : public Item
{
public:
	Item *real;
	Item_sp (Item *r) : Item (0), real (r) {}
	Item *this_item () { return real; }
	const Item *this_item () const { return real; }
};

static const char *via_ref (const Item &i) { return i.which (); }

int main ()
{
	Item a (5);
	const Item &ca = a;
	Item_sp s (&a);
	const Item *cs = &s;
	printf ("%s %s %s %s %s\n", a.which (), ca.which (), a.ask (), a.ask_plain (), via_ref (a));
	printf ("%d %d %d\n", a.this_item ()->v, s.this_item () == &a, cs->this_item () == &a);
	return 0;
}
