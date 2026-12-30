// once.h -- l_once (X6, c4cxx -flinkonce): what every unit that includes it
// makes the same: inline member functions, a key-less vtable, a template's
// instances (class and function), an inline free function and an implicit
// copy constructor. With -flinkonce each is weak, and c4rlink keeps one;
// the program prints the same as with g++, and as with static copies.
extern "C" int printf (const char *, ...);

struct Name
{
	const char *s;
	Name (const char *x) : s (x) {}
	Name (const Name &o) : s (o.s) {}
};

class Shape
{
public:
	Name name;
	int sides;
	Shape (const char *n, int s) : name (n), sides (s) {}
	virtual int area () const { return 0; }
	virtual const char *kind () const { return "shape"; }
	virtual ~Shape () {}
	int twice () const { return 2 * area (); }
};

class Square : public Shape
{
public:
	int w;
	Square (int x) : Shape ("square", 4), w (x) {}
	int area () const { return w * w; }
	const char *kind () const { return "square"; }
};

template <class T> class Box
{
public:
	T v;
	Box (T x) : v (x) {}
	T get () const { return v; }
	T add (T o) const;
};

template <class T> T Box<T>::add (T o) const { return v + o; }

template <class T> T biggest (T a, T b) { return a > b ? a : b; }

inline int squared (int x) { return x * x; }

struct Holder { Name n; int k; };

int from_a (int x);
int from_b (int x);
