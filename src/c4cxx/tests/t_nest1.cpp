// t_nest1.cpp -- X3: nested types of one name in two classes (MySQL's
// Item::Type and Statement's, Field's and others'), which C has at file
// scope: the first under its own name, as Watcom-era code takes it, the
// others as Class__name; each class's members see its own
extern "C" int printf (const char *, ...);

class Item
{
public:
	enum Type { FIELD_ITEM, FUNC_ITEM, SUM_ITEM };
	struct Pos { int line; };
	Type t;
	Pos at;
	Item (Type x) : t (x) { at.line = 10 + x; }
	Type type () const { return t; }
};

class Statement
{
public:
	enum Type { QUERY = 5, PREPARED, STORED };
	struct Pos { int line; int col; };
	struct Kept { int n; } kept;	// defined with a member, seen by a friend outside
	Type t;
	Pos at;
	Statement (Type x) : t (x) { at.line = 20 + x; at.col = 3; kept.n = 4; }
	friend int kept_of (Statement *s, Kept *k);
	Type type () const { return t; }
	static int size () { return sizeof (Pos); }
};

static int first (enum Item::Type x) { return x; }
int kept_of (Statement *s, Statement::Kept *k) { return k->n + s->at.col; }

int main ()
{
	Item i (Item::SUM_ITEM);
	Statement s (Statement::STORED);
	Item::Type it = i.type ();
	Statement::Type st = s.type ();
	Item::Pos ip = i.at;
	Statement::Pos sp = s.at;
	printf ("%d %d %d %d %d %d\n", it, st, ip.line, sp.line, sp.col, first (Item::FUNC_ITEM));
	printf ("%d %d %d %d\n", (int) sizeof (Item::Pos), (int) sizeof (Statement::Pos), Statement::size (), kept_of (&s, &s.kept));
	return 0;
}
