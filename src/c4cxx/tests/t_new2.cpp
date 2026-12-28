// t_new2.cpp -- X2b: new (arena) K[n] and new K[n] of K's own operator
// new[], when K has a constructor or destructor, as MySQL's
// new (thd->mem_root) Copy_field[n] (Sql_alloc's operator new[]): the
// storage from that operator new[], each element built by the default
// constructor; 4 bytes more (the count) when the class has a destructor or
// its operator delete[] takes the size, as the Itanium ABI says
extern "C" int printf (const char *, ...);

typedef unsigned int size_t;

struct Arena
{
	char buf[512];
	unsigned used;
	Arena () : used (0) {}
	void *take (size_t n)
	{
		void *p = buf + used;
		printf ("take %u\n", n);
		used += (n + 7) & ~7u;
		return p;
	}
};

static Arena arena;

struct Alloc
{
	static void *operator new (size_t n) { return arena.take (n); }
	static void *operator new[] (size_t n) { return arena.take (n); }
	static void *operator new[] (size_t n, Arena *a) { return a->take (n); }
	static void operator delete (void *, size_t) {}
	static void operator delete[] (void *, size_t) {}
};

static int made;
struct Field : public Alloc
{
	int id;
	Field () : id (++made) { printf ("Field %d\n", id); }
};

struct Plain : public Alloc
{
	int a, b;
};

struct Named : public Alloc
{
	int id;
	Named () : id (++made) { printf ("Named %d\n", id); }
	~Named () { printf ("~Named %d\n", id); }
};

static unsigned count (unsigned n)
{
	printf ("count %u\n", n);
	return n;
}

int main ()
{
	Arena local;
	Field *f = new Field[3];
	Field *g = new (&local) Field[count (2)];
	Named *h = new (&local) Named[2];
	Plain *p = new (&local) Plain[3];
	int i;
	printf ("%d %d %d %d %d\n", f[0].id, f[2].id, g[1].id, h[0].id, h[1].id);
	p[2].b = 7;
	printf ("arena %u local %u %d\n", arena.used, local.used, p[2].b);
	for (i = 1; i >= 0; i--)
		h[i].~Named ();
	return 0;
}
