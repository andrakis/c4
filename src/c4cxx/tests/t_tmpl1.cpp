// t_tmpl1.cpp -- X2: templates in MySQL 5.1's shapes, instantiated: sql_list.h's
// List<T> over a base_list of void *, its iterator, a class derived from an
// instantiation and built through the template's name, sql_bitmap.h's
// Bitmap<N> and its specialization Bitmap<64>, my_compiler.h's
// my_aligned_storage<size, MY_ALIGNOF (T)>, a bool parameter, a default
// argument, a member defined outside its class template, nested
// instantiations, and function templates with deduction (T, T *, const T &,
// List<T> &) and with arguments given
extern "C" int printf (const char *, ...);
typedef unsigned int size_t;
#define offsetof(t, m) __builtin_offsetof (t, m)

template<typename type> struct my_alignof_helper { char m1; type m2; };
#define MY_ALIGNOF(type) offsetof (my_alignof_helper<type>, m2)
template<size_t alignment> struct my_alignment_imp;
template<> struct __attribute__ ((aligned (4))) my_alignment_imp<4> {};
template<> struct __attribute__ ((aligned (8))) my_alignment_imp<8> {};
template <size_t size, size_t alignment>
struct my_aligned_storage
{
	union { char data[size]; my_alignment_imp<alignment> align; };
};

struct list_node { list_node *next; void *info; };
class base_list
{
public:
	list_node *first;
	int elements;
	base_list () : first (0), elements (0) {}
	void push_back (void *info, list_node *n) { n->info = info; n->next = first; first = n; elements++; }
	void *head () { return first ? first->info : 0; }
};

template <class T> class List : public base_list
{
public:
	List () : base_list () {}
	void push (T *a, list_node *n) { base_list::push_back (a, n); }
	T *head () { return (T *) base_list::head (); }
	int count () const { return elements; }
	T *nth (int i);
};

template <class T> T *List<T>::nth (int i)
{
	list_node *n = first;
	while (n && i--)
		n = n->next;
	return n ? (T *) n->info : 0;
}

template <class T> class List_iterator_fast
{
	list_node *cur;
public:
	List_iterator_fast (List<T> &a) : cur (a.first) {}
	T *next () { T *r = cur ? (T *) cur->info : 0; if (cur) cur = cur->next; return r; }
};

struct Item { int v; };

class Item_iter : public List_iterator_fast<Item>
{
public:
	int seen;
	Item_iter (List<Item> &l) : List_iterator_fast<Item> (l), seen (0) {}
	int sum () { int s = 0; Item *i; while ((i = next ())) { s += i->v; seen++; } return s; }
};

template <unsigned default_width> class Bitmap
{
	unsigned char buffer[(default_width + 7) / 8];
public:
	Bitmap () { for (unsigned i = 0; i < sizeof buffer; i++) buffer[i] = 0; }
	void set_bit (unsigned n) { buffer[n / 8] |= 1 << (n & 7); }
	int is_set (unsigned n) const { return (buffer[n / 8] >> (n & 7)) & 1; }
	unsigned width () const { return default_width; }
};
template <> class Bitmap<64>
{
	unsigned long long map;
public:
	Bitmap () : map (0) {}
	void set_bit (unsigned n) { map |= 1ULL << n; }
	int is_set (unsigned n) const { return (int) ((map >> n) & 1); }
	unsigned width () const { return 64; }
};
typedef Bitmap<64> key_map;

template <typename Element_type, bool has_trivial_destructor> class Mem_root_array
{
public:
	Element_type data[4];
	int trivial () const { return has_trivial_destructor; }
};

template <class T, int N = 3> struct Ring { T slots[N]; int size () const { return N; } };

template <class T> T biggest (T a, T b) { return a > b ? a : b; }
template <class T> T *first_of (T *p) { return p; }
template <class T> int twice (const T &x) { return (int) (x + x); }
template <typename T> int length (List<T> &l) { return l.count (); }
template <class T> T available_buffer (const char *b, const char *e, T n) { return (T) (e - b) < n ? (T) (e - b) : n; }

int main ()
{
	List<Item> items;
	List<List<Item> > lists;
	list_node n1, n2, n3, n4;
	Item a = { 4 }, b = { 9 };
	key_map keys;
	Bitmap<10> small;
	Mem_root_array<int, true> mra;
	Ring<char> ring;
	my_aligned_storage<16, MY_ALIGNOF (long long)> buf;
	const char text[] = "abcdefgh";

	items.push (&a, &n1);
	items.push (&b, &n2);
	lists.push (&items, &n3);
	printf ("list %d %d %d %d\n", items.count (), items.head ()->v, items.nth (1)->v, lists.head ()->head ()->v);
	{
		Item_iter it (items);
		int sum = it.sum ();
		printf ("iter %d %d\n", sum, it.seen);
	}
	keys.set_bit (40);
	small.set_bit (9);
	printf ("bitmap %d %d %u\n", keys.is_set (40), keys.is_set (3), keys.width ());
	printf ("small %d %d %u %d\n", small.is_set (9), small.is_set (8), small.width (), (int) sizeof small);
	printf ("storage %d %d\n", (int) sizeof buf, (int) MY_ALIGNOF (long long));
	printf ("mra %d %d ring %d %d\n", mra.trivial (), (int) sizeof mra, ring.size (), (int) sizeof ring);
	printf ("fn %d %d %d\n", biggest (3, 8), biggest<char> ('a', 'c'), first_of (&b)->v);
	printf ("fn %d %d\n", twice (21), length (items));
	printf ("buffer %d %ld\n", available_buffer (text, text + 5, 3), available_buffer<long> (text, text + 2, 7L));
	(void) n4;
	return 0;
}
