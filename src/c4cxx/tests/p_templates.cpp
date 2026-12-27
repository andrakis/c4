// p_templates.cpp -- X1: template declarations and uses in the shapes MySQL
// 5.1's headers have them, which c4cxx parses (and does not instantiate yet):
// test-cxx.sh checks that g++ and c4cxx -parse both take it
typedef unsigned int size_t;	// gcc -m32's, as operator new wants
#define offsetof(t, m) __builtin_offsetof (t, m)

// my_compiler.h
template<typename type> struct my_alignof_helper { char m1; type m2; };
#define MY_ALIGNOF(type) offsetof(my_alignof_helper<type>, m2)
template<size_t alignment> struct my_alignment_imp;
template<> struct __attribute__ ((aligned (4))) my_alignment_imp<4> {};
template<> struct __attribute__ ((aligned (8))) my_alignment_imp<8> {};
template <size_t size, size_t alignment>
struct my_aligned_storage
{
	union { char data[size]; my_alignment_imp<alignment> align; };
};

// sql_list.h
class base_list { public: void *first; base_list () : first (0) {} };
template <class T> class List : public base_list
{
public:
	inline List () : base_list () {}
	inline T *head () { return (T *) first; }
	inline T *pop () { return (T *) first; }
};
template <class T> class List_iterator_fast
{
	List<T> *list;
public:
	List_iterator_fast (List<T> &a) : list (&a) {}
	inline T *operator++ (int) { return list->head (); }
};
template <typename T> inline void list_copy (List<T> &list, int root) { (void) list; (void) root; }

// sql_bitmap.h, mem_root_array.h
template <unsigned default_width> class Bitmap { unsigned char buffer[(default_width + 7) / 8]; };
template <> class Bitmap<64> { unsigned long long map; public: Bitmap () : map (0) {} };
template <typename Element_type, bool has_trivial_destructor> class Mem_root_array { Element_type *m_array; };

// mysql_priv.h, a member template (sql_class.h) and its definition outside
template <class T> T available_buffer (const char *b, const char *e, T n) { return n; }
struct Item { int v; };
struct THD
{
	template <class RowsEventT> int prepare (int a, RowsEventT *hint);
};
template <class RowsEventT> int THD::prepare (int a, RowsEventT *hint) { return a; }

// a class derived from an instantiation, its base built by name (item_cmpfunc.h)
class Item_iter : public List_iterator_fast<Item>
{
public:
	Item_iter (List<Item> &l) : List_iterator_fast<Item> (l) {}
};

typedef Bitmap<64> key_map;
static my_aligned_storage<16, MY_ALIGNOF (long)> buffer;
static List<List<Item> > lists;
static Mem_root_array<Item *, true> items;
static size_t n = sizeof (List<Item>) + (3 > 2);

template class List<Item>;	// an explicit instantiation

int f (List<Item> &l)
{
	List_iterator_fast<Item> it (l);
	Item *i = it++;
	return i ? i->v + available_buffer<int> (0, 0, 3) : (int) n;
}
