// t_x3a.cpp -- X3: what gcc and c4lc needed of c4cxx's C for MySQL's units:
// a const member initialized in the init list (my_locale_st's
// const bool is_ascii), which C takes no assignment to; a typedef of an
// array of unknown size (sql_builtin.cc's builtin_plugin), which c4lc
// refuses; long long constants in a static table (mysqld.cc's
// my_long_options)
extern "C" int printf (const char *, ...);

struct Locale
{
	unsigned number;
	const char *name;
	const bool is_ascii;
	const int width;
	Locale (unsigned n, const char *nm, bool a, int w) : number (n), name (nm), is_ascii (a), width (w) {}
};

static Locale en (1, "en_US", true, 12);

struct Plugin { const char *name; int version; };
typedef struct Plugin builtin_plugin[];
extern builtin_plugin builtin_csv, builtin_heap;
Plugin builtin_csv[] = { { "CSV", 1 }, { 0, 0 } };
Plugin builtin_heap[] = { { "MEMORY", 2 }, { 0, 0 } };
struct Plugin *builtins[] = { builtin_csv, builtin_heap, 0 };

typedef long long longlong;
typedef unsigned long long ulonglong;
struct Option { const char *name; longlong def; ulonglong max; };
static Option options[] = {
	{ "big", (longlong) 0x7FFFFFFFFFFFFFFFLL, ~(ulonglong) 0 },
	{ "year", (longlong) 3600L * 24L * 365L * 1000L, (ulonglong) 1 << 40 },
	{ "neg", -(longlong) 5000000000LL, 7 },
};

int main ()
{
	Locale ja (2, "ja_JP", false, 30);
	printf ("%u %s %d %d\n", en.number, en.name, en.is_ascii, en.width);
	printf ("%u %s %d %d\n", ja.number, ja.name, ja.is_ascii, ja.width);
	printf ("%s %d %s\n", builtins[0]->name, builtins[1][0].version, builtins[1]->name);
	for (int i = 0; i < 3; i++)
		printf ("%s %d %d %d %d\n", options[i].name, (int) (options[i].def >> 32), (int) options[i].def,
		        (int) (options[i].max >> 32), (int) options[i].max);
	return 0;
}
