// sema.c -- types for every declaration and expression (M2)
//
// C's rules on c4's 32-bit target, which are gcc -m32's: the integer
// promotions and usual arithmetic conversions, pointer arithmetic, member
// lookup through anonymous members, constants typed by their value and
// suffix, string literals as char arrays. Integer constant expressions are
// folded (array sizes, bit-field widths, enum values, case labels). Structs
// are laid out as #pragma pack and __attribute__((packed)) say.
#include "types.h"

typedef struct Sym Sym;
typedef struct Method Method;
typedef struct Class Class;
struct Sym {
	Sym *next; Token *name; int kind; Ty *ty; long long val; int has_val;
	// C++
	int is_tagname;		// S_TYPEDEF: a class or enum's tag, as a type name
	Method *m;		// S_METHOD
	Token *cname;		// S_SVAR: the global's name in C (X__name); S_FUNC: mangled
	int c_link;		// S_FUNC: extern "C" (its name is its own)
	// S_VAR: a function's own variable or parameter (not static) whose
	// address is not taken, which gcc keeps in a register (-fargs-rtl)
	int reg;
	struct TmplInfo *ti;	// S_TMPL (X2): the template
	int expand;		// S_TYPEDEF (X3): of an array of unknown size
};
enum { S_VAR, S_FUNC, S_TYPEDEF, S_ENUMC,
	// C++: a class's members, in its scope
	S_FIELD, S_METHOD, S_SVAR,
	// X1: a function template's name (instantiated later)
	S_TMPL };

typedef struct Tag Tag;
struct Tag { Tag *next; Token *name; Ty *ty; };

typedef struct Scope Scope;
struct Scope { Scope *up; Sym *syms; Tag *tags; int is_class; };

static Scope *sc, *file_scope;
static int pack_cur, pack_stack[64], pack_sp;

// ---- C++: classes (M3) ----
//
// A class is a C struct of its data members. Its member functions become
// functions named Class__name with `this` first; a constructor is
// Class__C (returning this) and a destructor Class__D. Member functions
// defined in the class body are static in each unit that sees the class.

struct Method {
	Method *next;
	Token *name;
	Decl *decl;		// as declared in the class
	int is_static, is_ctor, is_dtor;
	int inline_body;	// defined in the class body
	struct Class *owner;
	Token *cname;		// its name in C
	Ty *fty;		// its type in C: `this` first unless static
	// M5
	int is_virtual, pure;
	struct Slot *slot;	// its vtable slot, when virtual
	int is_const;		// X2: f () const, an overload of its own
	int implicit;		// X2b: made by c4cxx (an implicit constructor)
	int deleted;		// and not usable: a member or base has no default one
};

// X2: a polymorphic base's subobject at OFF in a class, not on its primary
// chain, so with a vtable pointer of its own (THD's Query_arena): B's vtable
// type, made for the class (C__vtbl_N), the members from the class to it
typedef struct Site Site;
struct Site {
	Site *next;
	struct Class *b;
	int off;
	Field *path[16];
	int npath;
	Token *vtbl;
};

// a vtable slot (plan section 3.2): a field of struct X__vt, typed as the
// class that introduced it declared it (`this` of that class)
typedef struct Slot Slot;
struct Slot {
	Slot *next;
	Token *name;		// Paint__iic, or _dtor
	Method *m;		// the class's final overrider
	Ty *fty;		// the introducer's type
	int index, is_dtor;
	int is_ddel;		// X2: the deleting destructor's (_ddel)
};

struct Class {
	Token *name;
	Ty *rec;
	Scope *scope;		// S_FIELD, S_METHOD, S_SVAR; up is where the class is
	Method *methods;
	Method *ctor, *dtor;	// the user's, or made when members need them
	int needs_ctor, needs_dtor;
	int anon;		// anonymous members named so far (_u0, _u1, ...)
	// M5
	Class *base;		// the base whose member _b is first (offset 0), or 0
	// X2: every base in order, and its member in C (_b, _bN), 0 for an
	// empty base, which takes no room; the polymorphic base whose vtable
	// pointer is the class's; no data and no vtable
	Class *bases[8];
	Field *bfield[8];
	int nbases;
	Class *primary;
	int empty;
	struct Method *icopy;	// its implicit copy constructor, made in this unit
	int local;		// X6: defined in a function (its code static in the unit)
	struct Site *sites;	// X2: its other vtable pointers' places (secondary
				// polymorphic bases), and their vtables
	int poly;		// has a vtable (its _vp is its own, or in _b)
	Class *root;		// the polymorphic class whose first member is _vp
	Slot *slots;		// the vtable's, the base's first
	Ty *vt;			// struct X__vt
	Method *key;		// the key function, whose unit defines X__vtbl; or 0
	Slot *ddel;		// X2: its deleting destructor's slot, or 0
	// X2: an instantiation of a class template: its template, its arguments,
	// and the template's name (which a constructor's init list may use)
	struct TmplInfo *ti;
	struct Inst *inst;
	Token *tname;
};

// ---- C++: templates (X2, plan section 8) ----
//
// A template is kept as its tokens (parse.c). Each instantiation copies them,
// the template's name made the instance's (X_I<args>_E), a type parameter a
// typedef of its argument written in the C (X_I<args>_E__T), a value
// parameter its number, and parses and types the copy at file scope, printed
// before the declaration that needed it.

typedef struct Inst Inst;
struct Inst {
	Inst *next;
	char *key;		// the arguments, mangled
	Token *cname;		// its name in C
	Ty *rec;		// a class's
	Sym *fn;		// a function's
	struct Method *m;	// a member template's (X2b)
	int nargs;
	Ty *args[16];		// a type argument, or 0 for a value
	long long vals[16];
};

typedef struct TmplInfo TmplInfo;
struct TmplInfo {
	Template *tm;		// the template (its definition, once there is one)
	int is_func;
	Template *specs[64];	// explicit specializations
	int nspecs;
	Template *members[256];	// members defined outside the class, X<T>::f
	int nmembers;
	Inst *insts;
	Node *pattern;		// a function template's declaration, its
				// parameters as types (for deduction)
	// X2b: a member function template of a class (not of a template): the
	// class, and the template declared in it
	struct Class *owner;
	Template *decl;
};

// an object to destroy when its scope ends: a local, or a member (in a
// destructor)
typedef struct Obj Obj;
struct Obj { Obj *next; Class *cls; Token *var; Field *member; int self; int index; };	// self: an empty base, at this; index: element INDEX-1 of an array (X2)

// a scope that destructors run at the end of
typedef struct CScope CScope;
struct CScope { CScope *up; int kind; Obj *objs; Node *blk; };	// blk: its statement (X2b)
enum { CS_BLOCK, CS_LOOP, CS_SWITCH, CS_FUNC };

static CScope *cs;
static Ty *fn_target;	// X2b: the type an expression is assigned to, for an overloaded function's name
// X2b: the temporaries with destructors of the full expression being typed
// (destroyed after it, the last made first), whether a statement that can
// destroy them is being typed, and how deep in a branch of ?:, && or ||
static Obj *full_temps;
static int temps_ok, cond_branch;
static Class *enum_owner;
static Scope *enum_where;	// X3: where enum_owner is (its enumerators are there too)	// X2: the class whose body's enums are being typed
static Class *cur_class;	// in a member function of
static Method *cur_method;
static Ty *cur_ret;		// the function's return type
static Node *cur_top;		// the top-level node being typed (pre and post go on it)
static int in_function;
static Node *init_stmts, **init_tail = &init_stmts;	// global objects to construct
static Node *fini_stmts;	// and to destroy (last first)
static Scope *fn_scope;		// the function's outermost scope (temporaries go there)
static Node *fn_temps;		// and their declarations
static int n_temps;
static Type sema_base = { TY_BASE };

static void push_scope (void)
{
	Scope *s = xalloc (sizeof *s);
	s->up = sc;
	sc = s;
}

static void pop_scope (void)
{
	sc = sc->up;
}

static int same_tok (Token *a, Token *b)
{
	return a->len == b->len && !memcmp (a->loc, b->loc, a->len);
}

static Sym *find_sym (Token *name)
{
	Scope *s;
	Sym *y;
	for (s = sc; s; s = s->up)
		for (y = s->syms; y; y = y->next)
			if (same_tok (y->name, name))
				return y;
	return 0;
}

static Sym *add_sym (Scope *s, Token *name, int kind, Ty *ty)
{
	Sym *y = xalloc (sizeof *y);
	y->name = name;
	y->kind = kind;
	y->ty = ty;
	y->next = s->syms;
	s->syms = y;
	return y;
}

static Tag *find_tag (Token *name, int here_only)
{
	Scope *s;
	Tag *t;
	for (s = sc; s; s = here_only ? 0 : s->up) {
		for (t = s->tags; t; t = t->next)
			if (same_tok (t->name, name))
				return t;
		if (here_only)
			break;
	}
	return 0;
}

static void add_tag (Token *name, Ty *ty)
{
	Tag *t = xalloc (sizeof *t);
	t->name = name;
	t->ty = ty;
	t->next = sc->tags;
	sc->tags = t;
	if (opt_cplusplus) {
		// C++: the tag is a type name too
		Sym *y = add_sym (sc, name, S_TYPEDEF, ty);
		y->is_tagname = 1;
	}
}

static Sym *find_in (Scope *s, Token *name)
{
	Sym *y;
	for (y = s->syms; y; y = y->next)
		if (same_tok (y->name, name))
			return y;
	return 0;
}

// the class a name (X in X::f) names
static Class *class_named (Token *name)
{
	Sym *y = find_sym (name);
	if (!y || y->kind != S_TYPEDEF || (y->ty->kind != T_STRUCT && y->ty->kind != T_UNION) || !y->ty->def->cls)
		error_at (name, "'%.*s' is not a class", name->len, name->loc);
	return y->ty->def->cls;
}

static Class *class_of (Ty *t)
{
	return t && (t->kind == T_STRUCT || t->kind == T_UNION) && t->def ? t->def->cls : 0;
}

// is D the class B, or derived from it?
static int derives (Class *d, Class *b)
{
	int i;
	if (!d)
		return 0;
	if (d == b)
		return 1;
	for (i = 0; i < d->nbases; i++)
		if (derives (d->bases[i], b))
			return 1;
	return 0;
}

// is D derived from B (and not B)?
static int strictly_derives (Class *d, Class *b)
{
	return d && b && d != b && derives (d, b);
}

// ---- #pragma pack ----

static void pragma (Token *t)
{
	// the line as "#pragma pack ( push , 1 )" (pp.c's make_pragma)
	char *s = xstrndup (t->loc, t->len), *p = strstr (s, "pack");
	int n;
	if (!p || strncmp (s, "#pragma pack", 12))
		return;
	p = strchr (p, '(');
	if (!p)
		return;
	p++;
	while (*p == ' ')
		p++;
	if (!strncmp (p, "push", 4)) {
		if (pack_sp < 64)
			pack_stack[pack_sp++] = pack_cur;
		p += 4;
		while (*p == ' ' || *p == ',')
			p++;
		if (isdigit ((unsigned char)*p))
			pack_cur = atoi (p);
	} else if (!strncmp (p, "pop", 3)) {
		if (pack_sp > 0)
			pack_cur = pack_stack[--pack_sp];
	} else if (isdigit ((unsigned char)*p)) {
		n = atoi (p);
		pack_cur = n;
	} else
		pack_cur = 0;
}

// ---- constant evaluation ----

static void expr (Node *n);
static void member (Node *n);
static void stmt (Node *n);
static Ty *instantiate_class (Sym *y, TArg *targs, Token *at);
static Sym *instantiate_function (Sym *y, TArg *targs, Node *args, Token *at);
static struct Method *instantiate_method (Sym *y, TArg *targs, Node *args, Token *at);
static void pmf_call (Node *n);
static Ty *spec_type (Spec *sp);
static Ty *decl_type (Spec *sp, Type *t);
static void initializer (Init *in, Ty *ty);

static long long truncate (long long v, Ty *t)
{
	if (!is_integer (t) || t->size >= 8)
		return v;
	if (t->kind == T_BOOL)
		return v != 0;
	if (is_unsigned (t))
		return t->size == 1 ? (unsigned char)v : t->size == 2 ? (unsigned short)v : (unsigned int)v;
	return t->size == 1 ? (signed char)v : t->size == 2 ? (short)v : (int)v;
}

// a constant's value, after expr() has typed it
static long long fold (Node *n, int *ok)
{
	*ok = 1;
	if (n->is_const)
		return n->val;
	*ok = 0;
	return 0;
}

static long long const_value (Node *n)
{
	int ok;
	long long v;
	expr (n);
	v = fold (n, &ok);
	if (!ok)
		error_at (n->tok, "not an integer constant expression");
	return v;
}

// ---- literals ----

static int str_chars (Token *t)
{
	char *p = t->loc, *e = t->loc + t->len - 1;	// the closing quote
	int n = 0;
	while (*p != '"')
		p++;
	for (p++; p < e; n++) {
		if (*p != '\\') {
			p++;
			continue;
		}
		p++;
		if (*p == 'x') {
			p++;
			while (isxdigit ((unsigned char)*p))
				p++;
		} else if (*p >= '0' && *p <= '7') {
			int k = 0;
			while (k < 3 && *p >= '0' && *p <= '7')
				p++, k++;
		} else
			p++;
	}
	return n;
}

static long long char_value (Token *t)
{
	char *p = t->loc, *end;
	long long v = 0;
	if (*p == 'L' || *p == 'u' || *p == 'U')
		p++;
	p++;
	while (*p != '\'') {
		int c;
		if (*p == '\\') {
			p++;
			switch (*p) {
			case 'n': c = '\n'; p++; break;
			case 't': c = '\t'; p++; break;
			case 'r': c = '\r'; p++; break;
			case 'a': c = 7; p++; break;
			case 'b': c = 8; p++; break;
			case 'f': c = 12; p++; break;
			case 'v': c = 11; p++; break;
			case 'x': c = (int)strtol (p + 1, &end, 16); p = end; break;
			default:
				if (*p >= '0' && *p <= '7') {
					int k = 0;
					c = 0;
					while (k < 3 && *p >= '0' && *p <= '7')
						c = c * 8 + (*p++ - '0'), k++;
				} else
					c = *p++;
			}
		} else
			c = (unsigned char)*p++;
		// gcc: a multi-character constant is the characters in order, as an
		// int; one character is a char's value (signed)
		v = (v << 8) | (c & 255);
	}
	if (t->len - 2 <= 2 || v < 256)
		return (signed char)v;
	return (int)v;
}

static void number (Node *n)
{
	Token *t = n->tok;
	char *s = xstrndup (t->loc, t->len), *end;
	int is_hex = s[0] == '0' && (s[1] == 'x' || s[1] == 'X');
	unsigned long long v;
	int u = 0, l = 0;
	if (strpbrk (s, ".") || (!is_hex && strpbrk (s, "eE")) || (is_hex && strpbrk (s, "pP"))) {
		char last = s[t->len - 1];
		n->ty = (last == 'f' || last == 'F') ? ty_float : (last == 'l' || last == 'L') ? ty_ldouble : ty_double;
		return;
	}
	if (is_hex)
		v = strtoull (s + 2, &end, 16);
	else if (s[0] == '0' && (s[1] == 'b' || s[1] == 'B'))
		v = strtoull (s + 2, &end, 2);
	else if (s[0] == '0')
		v = strtoull (s, &end, 8);
	else
		v = strtoull (s, &end, 10);
	for (; *end; end++) {
		if (*end == 'u' || *end == 'U') u = 1;
		else if (*end == 'l' || *end == 'L') l++;
	}
	// the first type that holds it (C99 6.4.4.1); long is 32 bits here
	if (l >= 2) {
		n->ty = (u || (v >> 63)) ? ty_ullong : ty_llong;
	} else if (l == 1) {
		if (u) n->ty = v <= 0xffffffffu ? ty_ulong : ty_ullong;
		else if (v <= 0x7fffffff) n->ty = ty_long;
		else if (v <= 0xffffffffu && (is_hex || s[0] == '0')) n->ty = ty_ulong;
		else n->ty = (v >> 63) ? ty_ullong : ty_llong;
	} else if (u) {
		n->ty = v <= 0xffffffffu ? ty_uint : ty_ullong;
	} else if (v <= 0x7fffffff) {
		n->ty = ty_int;
	} else if (v <= 0xffffffffu && (is_hex || s[0] == '0')) {
		n->ty = ty_uint;
	} else if (is_hex || s[0] == '0') {
		n->ty = (v >> 63) ? ty_ullong : (v <= 0x7fffffffffffffffull ? ty_llong : ty_ullong);
	} else
		n->ty = (v >> 63) ? ty_ullong : ty_llong;
	n->is_const = 1;
	n->val = (long long)v;
}

// ---- expressions ----

static int is_null_const (Node *n)
{
	return n->is_const && n->val == 0 && is_integer (n->ty);
}

static int is_void_ptr (Ty *t)
{
	return t->kind == T_PTR && t->base->kind == T_VOID;
}

// ---- C++: made nodes, references, calls ----

static Node *mk (int kind, Token *at)
{
	Node *n = xalloc (sizeof *n);
	n->kind = kind;
	n->tok = at;
	return n;
}

static Node *mk_ident (Token *at, const char *name)
{
	return mk (ND_IDENT, make_ident (at, name));
}

static Node *mk_this (Token *at)
{
	Node *n = mk_ident (at, "this");
	expr (n);
	return n;
}

static Node *mk_stmt (Node *e)
{
	Node *s = mk (ND_EXPR_STMT, e->tok);
	s->lhs = e;
	return s;
}

// N, of a reference type, as the object it refers to: *N
static void deref_ref (Node *n)
{
	Node *m, *next = n->next;
	Token *at = n->tok;
	if (!n->ty || n->ty->kind != T_REF)
		return;
	m = xalloc (sizeof *m);
	*m = *n;
	m->next = 0;
	m->ty = pointer_to (n->ty->base);
	m->lvalue = 0;
	memset (n, 0, sizeof *n);
	n->kind = ND_PREFIX;
	n->tok = at;
	n->op = make_ident (at, "*");
	n->lhs = m;
	n->ty = m->ty->base;
	n->lvalue = 1;
	n->next = next;
}

// N as its address (&N; *p as p)
static void take_address (Node *n)
{
	Node *m, *next = n->next;
	Token *at = n->tok;
	if (n->kind == ND_PREFIX && equal (n->op, "*")) {
		*n = *n->lhs;
		n->next = next;
		return;
	}
	m = xalloc (sizeof *m);
	*m = *n;
	m->next = 0;
	if (m->regflag)
		*m->regflag = 0;	// in memory now, as gcc keeps it
	memset (n, 0, sizeof *n);
	n->kind = ND_PREFIX;
	n->tok = at;
	n->op = make_ident (at, "&");
	n->lhs = m;
	n->ty = pointer_to (m->ty);
	n->next = next;
}

// N as (TO) N
static void tcast (Node *n, Ty *to)
{
	Node *m = xalloc (sizeof *m), *next = n->next;
	Token *at = n->tok;
	*m = *n;
	m->next = 0;
	memset (n, 0, sizeof *n);
	n->kind = ND_TCAST;
	n->tok = at;
	n->lhs = m;
	n->ty = to;
	n->next = next;
}

// the class a pointer of type T points to
static Class *ptr_class (Ty *t)
{
	t = t ? decay (t) : 0;
	return t && is_ptr (t) ? class_of (t->base) : 0;
}

static Token *hidden_local (Class *k, int ptr, Token *at);
static int simple (Node *n);
static Node *clone (Node *n);
static Node *num_node (Token *at, long long v);
static Node *copy_node (Node *n);

// X2: the members from class D down to its base B (D's base member, then
// that base's, ...) in PATH, *N of them, with 0 for a step through an empty
// base (which has none); 1 if B is a base of D
static int base_path (Class *d, Class *b, Field **path, int *n)
{
	int i;
	if (d == b)
		return 1;
	for (i = 0; i < d->nbases; i++) {
		int k = *n;
		if (k >= 16)
			return 0;
		path[(*n)++] = d->bfield[i];
		if (base_path (d->bases[i], b, path, n))
			return 1;
		*n = k;
	}
	return 0;
}

// the offset of D's base B in it
static int base_offset (Class *d, Class *b)
{
	Field *path[16];
	int n = 0, i, off = 0;
	if (!base_path (d, b, path, &n))
		return 0;
	for (i = 0; i < n && path[i]; i++)
		off += path[i]->offset;
	return off;
}

// can the pointer N not be 0? (this, &x)
static int never_null (Node *n)
{
	return (n->kind == ND_IDENT && equal (n->tok, "this")) || (n->kind == ND_PREFIX && equal (n->op, "&"));
}

// N (a pointer to D) evaluated once: N itself if it may be read twice, else
// the hidden local *TMP, given N in *ASG (tmp = N)
static Node *once (Node *n, Class *d, Token **tmp, Node **asg)
{
	Node *v;
	*tmp = 0;
	*asg = 0;
	if (never_null (n) || simple (n))
		return n;
	*tmp = hidden_local (d, 1, n->tok);
	v = mk_ident (n->tok, xstrndup ((*tmp)->loc, (*tmp)->len));
	expr (v);
	*asg = mk (ND_ASSIGN, n->tok);
	(*asg)->op = make_ident (n->tok, "=");
	(*asg)->lhs = v;
	(*asg)->rhs = n;
	(*asg)->ty = v->ty;
	v = mk_ident (n->tok, xstrndup ((*tmp)->loc, (*tmp)->len));
	expr (v);
	return v;
}

// X ? E : 0, of type TO (X: P, or TMP = P)
static Node *unless_null (Node *x, Node *e, Ty *to)
{
	Node *c = mk (ND_COND, e->tok);
	c->cond = x;
	c->then = e;
	c->els = num_node (e->tok, 0);
	c->ty = to;
	return c;
}

// N, a pointer to class D, as the pointer TO to its base B, which is not at
// offset 0 (X2): &N->_b1._b..., and 0 for 0 unless N cannot be 0
static void to_base (Node *n, Class *d, Class *b, Ty *to)
{
	Field *path[16];
	int np = 0, i;
	Node *orig = copy_node (n), *p, *m, *asg, *next = n->next;
	Token *tmp;
	base_path (d, b, path, &np);
	p = once (orig, d, &tmp, &asg);
	m = clone (p);
	for (i = 0; i < np && path[i]; i++) {
		Node *mem = mk (ND_MEMBER, n->tok);
		mem->lhs = m;
		mem->op = make_ident (n->tok, i ? "." : "->");
		mem->name = path[i]->name;
		member (mem);
		m = mem;
	}
	take_address (m);
	tcast (m, unqualified (to));
	if (!never_null (orig))
		m = unless_null (asg ? asg : clone (p), m, unqualified (to));
	m->next = next;
	*n = *m;
}

// N, a pointer to D's base B at an offset, as the pointer TO to D (X2):
// (struct D *) ((char *) N - offset), and 0 for 0
static void from_base (Node *n, Class *d, Class *b, Ty *to)
{
	Node *orig = copy_node (n), *p, *m, *asg, *sub, *next = n->next;
	Token *tmp;
	p = once (orig, b, &tmp, &asg);
	m = clone (p);
	tcast (m, pointer_to (ty_char));
	sub = mk (ND_BINARY, n->tok);
	sub->op = make_ident (n->tok, "-");
	sub->lhs = m;
	sub->rhs = num_node (n->tok, base_offset (d, b));
	sub->ty = m->ty;
	tcast (sub, unqualified (to));
	m = sub;
	if (!never_null (orig))
		m = unless_null (asg ? asg : clone (p), m, unqualified (to));
	m->next = next;
	*n = *m;
}

// C++'s conversion that C lacks (M5): a pointer to a derived class as a
// pointer to its base, a cast at offset 0 (plan section 3.2); at another
// offset, the base's member's address (X2)
static int is_null_const (Node *n);
static void pmf_decl (Token *at);
static int once_storage (struct Class *c);

static void conv (Node *n, Ty *to)
{
	Class *d, *b;
	if (opt_cplusplus && n->ty && to && to->kind == T_MEMPTR && n->ty->kind != T_MEMPTR && is_null_const (n)) {
		// X3: a null member pointer: a member function's { 0, 0 }, a data
		// member's -1, as the Itanium ABI has them (sql_class.cc's op= 0)
		Token *at = n->tok;
		Node *next = n->next;
		if (to->base->kind == T_FUNC) {
			pmf_decl (at);
			memset (n, 0, sizeof *n);
			n->kind = ND_IDENT;
			n->pmf_init = "{ (void *) 0, 0 }";
			n->tok = make_ident (at, "((struct __c4x_pmf) { (void *) 0, 0 })");
		} else {
			memset (n, 0, sizeof *n);
			n->kind = ND_NUM;
			n->tok = make_ident (at, "-1");
			n->is_const = 1;
			n->val = -1;
		}
		n->ty = to;
		n->next = next;
		return;
	}
	if (opt_cplusplus && n->ty && to && to->kind == T_BOOL && !n->is_const &&
	    (n->ty->kind == T_LLONG || n->ty->kind == T_ULLONG || n->ty->kind == T_FLOAT ||
	     n->ty->kind == T_DOUBLE || n->ty->kind == T_LDOUBLE)) {
		// X3: c4lc makes a bool of these only through a cast (set_var.cc's
		// thd->sql_log_bin_toplevel = thd->options & OPTION_BIN_LOG)
		tcast (n, ty_bool);
		return;
	}
	if (!n->ty || !to || !is_ptr (to))
		return;
	d = ptr_class (n->ty);
	b = class_of (to->base);
	if (!strictly_derives (d, b))
		return;
	if (base_offset (d, b))
		to_base (n, d, b, to);
	else
		tcast (n, unqualified (to));
}

// N bound to a reference of type REF: its address, or a const reference's
// copy of an rvalue
static void bind_ref (Node *n, Ty *ref)
{
	Node *m, *next = n->next;
	if (n->lvalue && !n->bitfield && (!n->ty || same_type (unqualified (n->ty), unqualified (ref->base)))) {
		take_address (n);
		return;
	}
	if (n->lvalue && !n->bitfield && strictly_derives (class_of (n->ty), class_of (ref->base))) {
		// a derived object as its base
		Class *d = class_of (n->ty), *b = class_of (ref->base);
		take_address (n);
		if (base_offset (d, b))
			to_base (n, d, b, pointer_to (ref->base));
		else
			tcast (n, pointer_to (ref->base));
		return;
	}
	if (!(ref->base->qual & Q_CONST))
		error_at (n->tok, "a reference (not const) to what is not an lvalue");
	if (!is_scalar (decay (ref->base)))
		error_at (n->tok, "a const reference to a class rvalue is not supported");
	m = xalloc (sizeof *m);
	*m = *n;
	m->next = 0;
	memset (n, 0, sizeof *n);
	n->kind = ND_TMPREF;
	n->tok = m->tok;
	n->lhs = m;
	n->ty = array_of (unqualified (ref->base), 1);	// (T [1]) { v }, which decays
	n->next = next;
}

static Node *copy_node (Node *n)
{
	Node *c = xalloc (sizeof *c);
	*c = *n;
	c->next = 0;
	return c;
}

// C++: a call's default arguments, reference arguments, and a reference
// result (args typed, n->ty the result)
static void finish_call (Node *n, Ty *f)
{
	Node *a, **p = &n->args;
	int i = 0;
	for (a = n->args; a; a = a->next, i++)
		p = &a->next;
	for (; i < f->nparams && f->defaults && f->defaults[i]; i++) {
		*p = copy_node (f->defaults[i]);
		p = &(*p)->next;
	}
	if (i < f->nparams && !f->oldstyle)
		error_at (n->tok, "too few arguments");
	for (a = n->args, i = 0; a && i < f->nparams; a = a->next, i++)
		if (f->params[i]->kind == T_REF)
			bind_ref (a, f->params[i]);
		else
			conv (a, f->params[i]);
	n->ty = unqualified (f->base);
	if (n->ty->kind == T_REF)
		deref_ref (n);
}

// a call of a constructor or destructor on the object at ADDR
static Node *special_call (Method *m, Node *addr, Node *args, Token *at)
{
	Node *call = mk (ND_CALL, at), *fn = mk (ND_IDENT, m->cname), *a;
	fn->ty = m->fty;
	fn->tok = make_ident (at, xstrndup (m->cname->loc, m->cname->len));
	addr->next = args;
	call->lhs = fn;
	call->args = addr;
	for (a = args; a; a = a->next)
		expr (a);
	finish_call (call, m->fty);
	return mk_stmt (call);
}

static Node *var_addr (Token *var, Token *at)
{
	Node *n = mk (ND_IDENT, make_ident (at, xstrndup (var->loc, var->len)));
	expr (n);
	take_address (n);
	return n;
}

static Node *member_addr (Field *f, Token *at)
{
	Node *n = mk (ND_MEMBER, at);
	n->lhs = mk_this (at);
	n->op = make_ident (at, "->");
	n->name = f->name;
	expr (n);
	take_address (n);
	return n;
}

// &this->F[I] or &VAR[I] (X2: an array of objects, element by element)
static Node *element_addr (Field *f, Token *var, int i, Token *at)
{
	Node *e = mk (ND_INDEX, at), *base;
	if (f) {
		base = mk (ND_MEMBER, at);
		base->lhs = mk_this (at);
		base->op = make_ident (at, "->");
		base->name = f->name;
	} else
		base = mk (ND_IDENT, make_ident (at, xstrndup (var->loc, var->len)));
	e->lhs = base;
	e->rhs = mk (ND_NUM, make_ident (at, xformat ("%d", i)));
	expr (e);
	take_address (e);
	return e;
}

static Node *dtor_call (Obj *o, Token *at)
{
	Node *a;
	if (o->self) {
		// an empty base, which has no member: at this
		a = mk_this (at);
		tcast (a, pointer_to (o->cls->rec));
	} else if (o->index)
		a = element_addr (o->member, o->var, o->index - 1, at);
	else
		a = o->member ? member_addr (o->member, at) : var_addr (o->var, at);
	return special_call (o->cls->dtor, a, 0, at);
}

// the destructor calls on leaving scopes up to one of KIND (CS_LOOP for
// continue; CS_SWITCH for break also stops at a loop)
static Node *cleanups (int kind, Token *at)
{
	Node head = {0}, *cur = &head;
	CScope *s;
	Obj *o;
	for (s = cs; s; s = s->up) {
		if (kind == CS_SWITCH && (s->kind == CS_LOOP || s->kind == CS_SWITCH))
			break;
		if (kind == CS_LOOP && s->kind == CS_LOOP)
			break;
		for (o = s->objs; o; o = o->next)
			cur = cur->next = dtor_call (o, at);
		if (s->kind == CS_FUNC)
			break;
	}
	return head.next;
}

static void push_cs (int kind)
{
	CScope *s = xalloc (sizeof *s);
	s->kind = kind;
	s->up = cs;
	cs = s;
}

// ---- X2b: goto out of scopes with objects to destroy ----

// a function's labels: the statements around each that have scopes
// (blocks, loops, switches, the function's body), as sema's CScopes do;
// and when sema has passed the label, its scope and how many objects it had
typedef struct LabelInfo LabelInfo;
struct LabelInfo {
	LabelInfo *next;
	Token *name;
	Node *path[64];
	int npath;
	CScope *seen_cs;
	int seen_objs;
};
static LabelInfo *labels;	// the function's (function_body keeps the outer one's)

static void label_scan (Node *n, Node **path, int np);

static void label_scan_list (Node *n, Node **path, int np)
{
	for (; n; n = n->next)
		label_scan (n, path, np);
}

static void label_scan (Node *n, Node **path, int np)
{
	if (!n)
		return;
	switch (n->kind) {
	case ND_BLOCK:
		if (np < 64)
			path[np++] = n;
		label_scan_list (n->body, path, np);
		return;
	case ND_WHILE: case ND_DO: case ND_SWITCH:
		if (np < 64)
			path[np++] = n->body;
		label_scan (n->body, path, np);
		return;
	case ND_FOR:
		if (np < 64)
			path[np++] = n;
		label_scan (n->body, path, np);
		return;
	case ND_IF:
		label_scan (n->then, path, np);
		label_scan (n->els, path, np);
		return;
	case ND_CASE: case ND_DEFAULT:
		label_scan (n->body, path, np);
		return;
	case ND_LABEL:
		{
			LabelInfo *li = xalloc (sizeof *li);
			int i;
			li->next = labels;
			labels = li;
			li->name = n->name;
			for (i = 0; i < np; i++)
				li->path[i] = path[i];
			li->npath = np;
			li->seen_cs = 0;
			li->seen_objs = 0;
		}
		label_scan (n->body, path, np);
		return;
	}
}

static LabelInfo *find_label (Token *name)
{
	LabelInfo *li;
	for (li = labels; li; li = li->next)
		if (same_tok (li->name, name))
			return li;
	return 0;
}

static int in_label_path (LabelInfo *li, Node *blk)
{
	int i;
	for (i = 0; i < li->npath; i++)
		if (li->path[i] == blk)
			return 1;
	return 0;
}

static int count_objs (Obj *o)
{
	int n = 0;
	for (; o; o = o->next)
		n++;
	return n;
}

static Node *dtor_call (Obj *o, Token *at);

// the destructor calls of a goto to LI: every object of the scopes it
// leaves, last first; in the scope it shares with the label, those made
// since the label when it jumps back
static Node *goto_cleanups (LabelInfo *li, Token *at)
{
	Node head = {0}, *cur = &head;
	CScope *s;
	Obj *o;
	for (s = cs; s; s = s->up) {
		if (s->blk && in_label_path (li, s->blk)) {
			if (li->seen_cs == s) {
				int k = count_objs (s->objs) - li->seen_objs;
				for (o = s->objs; o && k > 0; o = o->next, k--)
					cur = cur->next = dtor_call (o, at);
			}
			break;
		}
		for (o = s->objs; o; o = o->next)
			cur = cur->next = dtor_call (o, at);
		if (s->kind == CS_FUNC)
			break;
	}
	return head.next;
}

static Node *pop_cs (Token *at)
{
	Node head = {0}, *cur = &head;
	Obj *o;
	for (o = cs->objs; o; o = o->next)
		cur = cur->next = dtor_call (o, at);
	cs = cs->up;
	return head.next;
}

// does any scope up to the function's hold an object to destroy?
static int live_objects (void)
{
	CScope *s;
	for (s = cs; s; s = s->up) {
		if (s->objs)
			return 1;
		if (s->kind == CS_FUNC)
			break;
	}
	return 0;
}

// ---- C++: mangling and overloads (M4) ----

// operator names in C: operator[] as op_idx
static const char *op_names[][2] = {
	{ "[]", "idx" }, { "()", "call" }, { "!", "not" }, { "~", "compl" }, { "+", "add" }, { "-", "sub" },
	{ "*", "mul" }, { "/", "div" }, { "%", "mod" }, { "&", "and" }, { "|", "or" }, { "^", "xor" },
	{ "=", "assign" }, { "+=", "addeq" }, { "-=", "subeq" }, { "*=", "muleq" }, { "/=", "diveq" },
	{ "%=", "modeq" }, { "&=", "andeq" }, { "|=", "oreq" }, { "^=", "xoreq" }, { "<<", "shl" },
	{ ">>", "shr" }, { "<<=", "shleq" }, { ">>=", "shreq" }, { "==", "eq" }, { "!=", "ne" }, { "<", "lt" },
	{ ">", "gt" }, { "<=", "le" }, { ">=", "ge" }, { "&&", "land" }, { "||", "lor" }, { "++", "inc" },
	{ "--", "dec" }, { "->", "arrow" }, { ",", "comma" }, { 0, 0 }
};

static int is_operator_name (Token *t)
{
	return t->len > 8 && !strncmp (t->loc, "operator", 8) && !is_ident_char (t->loc[8]);
}

// a function's name as part of a C name
static char *c_name (Token *name)
{
	int i, n;
	const char *op;
	if (!is_operator_name (name))
		return xstrndup (name->loc, name->len);
	op = name->loc + 8;
	n = name->len - 8;
	// operator new, new[], delete, delete[] (X1: spelled with a space)
	while (n && *op == ' ')
		op++, n--;
	if (n == 3 && !strncmp (op, "new", 3)) return xformat ("op_new");
	if (n == 5 && !strncmp (op, "new[]", 5)) return xformat ("op_new_vec");
	if (n == 6 && !strncmp (op, "delete", 6)) return xformat ("op_delete");
	if (n == 8 && !strncmp (op, "delete[]", 8)) return xformat ("op_delete_vec");
	for (i = 0; op_names[i][0]; i++)
		if ((int)strlen (op_names[i][0]) == n && !strncmp (op, op_names[i][0], n))
			return xformat ("op_%s", op_names[i][1]);
	error_at (name, "'%.*s' is not supported", name->len, name->loc);
	return 0;
}

// plan section 3.4: Itanium's letters, kept short
static void mangle_ty (Buf *b, Ty *t, Token *at)
{
	int i;
	if (t->qual & Q_CONST)
		buf_char (b, 'K');
	switch (t->kind) {
	case T_VOID: buf_char (b, 'v'); return;
	case T_BOOL: buf_char (b, 'b'); return;
	case T_CHAR: buf_char (b, 'c'); return;
	case T_SCHAR: buf_char (b, 'a'); return;
	case T_UCHAR: buf_char (b, 'h'); return;
	case T_SHORT: buf_char (b, 's'); return;
	case T_USHORT: buf_char (b, 't'); return;
	case T_INT: buf_char (b, 'i'); return;
	case T_UINT: buf_char (b, 'j'); return;
	case T_LONG: buf_char (b, 'l'); return;
	case T_ULONG: buf_char (b, 'm'); return;
	case T_LLONG: buf_char (b, 'x'); return;
	case T_ULLONG: buf_char (b, 'y'); return;
	case T_FLOAT: buf_char (b, 'f'); return;
	case T_DOUBLE: buf_char (b, 'd'); return;
	case T_LDOUBLE: buf_char (b, 'e'); return;
	case T_PTR: buf_char (b, 'P'); mangle_ty (b, t->base, at); return;
	case T_REF: buf_char (b, 'R'); mangle_ty (b, t->base, at); return;
	case T_MEMPTR: buf_char (b, 'M'); mangle_ty (b, t->mrec, at); mangle_ty (b, t->base, at); return;
	case T_ARRAY: buf_fmt (b, "A%d_", t->len < 0 ? 0 : t->len); mangle_ty (b, t->base, at); return;
	case T_FUNC:
		buf_char (b, 'F');
		mangle_ty (b, t->base, at);
		if (!t->nparams && !t->variadic)
			buf_char (b, 'v');
		for (i = 0; i < t->nparams; i++)
			mangle_ty (b, t->params[i], at);
		if (t->variadic)
			buf_char (b, 'z');
		buf_char (b, 'E');
		return;
	case T_STRUCT: case T_UNION: case T_ENUM: {
		Ty *d = t->def;
		if (d->tag)
			buf_fmt (b, "%d%.*s", d->tag->len, d->tag->len, d->tag->loc);
		else if (d->name)
			buf_fmt (b, "%d%s", (int)strlen (d->name), d->name);
		else
			error_at (at, "a parameter of a type without a name cannot be mangled");
		return;
	}
	}
	error_at (at, "a type that cannot be mangled");
}

// PREFIX__codes, the codes of F's parameters from FROM on (after `this`)
static Token *mangled (Token *at, const char *prefix, Ty *f, int from)
{
	Buf b = {0};
	int i;
	buf_fmt (&b, "%s__", prefix);
	if (f->nparams <= from && !f->variadic)
		buf_char (&b, 'v');
	for (i = from; i < f->nparams; i++)
		mangle_ty (&b, f->params[i], at);
	if (f->variadic)
		buf_char (&b, 'z');
	return make_ident (at, b.p);
}

static int same_params (Ty *a, Ty *b, int skip_a, int skip_b)
{
	int i;
	if (a->nparams - skip_a != b->nparams - skip_b || a->variadic != b->variadic)
		return 0;
	for (i = 0; i < a->nparams - skip_a; i++)
		if (!same_type (a->params[i + skip_a], b->params[i + skip_b]))
			return 0;
	return 1;
}

// how well argument A converts to a parameter of type TO (plan section
// 3.3), lower being better: R_EXACT; R_QUAL, exact but with const added
// (int& is better than const int&, char* than const char*); R_LITERAL, a
// string literal as char *; R_PROMOTE; R_CONVERT; R_ELLIPSIS. -1: not at all
enum { R_EXACT, R_QUAL, R_LITERAL, R_PROMOTE, R_CONVERT, R_ELLIPSIS };

// a character constant of one character ('a', '\0'), which C++ types char
static int one_char (Node *a)
{
	char *p;
	int n = 0;
	if (a->kind != ND_CHAR)
		return 0;
	p = a->tok->loc;
	if (*p == 'L' || *p == 'u' || *p == 'U')
		return 0;
	for (p++; *p && *p != '\''; n++) {
		if (*p == '\\') {
			p++;
			if (*p == 'x') {
				p++;
				while (isxdigit ((unsigned char)*p))
					p++;
			} else if (*p >= '0' && *p <= '7') {
				int k = 0;
				while (k < 3 && *p >= '0' && *p <= '7')
					p++, k++;
			} else
				p++;
		} else
			p++;
	}
	return n == 1;
}

static int rank_val (Node *a, Ty *to)
{
	Ty *from = unqualified (decay (a->ty));
	to = unqualified (to);
	// C++: 'x' is a char (an int to C, as c4cxx types it for the C); X2
	if (opt_cplusplus && one_char (a))
		from = ty_char;
	if (same_type (from, to))
		return R_EXACT;
	if (is_ptr (to)) {
		int lost, added;
		if (is_null_const (a))
			return R_CONVERT;
		if (!is_ptr (from))
			return -1;
		lost = from->base->qual & ~to->base->qual & (Q_CONST | Q_VOLATILE);
		added = to->base->qual & ~from->base->qual & (Q_CONST | Q_VOLATILE);
		if (lost && a->kind == ND_STR && !added && same_type (unqualified (from->base), unqualified (to->base)))
			return R_LITERAL;	// C++98's conversion of a literal to char *
		if (same_type (unqualified (from->base), unqualified (to->base)))
			return lost ? -1 : added ? R_QUAL : R_EXACT;
		if (to->base->kind == T_VOID && from->base->kind != T_FUNC)
			return lost ? -1 : R_CONVERT;
		if (strictly_derives (class_of (from->base), class_of (to->base)))
			return lost ? -1 : R_CONVERT;	// derived to base
		return -1;
	}
	if (to->kind == T_BOOL && is_ptr (from))
		return R_CONVERT;
	if (is_arith (from) && is_arith (to)) {
		if (to->kind == T_ENUM)
			return -1;
		if (to->kind == T_INT && (from->kind == T_BOOL || from->kind == T_CHAR || from->kind == T_SCHAR ||
		                          from->kind == T_UCHAR || from->kind == T_SHORT || from->kind == T_USHORT))
			return R_PROMOTE;
		if (from->kind == T_ENUM && same_type (promote (from), to))
			return R_PROMOTE;
		if (from->kind == T_FLOAT && to->kind == T_DOUBLE)
			return R_PROMOTE;
		return R_CONVERT;
	}
	return -1;
}

static int rank_arg (Node *a, Ty *to)
{
	if (to->kind == T_REF) {
		Ty *b = to->base;
		if (a->lvalue && !a->bitfield && same_type (unqualified (a->ty), unqualified (b)) &&
		    !(a->ty->qual & ~b->qual & (Q_CONST | Q_VOLATILE)))
			return (b->qual & ~a->ty->qual & (Q_CONST | Q_VOLATILE)) ? R_QUAL : R_EXACT;
		if (a->lvalue && !a->bitfield && strictly_derives (class_of (a->ty), class_of (b)) &&
		    !(a->ty->qual & ~b->qual & (Q_CONST | Q_VOLATILE)))
			return R_CONVERT;	// a derived object to a base's reference
		if (!(b->qual & Q_CONST))
			return -1;
		{
			int r = rank_val (a, b);
			return r == R_EXACT ? R_QUAL : r;
		}
	}
	return rank_val (a, to);
}

// a candidate function: its type, and how many parameters (this) come
// before the arguments
typedef struct { Ty *f; int skip; Sym *y; Method *m; } Cand;

#define MAXARGS 32

// the candidate's ranks for ARGS, or 0 if it cannot be called with them
static int ranks (Cand *c, Node *args, int *r)
{
	Ty *f = c->f;
	Node *a;
	int i = 0, k;
	for (a = args; a; a = a->next, i++) {
		if (i >= MAXARGS)
			return 0;
		if (i + c->skip < f->nparams) {
			r[i] = rank_arg (a, f->params[i + c->skip]);
			if (r[i] < 0)
				return 0;
		} else if (f->variadic)
			r[i] = R_ELLIPSIS;
		else
			return 0;
	}
	for (k = i + c->skip; k < f->nparams; k++)
		if (!f->defaults || !f->defaults[k])
			return 0;
	return 1;
}

static int better (int *a, int *b, int n)
{
	int i, strictly = 0;
	for (i = 0; i < n; i++) {
		if (a[i] > b[i])
			return 0;
		if (a[i] < b[i])
			strictly = 1;
	}
	return strictly;
}

static char *cand_str (Cand *c, const char *name)
{
	Ty *f = c->f;
	Buf b = {0};
	int i;
	buf_fmt (&b, "%s(", name);
	for (i = c->skip; i < f->nparams; i++) {
		char *s = ty_str (f->params[i], "");
		buf_fmt (&b, "%s%s", i > c->skip ? ", " : "", s ? s : "?");
	}
	if (f->variadic)
		buf_str (&b, f->nparams > c->skip ? ", ..." : "...");
	buf_str (&b, ")");
	return b.p;
}

// overload resolution among N candidates for ARGS (typed): the best one's
// index; or -1 if QUIET and none fits; otherwise an error naming them
static int choose (Cand *c, int n, Node *args, Token *at, const char *name, int quiet)
{
	static int r[64][MAXARGS];
	int ok[64], i, j, best = -1, nargs = 0;
	Node *a;
	Buf why = {0};
	for (a = args; a; a = a->next)
		nargs++;
	if (n > 64)
		n = 64;
	for (i = 0; i < n; i++) {
		ok[i] = ranks (&c[i], args, r[i]);
		if (ok[i] && (best < 0 || better (r[i], r[best], nargs)))
			best = i;
	}
	if (best >= 0) {
		for (j = 0; j < n; j++)
			if (j != best && ok[j] && !better (r[best], r[j], nargs))
				break;
		if (j == n)
			return best;
	}
	if (best < 0 && quiet)
		return -1;
	for (i = 0; i < n; i++)
		buf_fmt (&why, "\n    %s%s", cand_str (&c[i], name), ok[i] ? "" : " (does not fit)");
	error_at (at, "%s call to '%s'; the candidates:%s", best < 0 ? "no fitting" : "an ambiguous", name, why.p);
	return -1;
}

// the functions (S_FUNC) named NAME in the innermost scope from S that has
// the name
static int func_set (Scope *s, Token *name, Cand *c, int max)
{
	int n = 0;
	Sym *y;
	for (; s; s = s->up) {
		for (y = s->syms; y; y = y->next)
			if (same_tok (y->name, name)) {
				if (y->kind != S_FUNC)
					return n;
				if (n < max) {
					c[n].f = y->ty;
					c[n].skip = 0;
					c[n].y = y;
					c[n].m = 0;
					n++;
				}
			}
		if (n)
			return n;
	}
	return 0;
}

// a class's member functions named NAME (or its constructors)
static int method_set (Class *k, Token *name, int ctors, Cand *c, int max)
{
	Method *m;
	int n = 0;
	for (m = k->methods; m && n < max; m = m->next)
		if (ctors ? m->is_ctor : !m->is_ctor && !m->is_dtor && same_tok (m->name, name)) {
			c[n].f = m->fty;
			c[n].skip = m->is_static ? 0 : 1;
			c[n].y = 0;
			c[n].m = m;
			n++;
		}
	return n;
}

static Token *cname_tok (Token *at, Token *cname)
{
	return make_ident (at, xstrndup (cname->loc, cname->len));
}

// a constructor of class K, chosen for ARGS, called on the object at ADDR;
// 0 if QUIET and none fits
// ---- C++: the implicit copy constructor (X2) ----

static Method *copy_ctor (Class *k, Token *at);
static Ty *fn_ty (Ty *ret, int n, Ty *p0, Ty *p1, Ty *p2, Ty *p3);
static Node *raw (Token *at, char *text);
static void append (Node **list, Node *n);

// K's own copy constructor, K (const K &) or K (K &), or 0
static Method *user_copy (Class *k)
{
	Method *m;
	for (m = k->methods; m; m = m->next)
		if (m->is_ctor && m->fty && m->fty->nparams == 2 && m->fty->params[1]->kind == T_REF &&
		    m->fty->params[1]->base->def == k->rec->def)
			return m;
	return 0;
}

// does copying a K need more than its bytes? (a copy constructor of its
// own, its bases' or members', or a vtable pointer)
static int copy_nontrivial (Class *k)
{
	Field *f;
	int i;
	if (!k)
		return 0;
	if (user_copy (k) || k->poly)
		return 1;
	for (i = 0; i < k->nbases; i++)
		if (copy_nontrivial (k->bases[i]))
			return 1;
	for (f = k->rec->def->fields; f; f = f->next) {
		Ty *t = f->ty;
		while (t->kind == T_ARRAY)
			t = t->base;
		if (f->name && !f->anon && copy_nontrivial (class_of (t)))
			return 1;
	}
	return 0;
}

// the implicit copy constructor, once in the unit: static struct K *K__Cc
// (struct K *this, const struct K *o) { *this = *o; then the bases' and
// members' own copy constructors over their bytes; the vtable pointer;
// return this; }
static Method *implicit_copy (Class *k, Token *at)
{
	Method *m;
	Buf b = {0};
	Field *f;
	int i;
	if (k->icopy)
		return k->icopy;
	if (!cur_top)
		error_at (at, "an implicit copy constructor needed here is not supported");
	m = xalloc (sizeof *m);
	m->name = k->name;
	m->owner = k;
	m->is_ctor = 1;
	m->cname = make_ident (at, xformat ("%.*s__Cc", k->name->len, k->name->loc));
	m->fty = fn_ty (pointer_to (k->rec), 2, pointer_to (k->rec), ref_to (qualified (k->rec, Q_CONST)), 0, 0);
	k->icopy = m;
	buf_fmt (&b, "%sstruct %.*s *%.*s (struct %.*s *this, const struct %.*s *o) { *this = *o;",
	         once_storage (k) == ST_WEAK ? "" : "static ", k->name->len, k->name->loc,
	         m->cname->len, m->cname->loc, k->name->len, k->name->loc, k->name->len, k->name->loc);
	for (i = 0; i < k->nbases; i++) {
		Class *bc = k->bases[i];
		Method *cc;
		if (!k->bfield[i] || !copy_nontrivial (bc))
			continue;
		cc = copy_ctor (bc, at);
		buf_fmt (&b, " %.*s (&this->%.*s, (struct %.*s *) &o->%.*s);", cc->cname->len, cc->cname->loc, k->bfield[i]->name->len,
		         k->bfield[i]->name->loc, bc->name->len, bc->name->loc, k->bfield[i]->name->len, k->bfield[i]->name->loc);
	}
	for (f = k->rec->def->fields; f; f = f->next) {
		Class *fc;
		Method *cc;
		if (!f->name || f->anon)
			continue;
		if (f->ty->kind == T_ARRAY && copy_nontrivial (class_of (f->ty->base)))
			error_at (at, "copying '%.*s', whose member '%.*s' is an array of objects with copy constructors, is not supported",
			          k->name->len, k->name->loc, f->name->len, f->name->loc);
		fc = class_of (f->ty);
		if (!fc || !copy_nontrivial (fc))
			continue;
		cc = copy_ctor (fc, at);
		buf_fmt (&b, " %.*s (&this->%.*s, (struct %.*s *) &o->%.*s);", cc->cname->len, cc->cname->loc, f->name->len, f->name->loc,
		         fc->name->len, fc->name->loc, f->name->len, f->name->loc);
	}
	if (k->poly) {
		// the vtable pointer: the root's member, through the primary bases
		Buf path = {0};
		Class *r;
		buf_add (&path, "", 0);
		for (r = k; r != r->root; r = r->primary)
			buf_str (&path, "_b.");
		buf_fmt (&b, " this->%s_vp = (const struct %.*s__vt *) &%.*s__vtbl;", path.p, k->root->name->len, k->root->name->loc,
		         k->name->len, k->name->loc);
		// and the secondary ones (X2)
		{
			Site *st;
			for (st = k->sites; st; st = st->next) {
				Buf sp = {0};
				int j;
				buf_add (&sp, "", 0);
				for (j = 0; j < st->npath; j++)
					buf_fmt (&sp, "%.*s.", st->path[j]->name->len, st->path[j]->name->loc);
				for (r = st->b; r != r->root; r = r->primary)
					buf_str (&sp, "_b.");
				buf_fmt (&b, " this->%s_vp = (const struct %.*s__vt *) &%.*s;", sp.p, st->b->root->name->len,
				         st->b->root->name->loc, st->vtbl->len, st->vtbl->loc);
			}
		}
	}
	buf_str (&b, " return this; }");
	// its prototype before what needs it, its definition after (the class
	// is complete there, though the copy is in one of its own functions)
	append (&cur_top->pre, raw (at, xformat ("%sstruct %.*s *%.*s (struct %.*s *, const struct %.*s *)%s;",
	                                          once_storage (k) == ST_WEAK ? "" : "static ",
	                                          k->name->len, k->name->loc, m->cname->len, m->cname->loc, k->name->len,
	                                          k->name->loc, k->name->len, k->name->loc,
	                                          once_storage (k) == ST_WEAK ? " __attribute__((weak))" : "")));
	append (&cur_top->post, raw (at, b.p));
	return m;
}

// K's copy constructor: its own, or the implicit one
static Method *copy_ctor (Class *k, Token *at)
{
	Method *m = user_copy (k);
	return m ? m : implicit_copy (k, at);
}

static Node *ctor_call (Class *k, Node *addr, Node *args, Token *at, int quiet)
{
	Cand c[64];
	Node *a, *call, *fn;
	int n = method_set (k, 0, 1, c, 64), i;
	Method *m;
	for (a = args; a; a = a->next)
		expr (a);
	if (!n)
		error_at (at, "'%.*s' has no constructor", k->name->len, k->name->loc);
	i = choose (c, n, args, at, xformat ("%.*s::%.*s", k->name->len, k->name->loc, k->name->len, k->name->loc), 1);
	if (i < 0 && args && !args->next && args->lvalue && derives (class_of (args->ty), k) && (!quiet || copy_nontrivial (k))) {
		// a copy, by the implicit copy constructor (X2): K__Cc (addr, &v)
		m = implicit_copy (k, at);
		call = mk (ND_CALL, at);
		fn = mk (ND_IDENT, cname_tok (at, m->cname));
		fn->ty = m->fty;
		addr->next = args;
		call->lhs = fn;
		call->args = addr;
		finish_call (call, m->fty);
		return mk_stmt (call);
	}
	if (i < 0 && !quiet)
		choose (c, n, args, at, xformat ("%.*s::%.*s", k->name->len, k->name->loc, k->name->len, k->name->loc), 0);
	if (i < 0)
		return 0;
	m = c[i].m;
	if (m->deleted) {
		if (quiet)
			return 0;
		error_at (at, "'%.*s' has no usable default constructor (a member or base has none)", k->name->len, k->name->loc);
	}
	call = mk (ND_CALL, at);
	fn = mk (ND_IDENT, cname_tok (at, m->cname));
	fn->ty = m->fty;
	addr->next = args;
	call->lhs = fn;
	call->args = addr;
	finish_call (call, m->fty);
	return mk_stmt (call);
}

// ::name (file scope) or X::name (X's members, then where X's nested types'
// enumerators are)
static Sym *find_qualified (Node *n)
{
	Sym *y;
	if (equal (n->qual, "::"))
		return find_in (file_scope, n->tok);
	y = find_in (class_named (n->qual)->scope, n->tok);
	return y ? y : find_sym (n->tok);
}

// C++: a name that is a class's member: a data member as this->name, a
// static member as its global. 1 if N was one (and is typed).
static int cxx_ident (Node *n)
{
	Sym *y = n->qual ? find_qualified (n) : find_sym (n->tok);
	Token *name = n->tok;
	Node *next = n->next;
	if (!y)
		return 0;
	switch (y->kind) {
	case S_FIELD: {
		// X3: B::m in a class derived from B, which has an m of its own
		// (Item_func_set_user_var's Item::name): this as a B *
		Class *q = n->qual && !equal (n->qual, "::") ? class_named (n->qual) : 0;
		Node *self;
		if (!cur_class)
			error_at (name, "a data member used without an object");
		self = mk_this (name);
		if (q && q != cur_class && strictly_derives (cur_class, q)) {
			expr (self);
			to_base (self, cur_class, q, pointer_to (q->rec));
		}
		memset (n, 0, sizeof *n);
		n->kind = ND_MEMBER;
		n->tok = name;
		n->lhs = self;
		n->op = make_ident (name, "->");
		n->name = name;
		n->next = next;
		member (n);
		return 1;
	}
	case S_SVAR:
		n->tok = make_ident (name, xstrndup (y->cname->loc, y->cname->len));
		n->qual = 0;
		n->ty = y->ty;
		n->lvalue = 1;
		if (y->has_val) {
			n->is_const = 1;
			n->cvar = 1;
			n->val = y->val;
		}
		deref_ref (n);
		return 1;
	case S_METHOD:
		if (!y->m->is_static)
			error_at (name, "a member function not called (pointers to members are not supported)");
		n->tok = make_ident (name, xstrndup (y->m->cname->loc, y->m->cname->len));
		n->qual = 0;
		n->ty = y->m->fty;
		return 1;
	case S_FUNC: {
		Cand c[16];
		int nc = func_set (n->qual ? file_scope : sc, name, c, 16);
		if (nc > 1) {
			// X2b: the one of the type it is assigned to (ha_heap.cc's
			// heap_hton->panic= heap_panic, of two heap_panic's)
			Ty *want = fn_target && is_ptr (fn_target) && fn_target->base->kind == T_FUNC ? fn_target->base :
			           fn_target && fn_target->kind == T_FUNC ? fn_target : 0;
			int i, found = -1;
			for (i = 0; want && i < nc; i++)
				if (same_type (unqualified (c[i].f), unqualified (want))) {
					found = i;
					break;
				}
			if (found < 0)
				error_at (name, "the address of an overloaded function, but not where its type is known (assigned to a function pointer)");
			y = c[found].y;
		}
		if (y->cname)
			n->tok = cname_tok (name, y->cname);
		n->qual = 0;
		n->ty = y->ty;
		return 1;
	}
	}
	return 0;
}

static Spec *class_spec (struct Class *c, Token *at);
static void append (Node **list, Node *n);

// X6: the storage of code every unit that uses it makes, the same in each
// (an inline member function, a template's instance, an implicit copy, a
// key-less vtable): static in each unit, or with -flinkonce weak, one kept
// by c4rlink. A local class's stays static: another unit's local class of
// that name is another class.
static int once_storage (struct Class *c)
{
	return opt_linkonce && (!c || (c->name && !c->local)) ? ST_WEAK : ST_STATIC;
}
static Type *ptr_type (Type *base);

// a hidden local of the function, of class K (or a pointer to one):
// __c4x_tN, its name
static Token *hidden_local (Class *k, int ptr, Token *at)
{
	Decl *x;
	Node *d;
	Ty *t = ptr ? pointer_to (k->rec) : k->rec;
	if (!fn_scope)
		error_at (at, ptr ? "a virtual call on this object outside a function is not supported" :
		                    "a temporary outside a function is not supported");
	x = xalloc (sizeof *x);
	x->spec = class_spec (k, at);
	x->spec->rty = k->rec;
	x->type = ptr ? ptr_type (&sema_base) : &sema_base;
	x->name = make_ident (at, xformat ("__c4x_t%d", n_temps++));
	x->tok = at;
	x->first_of_spec = 1;
	x->rty = t;
	add_sym (fn_scope, x->name, S_VAR, t);
	d = mk (ND_DECL, at);
	d->decl = x;
	append (&fn_temps, d);
	return x->name;
}

// X2: a hidden local of the function of any type T C can name
static Token *hidden_local_ty (Ty *t, Token *at)
{
	Decl *x;
	Node *d;
	Spec *sp;
	char *text = ty_str (t, "");
	if (!fn_scope)
		error_at (at, "a temporary outside a function is not supported");
	if (!text)
		error_at (at, "a temporary of a type C cannot name");
	x = xalloc (sizeof *x);
	sp = xalloc (sizeof *sp);
	sp->tok = at;
	sp->words = xalloc (sizeof (Token *));
	sp->words[0] = make_ident (at, text);
	sp->nwords = 1;
	sp->rty = t;
	x->spec = sp;
	x->type = &sema_base;
	x->name = make_ident (at, xformat ("__c4x_t%d", n_temps++));
	x->tok = at;
	x->first_of_spec = 1;
	x->rty = t;
	add_sym (fn_scope, x->name, S_VAR, t);
	d = mk (ND_DECL, at);
	d->decl = x;
	append (&fn_temps, d);
	return x->name;
}

// can N be evaluated twice? (no calls, assignments, ++ or --)
static int simple (Node *n)
{
	switch (n->kind) {
	case ND_IDENT: case ND_NUM:
		return 1;
	case ND_MEMBER: case ND_CAST: case ND_TCAST:
		return simple (n->lhs);
	case ND_PREFIX:
		return (equal (n->op, "*") || equal (n->op, "&")) && simple (n->lhs);
	case ND_INDEX:
		return simple (n->lhs) && simple (n->rhs);
	}
	return 0;
}

// a copy of a simple N (typed)
static Node *clone (Node *n)
{
	Node *c;
	if (!n)
		return 0;
	c = copy_node (n);
	c->lhs = clone (n->lhs);
	c->rhs = clone (n->rhs);
	return c;
}

// a call of a virtual M on OBJ (a pointer, typed) with N's arguments:
// through its vtable, ((X__vt *) obj->_vp)->slot (obj, args); OBJ is kept
// in a hidden local first unless it is simple
static void virtual_call (Node *n, Method *m, Node *obj)
{
	Class *c = ptr_class (obj->ty), *x;
	Slot *s = m->slot;
	Token *at = n->tok;
	Node *vp, *fn, *pre = 0;
	if (!c || !c->poly)
		error_at (at, "a virtual call on what is not a pointer to a polymorphic class");
	// X2: a virtual of a base off the primary chain: through that base's
	// subobject and vtable
	for (x = c; x && x != m->owner; x = x->primary)
		;
	if (!x && derives (c, m->owner)) {
		conv (obj, pointer_to (m->owner->rec));
		virtual_call (n, m, obj);
		return;
	}
	if (!simple (obj)) {
		Token *t = hidden_local (c, 1, at);
		Node *lhs = mk_ident (at, xstrndup (t->loc, t->len));
		expr (lhs);
		pre = mk (ND_ASSIGN, at);
		pre->op = make_ident (at, "=");
		pre->lhs = lhs;
		pre->rhs = obj;
		pre->ty = lhs->ty;
		obj = clone (lhs);
	}
	vp = mk (ND_MEMBER, at);
	vp->lhs = clone (obj);
	vp->op = make_ident (at, "->");
	vp->name = make_ident (at, "_vp");
	expr (vp);
	if (c != c->root)
		tcast (vp, pointer_to (qualified (c->vt, Q_CONST)));
	fn = mk (ND_MEMBER, at);
	fn->lhs = vp;
	fn->op = make_ident (at, "->");
	fn->name = s->name;
	expr (fn);
	n->lhs = fn;
	obj->next = n->args;
	n->args = obj;
	finish_call (n, s->fty);
	if (pre) {
		Node *call = copy_node (n), *next = n->next;
		memset (n, 0, sizeof *n);
		n->kind = ND_COMMA;
		n->tok = at;
		n->lhs = pre;
		n->rhs = call;
		n->ty = call->ty;
		n->next = next;
	}
}

// X2: Q's implicit copy assignment, called by name (Base::operator= (rhs),
// obj.operator= (rhs)), of a class without one of its own: *(struct Q *)
// OBJ = *(struct Q *) &rhs, OBJ a pointer
static void implicit_assign (Node *n, Class *q, Node *obj)
{
	Node *next = n->next, *a = n->args, *lhs, *d;
	Token *at = n->tok;
	if (!a || a->next)
		error_at (at, "'%.*s::operator=' called with other than one argument", q->name->len, q->name->loc);
	expr (a);
	if (!a->lvalue || !derives (class_of (a->ty), q))
		error_at (at, "'%.*s::operator=' of what is not a '%.*s'", q->name->len, q->name->loc, q->name->len, q->name->loc);
	take_address (a);
	tcast (a, pointer_to (q->rec));
	d = mk (ND_PREFIX, at);
	d->op = make_ident (at, "*");
	d->lhs = a;
	d->ty = q->rec;
	d->lvalue = 1;
	tcast (obj, pointer_to (q->rec));
	lhs = mk (ND_PREFIX, at);
	lhs->op = make_ident (at, "*");
	lhs->lhs = obj;
	lhs->ty = q->rec;
	lhs->lvalue = 1;
	memset (n, 0, sizeof *n);
	n->kind = ND_ASSIGN;
	n->tok = at;
	n->op = make_ident (at, "=");
	n->lhs = lhs;
	n->rhs = d;
	n->ty = q->rec;
	n->next = next;
}

static int is_assign_name (Token *t)
{
	return equal (t, "operator=");
}

// a member function call, obj.f(...), p->f(...), f(...) in a member
// function, or X::f(...): to Class__f (this, ...), or through the vtable
// when f is virtual (and not called as X::f). 0 if N is not one.
static int method_call (Node *n)
{
	Node *f = n->lhs, *obj = 0, *a;
	Method *m = 0;
	Sym *y = 0;
	Cand cs[64];
	int nc, i;
	if (f->kind == ND_IDENT && f->qual && !equal (f->qual, "::") && is_assign_name (f->tok)) {
		Class *q = class_named (f->qual);
		if (!find_in (q->scope, f->tok)) {
			if (!cur_class || !derives (cur_class, q))
				error_at (f->tok, "'%.*s::operator=' called outside its class", q->name->len, q->name->loc);
			implicit_assign (n, q, mk_this (f->tok));
			return 1;
		}
	}
	if (f->kind == ND_MEMBER && is_assign_name (f->name)) {
		Class *q;
		Node *o;
		expr (f->lhs);
		o = f->lhs;
		q = equal (f->op, "->") ? ptr_class (o->ty) : class_of (o->ty);
		if (q && !find_in (q->scope, f->name)) {
			if (!equal (f->op, "->")) {
				if (!o->lvalue)
					error_at (o->tok, "operator= called on a class rvalue");
				take_address (o);
			}
			implicit_assign (n, q, o);
			return 1;
		}
	}
	if (f->kind == ND_MEMBER) {
		Ty *o;
		Class *c;
		expr (f->lhs);
		o = f->lhs->ty;
		if (equal (f->op, "->")) {
			o = decay (o);
			if (!is_ptr (o))
				return 0;
			o = o->base;
		}
		c = class_of (o);
		if (!c || !(y = find_in (c->scope, f->name)) || y->kind != S_METHOD)
			return 0;
		m = y->m;
		obj = f->lhs;
		if (!equal (f->op, "->")) {
			if (!obj->lvalue)
				error_at (obj->tok, "a member function called on a class rvalue is not supported");
			take_address (obj);
		}
	} else if (f->kind == ND_IDENT) {
		if (f->qual && !equal (f->qual, "::"))
			y = find_in (class_named (f->qual)->scope, f->tok);
		else if (!f->qual)
			y = find_sym (f->tok);
		if (!y || y->kind != S_METHOD)
			return 0;
		m = y->m;
	} else
		return 0;
	if (m->is_ctor || m->is_dtor)
		error_at (f->tok, "constructors and destructors are not called by name");
	// the overloads, and the one these arguments pick
	for (a = n->args; a; a = a->next)
		expr (a);
	nc = method_set (m->owner, m->name, 0, cs, 64);
	{
		// X2: a const object takes only the const overloads; any other
		// takes its own over a const one of the same parameters
		int kconst, j, k;
		if (f->kind == ND_MEMBER) {
			// the object's pointer (obj.f's taken by now)
			Ty *o = decay (f->lhs->ty);
			if (is_ptr (o))
				o = o->base;
			kconst = (o->qual & Q_CONST) != 0;
			if (f->lhs->kind == ND_IDENT && equal (f->lhs->tok, "this") && cur_method && cur_method->is_const)
				kconst = 1;
		} else
			kconst = cur_method && cur_method->is_const;
		for (j = k = 0; j < nc; j++) {
			int drop = 0, q;
			if (cs[j].m && cs[j].m->is_static)
				;
			else if (kconst && cs[j].m && !cs[j].m->is_const)
				drop = 1;
			else if (!kconst && cs[j].m && cs[j].m->is_const)
				for (q = 0; q < nc; q++)
					if (q != j && cs[q].m && !cs[q].m->is_const && same_params (cs[q].f, cs[j].f, cs[q].skip, cs[j].skip))
						drop = 1;
			if (!drop)
				cs[k++] = cs[j];
		}
		if (k)
			nc = k;
	}
	i = nc == 1 ? 0 : choose (cs, nc, n->args, f->kind == ND_MEMBER ? f->name : f->tok,
	                          xformat ("%.*s::%s", m->owner->name->len, m->owner->name->loc, c_name (m->name)), 0);
	m = cs[i].m;
	if (f->kind == ND_IDENT && !m->is_static) {
		if (!cur_class)
			error_at (f->tok, "a member function called without an object");
		obj = mk_this (f->tok);
	}
	if (m->is_static)
		obj = 0;
	if (m->slot && obj && !(f->kind == ND_IDENT && f->qual)) {
		virtual_call (n, m, obj);
		return 1;
	}
	n->lhs = mk (ND_IDENT, make_ident (f->tok, xstrndup (m->cname->loc, m->cname->len)));
	n->lhs->ty = m->fty;
	if (obj) {
		obj->next = n->args;
		n->args = obj;
	}
	finish_call (n, m->fty);
	return 1;
}

// an operand's type as arithmetic takes it: C promotes a bit-field
// narrower than int to int, unsigned or not (as c4lc's values are)
static Ty *operand_ty (Node *n)
{
	Ty *t = decay (n->ty);
	if (n->bitfield && is_integer (t) && t->size <= 4 && n->bitfield - 1 < 32)
		return ty_int;
	return t;
}

static void binary (Node *n)
{
	Token *op = n->op;
	Ty *l, *r;
	int ok1, ok2;
	long long a, b;
	expr (n->lhs);
	if (equal (op, "&&") || equal (op, "||")) {
		cond_branch++;
		expr (n->rhs);
		cond_branch--;
	} else
		expr (n->rhs);
	l = operand_ty (n->lhs);
	r = operand_ty (n->rhs);
	if (opt_cplusplus && (equal (op, "==") || equal (op, "!=")) && l->kind != r->kind &&
	    ((l->kind == T_MEMPTR && l->base->kind != T_FUNC) || (r->kind == T_MEMPTR && r->base->kind != T_FUNC))) {
		// X3: a data member pointer against 0: its null is -1
		if (l->kind == T_MEMPTR)
			conv (n->rhs, l);
		else
			conv (n->lhs, r);
	}
	if (opt_cplusplus && (equal (op, "==") || equal (op, "!=")) &&
	    ((l->kind == T_MEMPTR && l->base->kind == T_FUNC) || (r->kind == T_MEMPTR && r->base->kind == T_FUNC))) {
		// X3: member function pointers compared (item_cmpfunc.cc's
		// func == &Arg_comparator::compare_string): emit writes it
		if (!(l->kind == T_MEMPTR && r->kind == T_MEMPTR)) {
			if (r->kind == T_MEMPTR) {
				Node *x = n->lhs;
				n->lhs = n->rhs;
				n->rhs = x;
			}
			if (!is_null_const (n->rhs))
				error_at (n->tok, "a member function pointer compared with what is not one");
			n->pmf_cmp = 2;
		} else {
			if (!simple (n->lhs) || !simple (n->rhs))
				error_at (n->tok, "member function pointers compared, of other than variables (each is read twice)");
			n->pmf_cmp = 1;
		}
		n->ty = ty_int;
		return;
	}
	if (equal (op, "&&") || equal (op, "||") || equal (op, "==") || equal (op, "!=") ||
	    equal (op, "<") || equal (op, ">") || equal (op, "<=") || equal (op, ">=")) {
		n->ty = ty_int;
	} else if (equal (op, "<<") || equal (op, ">>")) {
		if (!is_integer (l)) { n->ty = ty_int; n->unsure = 1; return; }
		n->ty = promote (l);
	} else if (equal (op, "+")) {
		if (is_ptr (l) && is_integer (r)) n->ty = l;
		else if (is_integer (l) && is_ptr (r)) n->ty = r;
		else if (is_arith (l) && is_arith (r)) n->ty = usual_arith (l, r);
		else { n->ty = ty_int; n->unsure = 1; }
	} else if (equal (op, "-")) {
		if (is_ptr (l) && is_ptr (r)) {
			n->ty = ty_int;
			if (!same_type (unqualified (l->base), unqualified (r->base))) n->unsure = 1;
		} else if (is_ptr (l) && is_integer (r)) n->ty = l;
		else if (is_arith (l) && is_arith (r)) n->ty = usual_arith (l, r);
		else { n->ty = ty_int; n->unsure = 1; }
	} else {
		if (!is_arith (l) || !is_arith (r)) {
			// c4lc takes a pointer as a word here; gcc would not
			n->ty = ty_int;
			n->unsure = 1;
			return;
		}
		n->ty = usual_arith (l, r);
	}
	n->ty = unqualified (n->ty);
	a = fold (n->lhs, &ok1);
	b = fold (n->rhs, &ok2);
	n->cvar = n->lhs->cvar || n->rhs->cvar;
	n->unsure |= n->lhs->unsure || n->rhs->unsure;
	// C++ promotes an enum to int; gcc's C (the check) may to unsigned int
	if (opt_cplusplus && (l->kind == T_ENUM || r->kind == T_ENUM))
		n->unsure = 1;
	if (ok1 && ok2 && is_integer (n->ty)) {
		int u = is_unsigned (usual_arith (promote (l), is_integer (r) ? promote (r) : l));
		long long v = 0;
		if (equal (op, "&&")) v = a && b;
		else if (equal (op, "||")) v = a || b;
		else if (equal (op, "+")) v = a + b;
		else if (equal (op, "-")) v = a - b;
		else if (equal (op, "*")) v = a * b;
		else if (equal (op, "/")) { if (!b) return; v = u ? (long long)((unsigned long long)a / (unsigned long long)b) : a / b; }
		else if (equal (op, "%")) { if (!b) return; v = u ? (long long)((unsigned long long)a % (unsigned long long)b) : a % b; }
		else if (equal (op, "&")) v = a & b;
		else if (equal (op, "|")) v = a | b;
		else if (equal (op, "^")) v = a ^ b;
		else if (equal (op, "<<")) v = a << b;
		else if (equal (op, ">>")) v = is_unsigned (n->ty) ? (long long)((unsigned long long)truncate (a, n->ty) >> b) : a >> b;
		else if (equal (op, "==")) v = a == b;
		else if (equal (op, "!=")) v = a != b;
		else if (equal (op, "<")) v = u ? (unsigned long long)a < (unsigned long long)b : a < b;
		else if (equal (op, ">")) v = u ? (unsigned long long)a > (unsigned long long)b : a > b;
		else if (equal (op, "<=")) v = u ? (unsigned long long)a <= (unsigned long long)b : a <= b;
		else if (equal (op, ">=")) v = u ? (unsigned long long)a >= (unsigned long long)b : a >= b;
		n->is_const = 1;
		n->val = truncate (v, n->ty);
	}
}

static Ty *cond_type (Node *n)
{
	Ty *a = operand_ty (n->then), *b = operand_ty (n->els);
	if (opt_cplusplus && a->kind == T_ENUM && same_type (a, b)) {
		// C++: the enum (evPost (..., c ? COMMAND_ID_1 : COMMAND_ID_0));
		// C's int, for enumerators, is what gcc would say
		n->unsure = 1;
		return unqualified (a);
	}
	if (is_arith (a) && is_arith (b))
		return usual_arith (a, b);
	if (a->kind == T_VOID || b->kind == T_VOID)
		return ty_void;
	if ((a->kind == T_STRUCT || a->kind == T_UNION) && same_type (a, b))
		return unqualified (a);
	if (is_ptr (a) && is_null_const (n->els))
		return a;
	if (is_ptr (b) && is_null_const (n->then))
		return b;
	if (is_ptr (a) && is_ptr (b)) {
		int q = a->base->qual | b->base->qual;
		if (is_void_ptr (a) || is_void_ptr (b))
			return pointer_to (qualified (ty_void, q));
		return pointer_to (qualified (unqualified (a->base), q));
	}
	if (is_ptr (a))
		return a;
	return b;
}

static void call (Node *n)
{
	Node *a;
	Ty *f;
	if (opt_cplusplus && n->lhs->kind == ND_BINARY && (equal (n->lhs->op, ".*") || equal (n->lhs->op, "->*"))) {
		pmf_call (n);
		return;
	}
	if (opt_cplusplus && n->lhs->kind == ND_MEMBER && n->lhs->name->len > 1 && n->lhs->name->loc[0] == '~') {
		// p->~X (), o.X::~X (): an explicit destructor call (X2); of a type
		// without one (mem_root_array.h's p->~Element_type () of a pointer),
		// nothing but the object's value
		Node *f = n->lhs, *obj = f->lhs, *next = n->next;
		Class *k;
		expr (obj);
		if (!equal (f->op, "->")) {
			if (!obj->lvalue)
				error_at (n->tok, "an explicit destructor call on what is not an lvalue");
			take_address (obj);
		}
		k = ptr_class (obj->ty);
		if (k && k->dtor) {
			if (k->dtor->slot && !f->qual) {
				n->args = 0;
				virtual_call (n, k->dtor, obj);
			} else {
				Node *c = special_call (k->dtor, obj, 0, n->tok)->lhs;
				c->next = next;
				*n = *c;
			}
		} else {
			tcast (obj, ty_void);
			obj->next = next;
			*n = *obj;
		}
		return;
	}
	if (opt_cplusplus && method_call (n))
		return;
	if (opt_cplusplus && n->lhs->kind == ND_IDENT && !n->lhs->qual) {
		// a function template's: its instantiation for these arguments (X2)
		Sym *y = find_sym (n->lhs->tok);
		if (y && y->kind == S_TMPL && y->ti && y->ti->owner) {
			// a member template's, of this class (X2b): this->f_I<args>_E (...)
			Method *me;
			Node *f = n->lhs;
			Token *at = f->tok;
			for (a = n->args; a; a = a->next)
				expr (a);
			me = instantiate_method (y, f->targs, n->args, at);
			if (!cur_class || !derives (cur_class, y->ti->owner))
				error_at (at, "a member template called outside its class");
			f = mk (ND_MEMBER, at);
			f->lhs = mk_this (at);
			f->op = make_ident (at, "->");
			f->name = me->name;
			n->lhs = f;
			call (n);
			return;
		}
		if (y && y->kind == S_TMPL && y->ti && y->ti->is_func) {
			Sym *f;
			for (a = n->args; a; a = a->next)
				expr (a);
			f = instantiate_function (y, n->lhs->targs, n->args, n->lhs->tok);
			n->lhs->tok = cname_tok (n->lhs->tok, f->name);
			n->lhs->targs = 0;
		}
	}
	if (opt_cplusplus && n->lhs->kind == ND_IDENT && (!n->lhs->qual || equal (n->lhs->qual, "::"))) {
		// a function, of its overloads the one the arguments pick
		Node *fn = n->lhs;
		Cand c[64];
		int k = func_set (fn->qual ? file_scope : sc, fn->tok, c, 64), i;
		if (k) {
			Sym *y;
			for (a = n->args; a; a = a->next)
				expr (a);
			i = k == 1 ? 0 : choose (c, k, n->args, fn->tok, c_name (fn->tok), 0);
			y = c[i].y;
			if (y->cname)
				fn->tok = cname_tok (fn->tok, y->cname);
			fn->ty = y->ty;
			fn->qual = 0;
			finish_call (n, y->ty);
			return;
		}
	}
	// gcc's builtins, and c4lc's own (__c4_opcode, __c4_info), are no one's to declare
	if (opt_cplusplus && n->lhs->kind == ND_IDENT && !n->lhs->qual && !find_sym (n->lhs->tok) &&
	    strncmp (n->lhs->tok->loc, "__builtin_", 10) && strncmp (n->lhs->tok->loc, "__c4_", 5))
		error_at (n->lhs->tok, "'%.*s' is not declared (C++ has no implicit declarations)", n->lhs->tok->len,
		          n->lhs->tok->loc);
	if (n->lhs->kind == ND_IDENT && !find_sym (n->lhs->tok)) {
		// an implicit declaration: int name()
		Ty *ft = func_type (ty_int);
		ft->oldstyle = 1;
		add_sym (file_scope, n->lhs->tok, S_FUNC, ft);
		n->implicit = 1;
	}
	expr (n->lhs);
	for (a = n->args; a; a = a->next)
		expr (a);
	f = decay (n->lhs->ty);
	if (is_ptr (f) && f->base->kind == T_FUNC)
		f = f->base;
	if (f->kind != T_FUNC) {
		// c4lc calls a word holding a function's address (c4cc's idiom)
		n->ty = ty_int;
		n->unsure = 1;
		return;
	}
	if (opt_cplusplus)
		finish_call (n, f);
	else
		n->ty = unqualified (f->base);
	// gcc knows its builtins' types (__builtin_va_start's is void); c4cxx not
	if (n->lhs->kind == ND_IDENT && (!strncmp (n->lhs->tok->loc, "__builtin_", 10) ||
	                                  !strncmp (n->lhs->tok->loc, "__c4_", 5)))
		n->unsure = 1;
}

static int anon_path (Node *n, Ty *o);

// C++: a member operator, OBJ.operator OP (ARG), if OBJ is of a class that
// has one; N becomes the call. 0 if not (C's meaning stands).
// C++: whether OBJ's class declares a unary operator& (none of its
// operator&'s takes a parameter, so not the binary one)
static int unary_amp (Node *obj)
{
	Class *k;
	Method *m;
	expr (obj);
	k = class_of (obj->ty);
	if (!k)
		return 0;
	for (m = k->methods; m; m = m->next)
		if (m->name->len == 9 && !memcmp (m->name->loc, "operator&", 9) && !m->is_static &&
		    !m->decl->type->params)
			return 1;
	return 0;
}

static int op_call (Node *n, Token *op, Node *obj, Node *arg)
{
	Class *k;
	Node *m, *next = n->next;
	Token *at = n->tok, *name;
	expr (obj);
	k = class_of (obj->ty);
	if (!k)
		return 0;
	name = make_ident (at, xformat ("operator%.*s", op->len, op->loc));
	if (!find_in (k->scope, name))
		return 0;
	m = mk (ND_MEMBER, at);
	m->lhs = obj;
	m->op = make_ident (at, ".");
	m->name = name;
	if (arg)
		arg->next = 0;
	memset (n, 0, sizeof *n);
	n->kind = ND_CALL;
	n->tok = at;
	n->lhs = m;
	n->args = arg;
	n->next = next;
	call (n);
	return 1;
}

// C++: X (args), a temporary: built by its constructor in a hidden local
// of the function, *X__C__... (&__c4x_tN, args)

static void class_temp (Node *n, Class *k)
{
	Node *next = n->next, *call;
	Token *at = n->tok, *t;
	if (k->needs_dtor) {
		if (!temps_ok)
			error_at (at, "a temporary of a class with a destructor here (a condition, a global's value) is not supported");
		if (cond_branch)
			error_at (at, "a temporary of a class with a destructor in a branch of ?:, && or || is not supported");
	}
	if (!k->ctor)
		error_at (at, "a temporary of a class without a constructor is not supported");
	t = hidden_local (k, 0, at);
	if (k->needs_dtor) {
		Obj *o = xalloc (sizeof *o);
		o->cls = k;
		o->var = t;
		o->next = full_temps;
		full_temps = o;
	}
	call = ctor_call (k, var_addr (t, at), n->args, at, 0)->lhs;
	memset (n, 0, sizeof *n);
	n->kind = ND_PREFIX;
	n->tok = at;
	n->op = make_ident (at, "*");
	n->lhs = call;
	n->ty = k->rec;
	n->lvalue = 1;
	n->next = next;
}

static void member (Node *n)
{
	Ty *o;
	Field *f;
	expr (n->lhs);
	o = n->lhs->ty;
	if (equal (n->op, "->")) {
		o = decay (o);
		if (!is_ptr (o))
			error_at (n->op, "'->' on something not a pointer");
		o = o->base;
	}
	if (o->kind != T_STRUCT && o->kind != T_UNION)
		error_at (n->op, "member of something not a struct or union");
	if (!o->def->complete)
		error_at (n->op, "member of an incomplete struct");
	if (opt_cplusplus && anon_path (n, o))
		return;
	f = find_field (o, n->name, 0);
	if (!f) {
		Class *c = class_of (o);
		Sym *y = c ? find_in (c->scope, n->name) : 0;
		if (y && y->kind == S_SVAR) {
			// obj.static_member: the global
			Node *next = n->next;
			memset (n, 0, sizeof *n);
			n->kind = ND_IDENT;
			n->tok = make_ident (y->name, xstrndup (y->cname->loc, y->cname->len));
			n->next = next;
			n->ty = y->ty;
			n->lvalue = 1;
			deref_ref (n);
			return;
		}
		if (y && y->kind == S_METHOD)
			error_at (n->name, "a member function not called (pointers to members are not supported)");
		if (c && ((y && y->kind == S_ENUMC) || (!y && (y = find_sym (n->name)) && y->kind == S_ENUMC))) {
			// obj.kFoo: a nested enum's enumerator (in the class's scope, X2;
			// at file scope too)
			Node *next = n->next;
			memset (n, 0, sizeof *n);
			n->kind = ND_IDENT;
			n->tok = y->cname ? cname_tok (y->name, y->cname) : y->name;
			n->ty = y->ty;
			n->is_const = 1;
			n->val = y->val;
			n->next = next;
			return;
		}
		error_at (n->name, "no member named '%.*s'", n->name->len, n->name->loc);
	}
	n->ty = qualified (f->ty, o->qual & (Q_CONST | Q_VOLATILE));
	n->lvalue = 1;
	n->bitfield = f->bit_width >= 0 ? f->bit_width + 1 : 0;	// its width, plus one
	if (opt_cplusplus)
		deref_ref (n);
}

// &X's value when X is a chain of -> and . from a constant pointer, as
// libc.h's offsetof spells it, ((T *)0)->m (c4lc's p:constaddr, c4fc's
// CADDR): 1 if it is one, its value in *V. A bit-field is not.
static int const_addr (Node *n, long long *v)
{
	Ty *o;
	Field *f;
	int off = 0;
	if (n->kind != ND_MEMBER || n->bitfield)
		return 0;
	if (equal (n->op, "->")) {
		Node *p = n->lhs;
		if (p->is_const)
			*v = p->val;
		else if (p->kind == ND_CAST && p->lhs->is_const && is_ptr (p->ty))
			*v = p->lhs->val;
		else
			return 0;
		o = decay (p->ty)->base;
	} else {
		if (!const_addr (n->lhs, v))
			return 0;
		o = n->lhs->ty;
	}
	if (o->kind != T_STRUCT && o->kind != T_UNION)
		return 0;
	f = find_field (o, n->name, &off);
	if (!f || f->bit_width >= 0)
		return 0;
	*v += off;
	return 1;
}

// C++: a member inside anonymous structs and unions, which have names in C
// (_u0): obj.x as obj._u0.x. 1 if it was one (and N is typed).
static int anon_path (Node *n, Ty *o)
{
	Field *f;
	for (f = o->def->fields; f; f = f->next)
		if (f->name && same_tok (f->name, n->name))
			return 0;	// its own, which hides a base's (M5: _b is looked through too)
	for (f = o->def->fields; f; f = f->next) {
		if (f->anon && find_field (f->ty, n->name, 0)) {
			Node *in = mk (ND_MEMBER, n->tok);
			in->lhs = n->lhs;
			in->op = n->op;
			in->name = f->name;
			n->lhs = in;
			n->op = make_ident (n->op, ".");
			expr (in);
			n->ty = 0;
			member (n);
			return 1;
		}
	}
	return 0;
}

static void lower_memptr_decl (Decl *d);
static int has_memptr (Ty *t);

static Ty *type_name_type (Decl *d)
{
	Ty *t;
	if (d->real_ty)
		return d->real_ty;
	t = decl_type (d->spec, d->type);
	if (opt_cplusplus && has_memptr (t)) {
		// a type name with a pointer to a member in it, as C writes it (X2)
		d->rty = t;
		lower_memptr_decl (d);
	}
	return t;
}

// ---- C++: new, delete and the runtime, libc4cxx (M5, plan section 3.7) ----

static int rt_declared;		// the runtime's prototypes printed in this unit

static Node *raw (Token *at, char *text)
{
	Node *n = mk (ND_RAW, at);
	n->tok = make_ident (at, text);
	return n;
}

// the runtime's prototypes, once, before the top-level node being typed
static void rt_decls (Token *at)
{
	if (rt_declared)
		return;
	if (!cur_top)
		error_at (at, "new, delete or a vtable here is not supported");
	rt_declared = 1;
	append (&cur_top->pre, raw (at, "void *__c4x_new (unsigned int); "
	                                "void *__c4x_new_vec (unsigned int, unsigned int, void *(*) (void *), int); "
	                                "void __c4x_delete (void *); void __c4x_delete_d (void *, void (*) (void *)); "
	                                "void __c4x_delete_v (void *, int); "
	                                "void __c4x_delete_vec (void *, unsigned int, void (*) (void *)); "
	                                "void __c4x_delete_dd (void *, int); void __c4x_pure (void); "
	                                "void *__c4x_build_vec (void *, unsigned int, unsigned int, void *(*) (void *), int);"));
}

// ---- C++: pointers to members (X2) ----

static int pmf_declared;	// struct __c4x_pmf printed in this unit

static void pmf_decl (Token *at)
{
	if (pmf_declared)
		return;
	if (!cur_top)
		error_at (at, "a pointer to a member function here is not supported");
	pmf_declared = 1;
	append (&cur_top->pre, raw (at, "struct __c4x_pmf { void *f; int adj; };"));
}

static int has_memptr (Ty *t)
{
	for (; t; t = t->kind == T_PTR || t->kind == T_ARRAY || t->kind == T_REF ? t->base : 0)
		if (t->kind == T_MEMPTR)
			return 1;
	return 0;
}

// D, of a type with a pointer to a member in it, written as C writes it:
// `ulong SV::*offset` as `int offset`, `bool (Item::*p) (uchar *)` as
// `struct __c4x_pmf p`, the declarator's pointers and arrays above it kept
static void lower_memptr_decl (Decl *d)
{
	Type **at = &d->type, *t;
	Spec *old = d->spec, *sp;
	for (t = d->type; t && t->kind != TY_MEMPTR && t->kind != TY_BASE; t = t->base) {
		if (t->kind == TY_FUNC)
			error_at (d->tok, "a function returning a pointer to a member is not supported");
		at = &t->base;
	}
	if (!t || t->kind != TY_MEMPTR)
		return;
	d->real_ty = d->rty ? d->rty : decl_type (d->spec, d->type);
	sp = xalloc (sizeof *sp);
	sp->tok = old->tok;
	sp->storage = old->storage;
	sp->qual = t->qual & (Q_CONST | Q_VOLATILE);
	sp->extern_c = old->extern_c;
	if (t->base && t->base->kind == TY_FUNC) {
		pmf_decl (d->tok);
		sp->kind = SP_STRUCT;
		sp->tag = make_ident (d->tok, "__c4x_pmf");
	} else {
		sp->words = xalloc (sizeof (Token *));
		sp->words[0] = make_ident (d->tok, "int");
		sp->nwords = 1;
	}
	*at = &sema_base;
	if (d->next && d->next->spec == old)
		d->next->first_of_spec = 1;
	d->spec = sp;
	d->first_of_spec = 1;
}

// &X::m: a data member's offset, or a member function's
// (struct __c4x_pmf) { (void *) X__f, 0 }, and for a virtual one { (void
// *) slot, 1 }: as the Itanium ABI's ARM variant, the virtual bit in adj,
// the adjustment of this above it (X3: the Itanium base puts the bit in f,
// which takes functions at even addresses, which C does not promise; gcc
// -O0 put one at an odd one); 1 if N was one (and is typed)
static int member_pointer (Node *n)
{
	Node *id = n->lhs, *next = n->next;
	Class *k;
	Sym *y;
	Token *at = n->tok;
	if (id->kind != ND_IDENT || !id->qual || equal (id->qual, "::"))
		return 0;
	k = class_named (id->qual);
	y = find_in (k->scope, id->tok);
	if (!y || (y->kind != S_FIELD && !(y->kind == S_METHOD && !y->m->is_static)))
		return 0;
	if (y->kind == S_FIELD) {
		int off = 0;
		Field *f = find_field (k->rec, id->tok, &off);
		if (!f || f->bit_width >= 0)
			error_at (at, "a pointer to a bit-field");
		memset (n, 0, sizeof *n);
		n->kind = ND_NUM;
		n->tok = make_ident (at, xformat ("%d", off));
		n->ty = memptr_to (f->ty, k->rec);
		n->is_const = 1;
		n->val = off;
		n->next = next;
		return 1;
	}
	{
		Method *m = y->m;
		Cand c[4];
		Ty *f;
		if (method_set (m->owner, m->name, 0, c, 4) > 1)
			error_at (at, "a pointer to an overloaded member function is not supported");
		pmf_decl (at);
		f = func_type (m->fty->base);
		f->params = m->fty->params + 1;
		f->nparams = m->fty->nparams - 1;
		f->variadic = m->fty->variadic;
		memset (n, 0, sizeof *n);
		n->kind = ND_IDENT;
		n->pmf_init = m->slot ? xformat ("{ (void *) %d, 1 }", m->slot->index) :
		              xformat ("{ (void *) %.*s, 0 }", m->cname->len, m->cname->loc);
		n->tok = make_ident (at, xformat ("((struct __c4x_pmf) %s)", n->pmf_init));
		n->ty = memptr_to (f, m->owner->rec);
		n->next = next;
		return 1;
	}
}

// o.*pm or p->*pm of a data member: *(T *) ((char *) &o + pm)
static void data_member_at (Node *n)
{
	Node *obj = n->lhs, *pm = n->rhs, *sum, *next = n->next;
	Token *at = n->tok;
	Ty *mt = pm->ty;
	if (equal (n->op, ".*")) {
		if (!obj->lvalue)
			error_at (at, "'.*' of what is not an lvalue");
		take_address (obj);
	}
	tcast (obj, pointer_to (ty_char));
	sum = mk (ND_BINARY, at);
	sum->op = make_ident (at, "+");
	sum->lhs = obj;
	sum->rhs = pm;
	sum->ty = obj->ty;
	tcast (sum, pointer_to (mt->base));
	memset (n, 0, sizeof *n);
	n->kind = ND_PREFIX;
	n->tok = at;
	n->op = make_ident (at, "*");
	n->lhs = sum;
	n->ty = mt->base;
	n->lvalue = 1;
	n->next = next;
}

// (p->*pm) (args) or (o.*pm) (args): N becomes ND_PMFCALL, which emit writes
// as the call through the function, or through the vtable slot, with this
// adjusted (both p and pm simple)
static void pmf_call (Node *n)
{
	Node *b = n->lhs, *obj = b->lhs, *pm = b->rhs, *a;
	Token *at = n->tok;
	Ty *mt, *f, *fp;
	int i;
	expr (obj);
	expr (pm);
	mt = pm->ty;
	if (mt->kind != T_MEMPTR || mt->base->kind != T_FUNC)
		error_at (at, "a call through what is not a pointer to a member function");
	if (equal (b->op, ".*")) {
		if (!obj->lvalue)
			error_at (at, "'.*' of what is not an lvalue");
		take_address (obj);
	}
	conv (obj, pointer_to (mt->mrec));
	if (!simple (obj) || !simple (pm))
		error_at (at, "a call through a pointer to a member function of other than simple operands is not supported");
	// the function's type in C: this first
	f = func_type (mt->base->base);
	f->nparams = mt->base->nparams + 1;
	f->params = xalloc (sizeof (Ty *) * (f->nparams + 1));
	f->params[0] = pointer_to (mt->mrec);
	for (i = 0; i < mt->base->nparams; i++)
		f->params[i + 1] = mt->base->params[i];
	f->variadic = mt->base->variadic;
	fp = pointer_to (f);
	for (a = n->args; a; a = a->next)
		expr (a);
	{
		// the arguments as the member function's type takes them (this aside)
		Node call = *n;
		call.args = n->args;
		finish_call (&call, mt->base);
		n->args = call.args;
		n->ty = call.ty;
	}
	n->kind = ND_PMFCALL;
	n->lhs = obj;
	n->rhs = pm;
	n->tok = make_ident (at, ty_str (fp, ""));
}

// a function type RET (P0, P1, ...), N parameters
static Ty *fn_ty (Ty *ret, int n, Ty *p0, Ty *p1, Ty *p2, Ty *p3)
{
	Ty *f = func_type (ret);
	f->params = xalloc (4 * sizeof (Ty *));
	f->params[0] = p0;
	f->params[1] = p1;
	f->params[2] = p2;
	f->params[3] = p3;
	f->nparams = n;
	return f;
}

static Ty *void_ptr (void)
{
	return pointer_to (ty_void);
}

// a call of the runtime's NAME, of type FTY, with ARGS (typed, in a list)
static Node *rt_call (const char *name, Ty *fty, Node *args, Token *at)
{
	Node *call = mk (ND_CALL, at), *fn = mk_ident (at, name);
	rt_decls (at);
	fn->ty = fty;
	call->lhs = fn;
	call->args = args;
	finish_call (call, fty);
	return call;
}

static Node *list2 (Node *a, Node *b)
{
	a->next = b;
	return a;
}

static Node *num_node (Token *at, long long v)
{
	Node *n = mk (ND_NUM, make_ident (at, xformat ("%lld", v)));
	expr (n);
	return n;
}

// sizeof (struct K)
static Node *class_size (Class *k, Token *at)
{
	Node *n = mk (ND_SIZEOF_TYPE, at);
	Decl *d = xalloc (sizeof *d);
	d->spec = class_spec (k, at);
	d->spec->rty = k->rec;
	d->type = &sema_base;
	d->tok = at;
	d->first_of_spec = 1;
	n->decl = d;
	expr (n);
	return n;
}

// a constructor or destructor M of K as (void *(*) (void *)), or
// (void (*) (void *)), for the runtime's loops
static Node *special_ptr (Method *m, Token *at)
{
	Node *n = mk (ND_IDENT, cname_tok (at, m->cname));
	n->ty = m->fty;
	tcast (n, pointer_to (fn_ty (m->is_ctor ? void_ptr () : ty_void, 1, void_ptr (), 0, 0, 0)));
	return n;
}

// X2: K's operator new or delete (its own, or a base's): the method, or 0
static Method *class_op (Class *k, const char *name, Token *at)
{
	Sym *y;
	if (!k)
		return 0;
	y = find_in (k->scope, make_ident (at, name));
	return y && y->kind == S_METHOD ? y->m : 0;
}

// K's usual deallocation function NAME: operator delete (void *), or else
// operator delete (void *, size_t); 0 if K has neither of its own
static Method *usual_delete (Class *k, const char *name, Token *at)
{
	Method *m = class_op (k, name, at), *two = 0;
	Cand c[64];
	int n, i;
	if (!m)
		return 0;
	n = method_set (m->owner, m->name, 0, c, 64);
	for (i = 0; i < n; i++) {
		Ty *f = c[i].f;
		if (f->nparams == 1 && is_void_ptr (f->params[0]))
			return c[i].m;
		if (f->nparams == 2 && is_void_ptr (f->params[0]) && f->params[1]->kind == T_UINT)
			two = c[i].m;
	}
	return two;
}

// a call of the allocation function NAME with ARGS (typed; the size first):
// K's, a static member, if it has one, else the global one; 0 if neither
static Node *alloc_call (Class *k, const char *name, Node *args, Token *at)
{
	Cand c[64];
	int nc, i;
	Method *m = class_op (k, name, at);
	Node *call = mk (ND_CALL, at), *fn;
	if (m) {
		nc = method_set (m->owner, m->name, 0, c, 64);
		i = choose (c, nc, args, at, xformat ("%.*s::%s", m->owner->name->len, m->owner->name->loc, name), 0);
		m = c[i].m;
		fn = mk (ND_IDENT, cname_tok (at, m->cname));
		fn->ty = m->fty;
		call->lhs = fn;
		call->args = args;
		finish_call (call, m->fty);
		return call;
	}
	nc = func_set (file_scope, make_ident (at, name), c, 64);
	if (!nc)
		return 0;
	i = choose (c, nc, args, at, name, 0);
	fn = mk (ND_IDENT, cname_tok (at, c[i].y->cname ? c[i].y->cname : c[i].y->name));
	fn->ty = c[i].y->ty;
	call->lhs = fn;
	call->args = args;
	finish_call (call, c[i].y->ty);
	return call;
}

// X2: new (args) T, and new T of a class with its own operator new: the
// storage from that operator new (or the global one these arguments pick);
// a class built in it by its constructor unless it is 0, as a throw ()
// operator new gives for no memory: (__c4x_tN = (struct K *) K__op_new__j...
// (sizeof (struct K), args)) ? K__C__... (__c4x_tN, ...) : 0
// the default constructor new T[n] builds K's elements with, as a pointer;
// a null one if K has none (only a destructor)
static Node *vec_ctor (Class *k, Token *at)
{
	Node *ctor;
	if (k->needs_ctor) {
		Cand c[64];
		int nc = method_set (k, 0, 1, c, 64), i;
		i = choose (c, nc, 0, at, xformat ("%.*s::%.*s", k->name->len, k->name->loc, k->name->len, k->name->loc), 0);
		return special_ptr (c[i].m, at);
	}
	ctor = num_node (at, 0);
	tcast (ctor, pointer_to (fn_ty (void_ptr (), 1, void_ptr (), 0, 0, 0)));
	return ctor;
}

static Node *typed_ident (Token *var, Token *at)
{
	Node *v = mk_ident (at, xstrndup (var->loc, var->len));
	expr (v);
	return v;
}

// X2b: new (args) K[n], or new K[n] of K's own operator new[], when K has a
// constructor or destructor (MySQL's new (thd->mem_root) Copy_field[n]):
// (__c4x_tN = n, (K *) __c4x_build_vec (operator new[] (__c4x_tN * sizeof
// (K) [+ cookie], args), __c4x_tN, sizeof (K), ctor, cookie)). As the
// Itanium ABI has it, a cookie (the count, in the word before the elements)
// when K has a destructor or its operator delete[] takes the size; of
// sizeof (unsigned int) bytes, or K's alignment if more, as g++'s
static int sized_delete_vec (Class *k, Token *at)
{
	Method *od = usual_delete (k, "operator delete[]", at);
	return od && od->fty->nparams == 2;
}

static void new_placed_vec (Node *n, Ty *t, Class *k, Node *size)
{
	Token *at = n->tok, *tmp;
	Node *next = n->next, *r, *a, *mul, *asg, *build, *comma;
	Ty *bty;
	int cookie = 0;
	if (k->needs_dtor || sized_delete_vec (k, at))
		cookie = k->rec->align > 4 ? k->rec->align : 4;
	if (n->functional)
		error_at (at, "new T[n] (...) is not supported");
	expr (n->rhs);
	tmp = hidden_local_ty (ty_uint, at);
	asg = mk (ND_ASSIGN, at);
	asg->op = make_ident (at, "=");
	asg->lhs = typed_ident (tmp, at);
	asg->rhs = n->rhs;
	asg->ty = asg->lhs->ty;
	mul = mk (ND_BINARY, at);
	mul->op = make_ident (at, "*");
	mul->lhs = typed_ident (tmp, at);
	mul->rhs = size;
	expr (mul);
	if (cookie) {
		Node *add = mk (ND_BINARY, at);
		add->op = make_ident (at, "+");
		add->lhs = mul;
		add->rhs = num_node (at, cookie);
		expr (add);
		mul = add;
	}
	for (a = n->place; a; a = a->next)
		expr (a);
	mul->next = n->place;
	r = alloc_call (k, "operator new[]", mul, at);
	if (!r)
		error_at (at, "no operator new[] takes these arguments");
	tcast (r, void_ptr ());
	bty = fn_ty (void_ptr (), 4, void_ptr (), ty_uint, ty_uint,
	             pointer_to (fn_ty (void_ptr (), 1, void_ptr (), 0, 0, 0)));
	{
		Ty **ps = xalloc (5 * sizeof (Ty *));
		memcpy (ps, bty->params, 4 * sizeof (Ty *));
		ps[4] = ty_int;
		bty->params = ps;
	}
	bty->nparams = 5;
	build = rt_call ("__c4x_build_vec", bty,
	                 list2 (r, list2 (typed_ident (tmp, at), list2 (class_size (k, at),
	                 list2 (vec_ctor (k, at), num_node (at, cookie))))), at);
	tcast (build, pointer_to (t));
	comma = mk (ND_COMMA, at);
	comma->lhs = asg;
	comma->rhs = build;
	comma->ty = build->ty;
	*n = *comma;
	n->next = next;
}

static void new_placed (Node *n, Ty *t, Class *k, Node *size)
{
	Token *at = n->tok;
	Node *next = n->next, *r, *a;
	const char *name = n->is_array ? "operator new[]" : "operator new";
	if (n->is_array && k && (k->needs_ctor || k->needs_dtor || sized_delete_vec (k, at))) {
		new_placed_vec (n, t, k, size);
		return;
	}
	if (n->is_array) {
		Node *mul = mk (ND_BINARY, at);
		if (n->functional)
			error_at (at, "new T[n] (...) is not supported");
		expr (n->rhs);
		mul->op = make_ident (at, "*");
		mul->lhs = n->rhs;
		mul->rhs = size;
		expr (mul);
		size = mul;
	}
	for (a = n->place; a; a = a->next)
		expr (a);
	size->next = n->place;
	r = alloc_call (k, name, size, at);
	if (!r)
		error_at (at, "no %s takes these arguments", name);
	tcast (r, pointer_to (t));
	if (k && k->ctor && !n->is_array) {
		if (fn_scope) {
			Token *tmp = hidden_local (k, 1, at);
			Node *v = mk_ident (at, xstrndup (tmp->loc, tmp->len)), *v2, *asg, *ctor, *c;
			expr (v);
			asg = mk (ND_ASSIGN, at);
			asg->op = make_ident (at, "=");
			asg->lhs = v;
			asg->rhs = r;
			asg->ty = v->ty;
			v2 = mk_ident (at, xstrndup (tmp->loc, tmp->len));
			expr (v2);
			ctor = ctor_call (k, v2, n->args, at, 0)->lhs;
			c = mk (ND_COND, at);
			c->cond = asg;
			c->then = ctor;
			c->els = num_node (at, 0);
			c->ty = ctor->ty;
			r = c;
		} else
			r = ctor_call (k, r, n->args, at, 0)->lhs;
	} else if (n->functional && !(k && k->ctor) && !n->is_array) {
		// new (p) T (v) of a type without a constructor (mem_root_array.h's
		// new (new_p) Element_type (*old_p)): (__c4x_tN = (T *) alloc,
		// *__c4x_tN = v, __c4x_tN); and T () is 0
		Token *tmp = hidden_local_ty (pointer_to (t), at);
		Node *v, *asg, *set, *dv, *c1, *c2, *val = n->args;
		if (val && val->next)
			error_at (at, "new (args) T (a, b) of a type without a constructor");
		if (!val)
			val = num_node (at, 0);
		else
			expr (val);
		v = mk_ident (at, xstrndup (tmp->loc, tmp->len));
		expr (v);
		asg = mk (ND_ASSIGN, at);
		asg->op = make_ident (at, "=");
		asg->lhs = v;
		asg->rhs = r;
		asg->ty = v->ty;
		dv = mk (ND_PREFIX, at);
		dv->op = make_ident (at, "*");
		dv->lhs = mk_ident (at, xstrndup (tmp->loc, tmp->len));
		expr (dv->lhs);
		dv->ty = t;
		dv->lvalue = 1;
		conv (val, t);
		set = mk (ND_ASSIGN, at);
		set->op = make_ident (at, "=");
		set->lhs = dv;
		set->rhs = val;
		set->ty = unqualified (t);
		c1 = mk (ND_COMMA, at);
		c1->lhs = asg;
		c1->rhs = set;
		c1->ty = set->ty;
		c2 = mk (ND_COMMA, at);
		c2->lhs = c1;
		c2->rhs = mk_ident (at, xstrndup (tmp->loc, tmp->len));
		expr (c2->rhs);
		c2->ty = c2->rhs->ty;
		r = c2;
	} else if (n->functional && !(k && k->ctor))
		error_at (at, "new (args) T[n] (...) is not supported");
	r->next = next;
	*n = *r;
}

// new T, new T (args), new T[n]: the storage from __c4x_new, and a class
// built by its constructor, K__C__codes ((struct K *) __c4x_new (sizeof
// (struct K)), args), which returns it
static void new_expr (Node *n)
{
	Ty *t = type_name_type (n->decl), *pt;
	Class *k = class_of (t);
	Token *at = n->tok;
	Node *next = n->next, *size, *r;
	if (t->kind == T_VOID || t->kind == T_FUNC || t->kind == T_REF || t->size < 0)
		error_at (at, "new of an incomplete type, void, a function or a reference");
	pt = pointer_to (t);
	size = mk (ND_SIZEOF_TYPE, at);
	size->decl = n->decl;
	expr (size);
	if (n->place || class_op (k, n->is_array ? "operator new[]" : "operator new", at)) {
		new_placed (n, t, k, size);
		return;
	}
	if (n->is_array) {
		Node *cnt = n->rhs;
		expr (cnt);
		if (n->functional)
			error_at (at, "new T[n] (...) is not supported");
		if (k && (k->needs_ctor || k->needs_dtor)) {
			// each element by the default constructor; a count before them
			// for delete[] when they have a destructor
			Node *ctor;
			if (k->needs_ctor) {
				Cand c[64];
				int nc = method_set (k, 0, 1, c, 64), i;
				i = choose (c, nc, 0, at, xformat ("%.*s::%.*s", k->name->len, k->name->loc, k->name->len, k->name->loc), 0);
				ctor = special_ptr (c[i].m, at);
			} else {
				ctor = num_node (at, 0);
				tcast (ctor, pointer_to (fn_ty (void_ptr (), 1, void_ptr (), 0, 0, 0)));
			}
			r = rt_call ("__c4x_new_vec", fn_ty (void_ptr (), 4, ty_uint, ty_uint,
			             pointer_to (fn_ty (void_ptr (), 1, void_ptr (), 0, 0, 0)), ty_int),
			             list2 (cnt, list2 (size, list2 (ctor, num_node (at, k->needs_dtor)))), at);
		} else {
			Node *mul = mk (ND_BINARY, at);
			mul->op = make_ident (at, "*");
			mul->lhs = cnt;
			mul->rhs = size;
			expr (mul);
			r = rt_call ("__c4x_new", fn_ty (void_ptr (), 1, ty_uint, 0, 0, 0), mul, at);
		}
		tcast (r, pt);
	} else {
		r = rt_call ("__c4x_new", fn_ty (void_ptr (), 1, ty_uint, 0, 0, 0), size, at);
		tcast (r, pt);
		if (k && k->ctor)
			r = ctor_call (k, r, n->args, at, 0)->lhs;
		else if (n->functional)
			error_at (at, "new T (...) of a type without a constructor is not supported");
	}
	r->next = next;
	*n = *r;
}

// delete p, delete[] p: the destructor, through the vtable when it is
// virtual (__c4x_delete_v reads the slot), then the storage
static void delete_expr (Node *n)
{
	Token *at = n->tok;
	Node *next = n->next, *p = n->lhs, *r;
	Ty *t;
	Class *k;
	expr (p);
	t = decay (p->ty);
	if (!is_ptr (t))
		error_at (at, "delete of what is not a pointer");
	k = class_of (t->base);
	if (usual_delete (k, n->is_array ? "operator delete[]" : "operator delete", at)) {
		// X2: the class's own operator delete (Sql_alloc's, whose storage is
		// a MEM_ROOT's): through the deleting destructor when the
		// destructor is virtual, so that it is the dynamic class's
		Method *od = usual_delete (k, "operator delete", at);
		if (n->is_array)
			error_at (at, "delete[] of a class with its own operator delete[] is not supported");
		if (k->dtor && k->dtor->slot) {
			if (!k->ddel)
				error_at (at, "delete of '%.*s', whose virtual destructor has no deleting destructor", k->name->len, k->name->loc);
			r = rt_call ("__c4x_delete_dd", fn_ty (ty_void, 2, void_ptr (), ty_int, 0, 0),
			             list2 (p, num_node (at, k->ddel->index)), at);
		} else {
			// K::~K (p) if it has one, and K::operator delete (p [, sizeof (K)]);
			// p evaluated once, and not 0 for the destructor
			Node *q = p, *call, *fn = mk (ND_IDENT, cname_tok (at, od->cname)), *arg;
			Token *tmp = 0;
			if (k->needs_dtor && !simple (p)) {
				Node *v, *asg;
				tmp = hidden_local (k, 1, at);
				v = mk_ident (at, xstrndup (tmp->loc, tmp->len));
				expr (v);
				asg = mk (ND_ASSIGN, at);
				asg->op = make_ident (at, "=");
				asg->lhs = v;
				asg->rhs = p;
				asg->ty = v->ty;
				q = asg;
			}
			arg = tmp ? mk_ident (at, xstrndup (tmp->loc, tmp->len)) : clone (p);
			expr (arg);
			tcast (arg, void_ptr ());
			if (od->fty->nparams == 2)
				arg->next = class_size (k, at);
			fn->ty = od->fty;
			call = mk (ND_CALL, at);
			call->lhs = fn;
			call->args = arg;
			finish_call (call, od->fty);
			r = call;
			if (k->needs_dtor) {
				Node *d = special_call (k->dtor, tmp ? mk_ident (at, xstrndup (tmp->loc, tmp->len)) : clone (p), 0, at)->lhs;
				Node *both = mk (ND_COMMA, at), *c = mk (ND_COND, at), *z = num_node (at, 0);
				if (tmp)
					expr (d->args);
				both->lhs = d;
				both->rhs = call;
				both->ty = ty_void;
				tcast (z, ty_void);
				c->cond = q;
				c->then = both;
				c->els = z;
				c->ty = ty_void;
				r = c;
			}
		}
	} else if (n->is_array && k && k->needs_dtor)
		r = rt_call ("__c4x_delete_vec", fn_ty (ty_void, 3, void_ptr (), ty_uint, pointer_to (fn_ty (ty_void, 1, void_ptr (), 0, 0, 0)), 0),
		             list2 (p, list2 (class_size (k, at), special_ptr (k->dtor, at))), at);
	else if (!n->is_array && k && k->dtor && k->dtor->slot)
		r = rt_call ("__c4x_delete_v", fn_ty (ty_void, 2, void_ptr (), ty_int, 0, 0),
		             list2 (p, num_node (at, k->dtor->slot->index)), at);
	else if (!n->is_array && k && k->needs_dtor)
		r = rt_call ("__c4x_delete_d", fn_ty (ty_void, 2, void_ptr (), pointer_to (fn_ty (ty_void, 1, void_ptr (), 0, 0, 0)), 0, 0),
		             list2 (p, special_ptr (k->dtor, at)), at);
	else
		r = rt_call ("__c4x_delete", fn_ty (ty_void, 1, void_ptr (), 0, 0, 0), p, at);
	r->next = next;
	*n = *r;
}

static void expr (Node *n)
{
	Sym *y;
	Ty *t;
	int ok;
	if (n->ty)
		return;
	switch (n->kind) {
	case ND_NUM:
		number (n);
		return;
	case ND_CHAR:
		n->ty = ty_int;
		n->is_const = 1;
		n->val = char_value (n->tok);
		return;
	case ND_STR: {
		Token *s = n->tok;
		int i, len = 0;
		for (i = 0; i < n->ntoks; i++, s = s->next)
			len += str_chars (s);
		// C++: const char[N]
		n->ty = array_of (opt_cplusplus ? qualified (ty_char, Q_CONST) : ty_char, len + 1);
		n->lvalue = 1;
		return;
	}
	case ND_IDENT:
		if (n->targs)
			error_at (n->tok, "a function template's arguments are parsed but not supported yet");
		if (opt_cplusplus) {
			if (cxx_ident (n))
				return;
			y = n->qual ? find_qualified (n) : find_sym (n->tok);
		} else
			y = find_sym (n->tok);
		if (!y) {
			if (equal (n->tok, "__func__") || equal (n->tok, "__FUNCTION__")) {
				n->ty = array_of (qualified (ty_char, Q_CONST), -1);
				return;
			}
			error_at (n->tok, "'%.*s' is not declared", n->tok->len, n->tok->loc);
		}
		if (y->kind == S_TYPEDEF)
			error_at (n->tok, "a type where a value should be");
		if (y->kind == S_TMPL)
			error_at (n->tok, "'%.*s', a template, used other than called or with <arguments>", n->tok->len, n->tok->loc);
		n->ty = y->ty;
		if (y->kind == S_ENUMC) {
			n->ty = opt_cplusplus ? y->ty : ty_int;	// C++: its enum's type
			n->is_const = 1;
			n->val = y->val;
			if (y->cname)
				n->tok = cname_tok (n->tok, y->cname);	// X2
		} else if (y->kind == S_VAR) {
			n->lvalue = 1;
			if (y->reg)
				n->regflag = &y->reg;
			if (opt_cplusplus && n->ty->kind == T_ARRAY && (n->ty->base->kind == T_STRUCT || n->ty->base->kind == T_UNION) &&
			    !n->ty->base->def->complete && sc != fn_scope) {
				// X3: an array of a struct the unit has not completed
				// (sql_repl.cc's my_long_options): C may know it only as
				// char[] (complete_pending), so as a pointer, cast
				tcast (n, pointer_to (n->ty->base));
				return;
			}
			if (y->has_val) {
				// a const integer with a constant initializer: a constant to
				// c4lc, and in C++; not in C (gcc is not asked about it)
				n->is_const = 1;
				n->cvar = 1;
				n->val = y->val;
			}
		}
		if (opt_cplusplus)
			deref_ref (n);
		return;
	case ND_BINARY:
		if (equal (n->op, ".*") || equal (n->op, "->*")) {
			expr (n->lhs);
			expr (n->rhs);
			if (n->rhs->ty->kind != T_MEMPTR)
				error_at (n->op, "'%.*s' of what is not a pointer to a member", n->op->len, n->op->loc);
			if (n->rhs->ty->base->kind == T_FUNC)
				error_at (n->op, "a pointer to a member function other than called");
			data_member_at (n);
			return;
		}
		if (opt_cplusplus && op_call (n, n->op, n->lhs, n->rhs))
			return;
		binary (n);
		return;
	case ND_ASSIGN:
		if (opt_cplusplus && op_call (n, n->op, n->lhs, n->rhs))
			return;
		expr (n->lhs);
		{
			Ty *saved = fn_target;
			fn_target = equal (n->op, "=") ? n->lhs->ty : 0;
			expr (n->rhs);
			fn_target = saved;
		}
		n->ty = unqualified (n->lhs->ty);
		// gcc types an assignment to a bit-field as the field: no typeof
		n->bitfield = n->lhs->bitfield;
		if (opt_cplusplus && equal (n->op, "="))
			conv (n->rhs, n->ty);
		return;
	case ND_COND:
		expr (n->cond);
		cond_branch++;
		expr (n->then);
		expr (n->els);
		cond_branch--;
		n->ty = cond_type (n);
		if (opt_cplusplus && n->then->lvalue && n->els->lvalue &&
		    (n->ty->kind == T_STRUCT || n->ty->kind == T_UNION) &&
		    same_type (unqualified (n->then->ty), unqualified (n->els->ty))) {
			// C++: of two lvalues of one class, an lvalue: *(c ? &a : &b)
			// (X2b: sql_select.cc's send_fields (procedure ? ... : *...))
			Node *m = xalloc (sizeof *m), *next = n->next;
			Ty *t = qualified (unqualified (n->ty), n->then->ty->qual | n->els->ty->qual);
			take_address (n->then);
			take_address (n->els);
			*m = *n;
			m->next = 0;
			m->ty = pointer_to (t);
			memset (n, 0, sizeof *n);
			n->kind = ND_PREFIX;
			n->tok = m->tok;
			n->op = make_ident (m->tok, "*");
			n->lhs = m;
			n->ty = t;
			n->lvalue = 1;
			n->next = next;
			return;
		}
		n->cvar = n->cond->cvar || n->then->cvar || n->els->cvar;
		if (n->cond->is_const && n->then->is_const && n->els->is_const) {
			n->is_const = 1;
			n->val = truncate (n->cond->val ? n->then->val : n->els->val, n->ty);
		}
		return;
	case ND_COMMA:
		expr (n->lhs);
		expr (n->rhs);
		n->ty = unqualified (decay (n->rhs->ty));
		return;
	case ND_PREFIX:
		if (opt_cplusplus && equal (n->op, "&") && member_pointer (n))
			return;
		if (opt_cplusplus && !equal (n->op, "&") && op_call (n, n->op, n->lhs, 0))
			return;
		if (opt_cplusplus && equal (n->op, "&") && unary_amp (n->lhs) && op_call (n, n->op, n->lhs, 0))
			return;	// X2b: a class's own operator& () (Write_on_release_cache)
		expr (n->lhs);
		t = n->lhs->ty;
		if (equal (n->op, "&")) {
			n->ty = pointer_to (t);
			if (n->lhs->regflag)
				*n->lhs->regflag = 0;	// in memory now, as gcc keeps it
		} else if (equal (n->op, "*")) {
			t = decay (t);
			if (!is_ptr (t))
				error_at (n->op, "'*' of something not a pointer");
			n->ty = t->base;
			n->lvalue = t->base->kind != T_FUNC;
		} else if (equal (n->op, "!")) {
			n->ty = ty_int;
			if (n->lhs->is_const) { n->is_const = 1; n->val = !n->lhs->val; n->cvar = n->lhs->cvar; }
		} else if (equal (n->op, "++") || equal (n->op, "--")) {
			n->ty = unqualified (t);
			n->bitfield = n->lhs->bitfield;
		} else {
			n->ty = is_arith (t) ? promote (operand_ty (n->lhs)) : unqualified (decay (t));
			n->cvar = n->lhs->cvar;
			if (n->lhs->is_const && is_integer (n->ty)) {
				long long v = n->lhs->val;
				n->is_const = 1;
				n->val = truncate (equal (n->op, "-") ? -v : equal (n->op, "~") ? ~v : v, n->ty);
			}
		}
		return;
	case ND_POSTFIX:
		if (opt_cplusplus) {
			// x++ is x.operator++ (0)
			Node *zero = mk (ND_NUM, make_ident (n->tok, "0"));
			if (op_call (n, n->op, n->lhs, zero))
				return;
		}
		expr (n->lhs);
		n->ty = unqualified (n->lhs->ty);
		n->bitfield = n->lhs->bitfield;
		return;
	case ND_CAST:
		if (n->cast_kind && type_name_type (n->decl)->kind == T_REF) {
			// static_cast<T&>(x) and the like: *(T *) &x
			Ty *r = type_name_type (n->decl);
			Node *next = n->next, *x = n->lhs;
			expr (x);
			if (!x->lvalue)
				error_at (n->tok, "a cast to a reference of what is not an lvalue");
			take_address (x);
			tcast (x, pointer_to (r->base));
			memset (n, 0, sizeof *n);
			n->kind = ND_PREFIX;
			n->tok = x->tok;
			n->op = make_ident (x->tok, "*");
			n->lhs = x;
			n->ty = r->base;
			n->lvalue = 1;
			n->next = next;
			return;
		}
		if (n->functional && class_of (type_name_type (n->decl))) {
			class_temp (n, class_of (type_name_type (n->decl)));
			return;
		}
		if (n->functional && !n->args)
			n->lhs = num_node (n->tok, 0);	// T (): 0 as a T (X2b: mysqld.cc's my_thread_id ())
		else if (n->functional && n->args->next)
			error_at (n->tok, "T(...) of a type not a class, with more than one argument, is not supported");
		expr (n->lhs);
		n->ty = unqualified (type_name_type (n->decl));
		n->cvar = n->lhs->cvar;
		if (opt_cplusplus && is_ptr (n->ty) && n->lhs->ty && is_ptr (decay (n->lhs->ty))) {
			// X2: between a class and its base at an offset, (T *) and
			// static_cast<T *> adjust the pointer as C++'s cast does
			Class *tc = ptr_class (n->ty), *fc = ptr_class (n->lhs->ty);
			if (tc && fc && tc != fc && (strictly_derives (fc, tc) ? base_offset (fc, tc) : strictly_derives (tc, fc) ? base_offset (tc, fc) : 0)) {
				Node *x = n->lhs, *next = n->next;
				Ty *to = n->ty;
				if (strictly_derives (fc, tc))
					to_base (x, fc, tc, to);
				else
					from_base (x, tc, fc, to);
				x->next = next;
				*n = *x;
				return;
			}
		}
		if (n->lhs->is_const && is_integer (n->ty)) {
			n->is_const = 1;
			n->val = truncate (n->lhs->val, n->ty);
		} else if (is_integer (n->ty) && n->lhs->kind == ND_PREFIX && equal (n->lhs->op, "&")) {
			// (long)&((T *)0)->m: offsetof
			long long v;
			if (const_addr (n->lhs->lhs, &v)) {
				n->is_const = 1;
				n->val = truncate (v, n->ty);
			}
		}
		return;
	case ND_SIZEOF_TYPE:
		t = type_name_type (n->decl);
		n->ty = ty_uint;
		if (t->size >= 0) { n->is_const = 1; n->val = t->kind == T_VOID || t->kind == T_FUNC ? 1 : t->size; }
		return;
	case ND_SIZEOF_EXPR:
		expr (n->lhs);
		n->ty = ty_uint;
		t = n->lhs->ty;
		if (t->size >= 0) { n->is_const = 1; n->val = t->kind == T_VOID || t->kind == T_FUNC ? 1 : t->size; }
		return;
	case ND_COMPLIT:
		t = type_name_type (n->decl);
		initializer (n->initz, t);
		if (t->kind == T_ARRAY && t->len < 0)
			t = n->initz->is_list ? t : t;
		n->ty = t;
		n->lvalue = 1;
		return;
	case ND_CALL:
		call (n);
		return;
	case ND_INDEX: {
		Ty *a, *b;
		if (opt_cplusplus && op_call (n, make_ident (n->tok, "[]"), n->lhs, n->rhs))
			return;
		expr (n->lhs);
		expr (n->rhs);
		a = decay (n->lhs->ty);
		b = decay (n->rhs->ty);
		if (is_ptr (a))
			n->ty = a->base;
		else if (is_ptr (b))
			n->ty = b->base;
		else
			error_at (n->tok, "subscript of something not an array or pointer");
		n->lvalue = 1;
		return;
	}
	case ND_MEMBER:
		member (n);
		return;
	case ND_VA_ARG:
		expr (n->lhs);
		n->ty = unqualified (type_name_type (n->decl));
		return;
	case ND_OFFSETOF: {
		Ty *t = type_name_type (n->decl);
		Field *f;
		Desig *d;
		int off = 0, ok = 1;
		n->ty = ty_uint;
		if ((t->kind == T_STRUCT || t->kind == T_UNION) && (f = find_field (t, n->name, &off)) && f->bit_width < 0) {
			// then .m and [i] (X1)
			Ty *ft = f->ty;
			for (d = n->desig; d; d = d->next) {
				if (d->field) {
					int o = 0;
					Field *g = (ft->kind == T_STRUCT || ft->kind == T_UNION) ? find_field (ft, d->field, &o) : 0;
					if (!g || g->bit_width >= 0) { ok = 0; break; }
					off += o;
					ft = g->ty;
				} else {
					long long i = const_value (d->index);
					if (ft->kind != T_ARRAY) { ok = 0; break; }
					off += (int)i * ft->base->size;
					ft = ft->base;
				}
			}
			if (ok) {
				n->is_const = 1;
				n->val = off;
			}
		}
		return;
	}
	case ND_STMTEXPR: {
		// ({ ...; e; }): e's type, or void
		Node *s, *last = 0;
		stmt (n->body);
		for (s = n->body->body; s; s = s->next)
			last = s;
		n->ty = last && last->kind == ND_EXPR_STMT ? unqualified (decay (last->lhs->ty)) : ty_void;
		return;
	}
	case ND_ALIGNOF:
		if (n->decl)
			t = type_name_type (n->decl);
		else {
			expr (n->lhs);
			t = n->lhs->ty;
		}
		n->ty = ty_uint;
		n->is_const = 1;
		n->val = t->align;
		// gcc's __alignof__ (double) at -m32 is 8, though a struct member's is 4
		if (t->kind == T_DOUBLE || t->kind == T_LLONG || t->kind == T_ULLONG)
			n->val = 8;
		return;
	case ND_NEW:
		new_expr (n);
		return;
	case ND_DELETE:
		delete_expr (n);
		return;
	}
	(void)ok;
	error_at (n->tok, "sema: not an expression (%d)", n->kind);
}

// ---- initializers ----

// how many scalars an aggregate holds (for brace elision)
static int scalars (Ty *t)
{
	Field *f;
	int n = 0;
	if (t->kind == T_ARRAY)
		return t->len < 0 ? 1 : t->len * scalars (t->base);
	if (t->kind == T_STRUCT || t->kind == T_UNION) {
		for (f = t->def->fields; f; f = f->next) {
			if (!f->name && f->bit_width >= 0)
				continue;
			n += scalars (f->ty);
			if (t->kind == T_UNION)
				break;
		}
		return n ? n : 1;
	}
	return 1;
}

// how many elements an initializer gives an array of unknown length
static int init_length (Init *in, Ty *elem)
{
	InitItem *it;
	int i = 0, max = 0;
	if (!in->is_list) {
		if (in->expr->kind == ND_STR && (elem->kind == T_CHAR || elem->kind == T_SCHAR || elem->kind == T_UCHAR))
			return in->expr->ty->len;
		return 1;
	}
	// a string in braces
	if (in->items && !in->items->next && !in->items->desig && !in->items->init->is_list &&
	    in->items->init->expr->kind == ND_STR && elem->size == 1)
		return in->items->init->expr->ty->len;
	{
		// brace elision: unbraced scalars fill an aggregate element in turn
		int per = scalars (elem), pos = 0;
		for (it = in->items; it; it = it->next) {
			Ty *et = it->init->is_list ? 0 : it->init->expr->ty;
			if (it->desig && it->desig->index) {
				if (pos) { i++; pos = 0; }
				i = (int)it->desig->index->val;
			}
			if (it->init->is_list || per <= 1 ||
			    (et && !pos && (et->kind == T_STRUCT || et->kind == T_UNION || (et->kind == T_ARRAY && elem->kind == T_ARRAY)))) {
				if (pos) { i++; pos = 0; }
				i++;
			} else if (++pos == per) {
				i++;
				pos = 0;
			}
			if (i + (pos > 0) > max)
				max = i + (pos > 0);
		}
	}
	return max;
}

static void init_exprs (Init *in)
{
	InitItem *it;
	Desig *d;
	if (!in->is_list) {
		expr (in->expr);
		return;
	}
	for (it = in->items; it; it = it->next) {
		for (d = it->desig; d; d = d->next)
			if (d->index)
				const_value (d->index);
		init_exprs (it->init);
	}
}

static void initializer (Init *in, Ty *ty)
{
	(void)ty;
	init_exprs (in);
}

// ---- declarations ----

static Ty *arith_type (Spec *sp)
{
	int i, nlong = 0, nshort = 0, nchar = 0, nint = 0, sgn = 0, uns = 0, nvoid = 0, nbool = 0, nfloat = 0, ndouble = 0;
	for (i = 0; i < sp->nwords; i++) {
		Token *w = sp->words[i];
		if (equal (w, "long")) nlong++;
		else if (equal (w, "short")) nshort++;
		else if (equal (w, "char")) nchar++;
		else if (equal (w, "int")) nint++;
		else if (equal (w, "signed") || equal (w, "__signed__") || equal (w, "__signed")) sgn++;
		else if (equal (w, "unsigned")) uns++;
		else if (equal (w, "void")) nvoid++;
		else if (equal (w, "_Bool") || equal (w, "bool")) nbool++;
		else if (equal (w, "wchar_t")) nlong++;	// C++: gcc -m32's long
		else if (equal (w, "float")) nfloat++;
		else if (equal (w, "double")) ndouble++;
		else if (equal (w, "__builtin_va_list")) {
			// gcc -m32's: a char * underneath, but a type of its own
			static Ty *va;
			if (!va) {
				va = new_ty (T_PTR, 4, 4);
				va->base = ty_char;
				va->cname = "__builtin_va_list";
			}
			return va;
		}
		// gcc's _FloatN, which glibc declares functions of: as near as C has
		else if (equal (w, "_Float32")) nfloat++;
		else if (equal (w, "_Float64") || equal (w, "_Float32x")) ndouble++;
		else if (equal (w, "_Float128") || equal (w, "_Float64x")) { ndouble++; nlong++; }
	}
	if (nvoid) return ty_void;
	if (nbool) return ty_bool;
	if (nfloat) return ty_float;
	if (ndouble) return nlong ? ty_ldouble : ty_double;
	if (nchar) return uns ? ty_uchar : sgn ? ty_schar : ty_char;
	if (nshort) return uns ? ty_ushort : ty_short;
	if (nlong >= 2) return uns ? ty_ullong : ty_llong;
	if (nlong) return uns ? ty_ulong : ty_long;
	return uns ? ty_uint : ty_int;
}

static int has_attr (Attr *a, const char *name)
{
	for (; a; a = a->next) {
		Token *t;
		for (t = a->start; t != a->end; t = t->next)
			if (equal (t, name))
				return 1;
	}
	return 0;
}

// __attribute__((aligned(N))): N, or 0
static int attr_aligned (Attr *a)
{
	for (; a; a = a->next) {
		Token *t;
		for (t = a->start; t != a->end; t = t->next)
			if ((equal (t, "aligned") || equal (t, "__aligned__")) && equal (t->next, "(") &&
			    t->next->next->kind == TK_NUM)
				return atoi (t->next->next->loc);
	}
	return 0;
}

// ---- C++: a class's definition ----

static void declaration (Decl *d, int top);

// X3: declarations C takes only once a struct is complete (an array of it);
// those of a struct the unit never completes are char[] where they were
// declared (sema's end), and their uses casts to the struct's pointer
typedef struct Pending Pending;
struct Pending { Pending *next; Decl *d; Ty *rec; Node *top; };
static Pending *pending;

static void complete_pending (Ty *rec)
{
	Pending **p = &pending;
	while (*p) {
		if ((*p)->rec == rec && cur_top) {
			Node *n = mk (ND_DECL, (*p)->d->tok);
			n->decl = (*p)->d;
			append (&cur_top->post, n);
			*p = (*p)->next;
		} else
			p = &(*p)->next;
	}
}
static void function_body (Node *n, Class *c, Method *m);

static void append (Node **list, Node *n)
{
	while (*list)
		list = &(*list)->next;
	*list = n;
}

static Spec *class_spec (Class *c, Token *at)
{
	Spec *s = xalloc (sizeof *s);
	s->kind = c->rec->kind == T_UNION ? SP_UNION : SP_STRUCT;
	s->tag = c->name;
	s->tok = at;
	return s;
}

static Spec *void_spec (Token *at)
{
	Spec *s = xalloc (sizeof *s);
	s->tok = at;
	s->words = xalloc (sizeof (Token *));
	s->words[0] = make_ident (at, "void");
	s->nwords = 1;
	return s;
}

static Type *ptr_type (Type *base)
{
	Type *t = xalloc (sizeof *t);
	t->kind = TY_PTR;
	t->base = base;
	return t;
}

// member function M's declaration in C, from D (its declaration in the
// class, or its definition outside): Class__name, with `this` first
static Decl *lowered (Class *c, Method *m, Decl *d, int storage)
{
	Decl *x = xalloc (sizeof *x);
	Type *f = xalloc (sizeof *f);
	*x = *d;
	x->next = 0;
	x->first_of_spec = 1;
	x->qual = 0;
	x->body = 0;
	x->init = 0;
	x->rty = 0;
	x->is_ctor = x->is_dtor = 0;
	x->cname_done = 1;
	x->name = make_ident (d->tok, xstrndup (m->cname->loc, m->cname->len));
	*f = *d->type;
	if (m->is_ctor) {
		x->spec = class_spec (c, d->tok);
		f->base = ptr_type (&sema_base);
	} else if (m->is_dtor) {
		x->spec = void_spec (d->tok);
		f->base = &sema_base;
	} else {
		Spec *s = xalloc (sizeof *s);
		*s = *d->spec;
		x->spec = s;
	}
	x->spec->storage = storage;
	if (!m->is_static) {
		Decl *t = xalloc (sizeof *t);
		t->spec = class_spec (c, d->tok);
		t->first_of_spec = 1;
		t->type = ptr_type (&sema_base);
		t->name = make_ident (d->tok, "this");
		t->tok = d->tok;
		t->next = d->type->params;
		f->params = t;
		f->oldstyle = 0;
	}
	x->type = f;
	return x;
}

static void add_fields (Class *c, Ty *rec)
{
	Field *f;
	for (f = rec->def->fields; f; f = f->next) {
		if (!f->name)
			continue;
		if (f->anon) {
			if (f->ty->kind == T_STRUCT || f->ty->kind == T_UNION)
				add_fields (c, f->ty);
		} else
			add_sym (c->scope, f->name, S_FIELD, f->ty);
	}
}

// a nested type or typedef, printed before the class (at file scope, under
// its own name, as Watcom-era code expects)
static void hoist (Decl *m)
{
	Node *n = mk (ND_DECL, m->tok);
	Decl *x = xalloc (sizeof *x);
	*x = *m;
	x->next = 0;
	x->first_of_spec = 1;
	n->decl = x;
	if (!cur_top)
		error_at (m->tok, "a nested type here is not supported");
	append (&cur_top->pre, n);
}

static Method *new_method (Class *c, Decl *m, int is_ctor, int is_dtor, int is_static)
{
	Method *me = xalloc (sizeof *me), **p;
	Token *n = c->name;
	me->name = m->name;
	me->decl = m;
	me->is_ctor = is_ctor;
	me->is_dtor = is_dtor;
	me->is_static = is_static;
	me->inline_body = m->body != 0;
	me->owner = c;
	me->is_const = m->type && m->type->kind == TY_FUNC && m->type->const_method;
	// for now: mangled once its type is known (cxx_record)
	me->cname = make_ident (m->tok, is_ctor ? xformat ("%.*s__C", n->len, n->loc) :
	                                is_dtor ? xformat ("%.*s__D", n->len, n->loc) :
	                                xformat ("%.*s__%s", n->len, n->loc, c_name (m->name)));
	for (p = &c->methods; *p; p = &(*p)->next)
		if (is_dtor && (*p)->is_dtor)
			error_at (m->tok, "a second destructor");
	*p = me;
	if (is_ctor)
		c->ctor = me;
	if (is_dtor)
		c->dtor = me;
	return me;
}

// a constructor or destructor the class needs for its members, the user
// having written none
static Method *implied (Class *c, int is_dtor, Token *at)
{
	Decl *d = xalloc (sizeof *d);
	Type *f = xalloc (sizeof *f);
	f->kind = TY_FUNC;
	f->base = &sema_base;
	d->type = f;
	d->name = c->name;
	d->tok = at;
	d->spec = void_spec (at);
	d->body = mk (ND_BLOCK, at);
	{
		Method *m = new_method (c, d, !is_dtor, is_dtor, 0);
		m->implicit = 1;
		return m;
	}
}

static int needs (Ty *t, int dtor)
{
	Class *c;
	while (t->kind == T_ARRAY)
		t = t->base;
	c = class_of (t);
	return c && (dtor ? c->needs_dtor : c->needs_ctor);
}

static int has_attr (Attr *a, const char *name);
static int attr_aligned (Attr *a);

// ---- C++: inheritance and virtual functions (M5, plan section 3.2) ----

// the base clause, `: public Base {`: one base, not virtual. Its members
// are the class's until the class's own hide them.
static int accept_tok (Token **t, const char *s)
{
	if (!equal (*t, s))
		return 0;
	*t = (*t)->next;
	return 1;
}

static void base_class (Class *c, Token *t)
{
	Sym *y;
	int i;
	// X2: each base of the list, `: public A, private B<T>`, not virtual
	for (;;) {
		Class *b;
		while (equal (t, "public") || equal (t, "protected") || equal (t, "private"))
			t = t->next;
		if (equal (t, "virtual"))
			error_at (t, "virtual base classes are not supported");
		if (t->kind != TK_IDENT)
			error_at (t, "expected a base class");
		y = find_sym (t);
		if (y && y->kind == S_TMPL && y->ti && !y->ti->is_func && equal (t->next, "<")) {
			// a base X<args> (X2): its instantiation
			Token *after, *at = t;
			TArg *ta = parse_targs_at (t->next, &after);
			b = class_of (instantiate_class (y, ta, at));
			if (!b->rec->def->complete)
				error_at (at, "'%.*s<...>' is incomplete as a base class", at->len, at->loc);
			t = after;
		} else {
			b = class_named (t);
			if (!b->rec->def->complete)
				error_at (t, "'%.*s' is incomplete as a base class", t->len, t->loc);
			t = t->next;
		}
		for (i = 0; i < c->nbases; i++)
			if (c->bases[i] == b)
				error_at (t, "'%.*s' is a base twice", b->name->len, b->name->loc);
		if (c->nbases == 8)
			error_at (t, "more than 8 base classes");
		c->bases[c->nbases++] = b;
		if (!accept_tok (&t, ","))
			break;
	}
	if (!equal (t, "{"))
		error_at (t, "expected '{' after the base classes");
	// their members are the class's (the first base's found first, the
	// class's own before them all)
	for (i = c->nbases - 1; i >= 0; i--)
		for (y = c->bases[i]->scope->syms; y; y = y->next) {
			Sym *x = add_sym (c->scope, y->name, y->kind, y->ty);
			x->val = y->val;
			x->has_val = y->has_val;
			x->is_tagname = y->is_tagname;
			x->m = y->m;
			x->cname = y->cname;
			x->c_link = y->c_link;
		}
}

// a member the class has in C only: _b (the base) or _vp (the vtable)
static Decl *hidden_member (Spec *s, Type *t, const char *name, Token *at, Ty *ty, Field **cur)
{
	Decl *d = xalloc (sizeof *d);
	Field *f = xalloc (sizeof *f);
	d->spec = s;
	d->type = t;
	d->name = make_ident (at, name);
	d->tok = at;
	d->first_of_spec = 1;
	d->rty = ty;
	f->name = d->name;
	f->ty = ty;
	f->anon = 1;		// looked through, as an anonymous member is
	f->bit_width = -1;
	*cur = (*cur)->next = f;
	return d;
}

static Field *field_named (Class *c, const char *name)
{
	Field *f;
	for (f = c->rec->def->fields; f; f = f->next)
		if (f->name && equal (f->name, name))
			return f;
	return 0;
}

// the slots: the base's, each overridden where the class declares a
// function of its name and parameters, then the class's new virtuals
// does ME of class C override a virtual of any of C's bases (X2: of a
// secondary one too, which makes it virtual, as C++ has it)?
static int overrides_in (Class *b, Method *me)
{
	Slot *s;
	int i;
	if (!b->poly)
		return 0;
	for (s = b->slots; s; s = s->next)
		if (me->is_dtor ? s->is_dtor : !s->is_dtor && !s->is_ddel && s->m && same_tok (s->m->name, me->name) &&
		    same_params (s->fty, me->fty, 1, 1) && s->m->is_const == me->is_const)
			return 1;
	for (i = 0; i < b->nbases; i++)
		if (overrides_in (b->bases[i], me))
			return 1;
	return 0;
}

static int overrides_any (Class *c, Method *me)
{
	int i;
	if (me->is_ctor || me->is_static)
		return 0;
	for (i = 0; i < c->nbases; i++)
		if (overrides_in (c->bases[i], me))
			return 1;
	return 0;
}

static void vtable_slots (Class *c)
{
	Slot head = {0}, *cur = &head, *s, *b;
	Method *me;
	int n = 0;
	if (c->primary)
		for (b = c->primary->slots; b; b = b->next) {
			s = xalloc (sizeof *s);
			*s = *b;
			s->next = 0;
			cur = cur->next = s;
			n++;
		}
	for (me = c->methods; me; me = me->next) {
		int declared = (me->decl->spec->storage & ST_VIRTUAL) || me->decl->pure || overrides_any (c, me);
		if (me->is_ctor || me->is_static) {
			if (declared)
				error_at (me->decl->tok, "a constructor or static member function declared virtual");
			continue;
		}
		for (s = head.next; s; s = s->next)
			if (me->is_dtor ? s->is_dtor : !s->is_dtor && !s->is_ddel && same_tok (s->m->name, me->name) &&
			    same_params (s->fty, me->fty, 1, 1) && s->m->is_const == me->is_const)
				break;
		if (!s && declared) {
			s = xalloc (sizeof *s);
			s->name = me->is_dtor ? make_ident (me->decl->tok, "_dtor") :
			          make_ident (me->decl->tok, xstrndup (me->cname->loc + c->name->len + 2, me->cname->len - c->name->len - 2));
			s->fty = me->fty;
			s->is_dtor = me->is_dtor;
			s->index = n++;
			cur = cur->next = s;
		}
		if (s) {
			s->m = me;
			me->slot = s;
			me->is_virtual = 1;
			me->pure = me->decl->pure;
			// Itanium's key function: the first virtual neither pure nor inline
			if (!c->key && !me->pure && !me->inline_body && !(me->decl->spec->storage & ST_INLINE))
				c->key = me;
		}
	}
	// X2: a deleting destructor, when the destructor is virtual and the
	// class has its own operator delete: delete p then frees by the dynamic
	// class's operator delete (X__DD, made in cxx_record)
	{
		Slot *ds = 0, *dd = 0;
		for (s = head.next; s; s = s->next) {
			if (s->is_dtor)
				ds = s;
			if (s->is_ddel)
				dd = s;
		}
		if (ds && usual_delete (c, "operator delete", ds->name)) {
			Method *m = xalloc (sizeof *m);
			if (!dd) {
				dd = xalloc (sizeof *dd);
				dd->name = make_ident (ds->name, "_ddel");
				dd->fty = ds->fty;
				dd->is_ddel = 1;
				dd->index = n++;
				cur = cur->next = dd;
			}
			m->name = dd->name;
			m->owner = c;
			m->fty = ds->fty;
			m->cname = make_ident (ds->name, xformat ("%.*s__DD", c->name->len, c->name->loc));
			m->is_virtual = 1;
			dd->m = m;
			c->ddel = dd;
		}
	}
	c->slots = head.next;
	// struct X__vt's fields
	{
		Field fh = {0}, *fc = &fh;
		for (s = c->slots; s; s = s->next) {
			Field *f = xalloc (sizeof *f);
			f->name = s->name;
			f->ty = pointer_to (s->fty);
			f->bit_width = -1;
			fc = fc->next = f;
		}
		c->vt->fields = fh.next;
		layout (c->vt, 0);
		c->vt->complete = 1;
	}
}

static int n_rettypes;

static char *slot_type (Slot *s, const char *inner)
{
	Ty *f = s->fty;
	char *t;
	if (f->base && f->base->kind == T_PTR && !f->base->cname && f->base->base->kind == T_FUNC) {
		// X3: a slot returning a function pointer (sql_analyse.h's
		// tree_walk_action collect_enum ()): c4lc parses no pointer to a
		// function returning one, so the return type is a typedef of its own
		Ty *r = xalloc (sizeof *r), *g = xalloc (sizeof *g);
		char *name = xformat ("__c4x_ret%d", n_rettypes++), *text = ty_str (f->base, name);
		if (!text || !cur_top)
			error_at (s->name, "a virtual function of a type that cannot be named in C");
		append (&cur_top->pre, raw (s->name, xformat ("typedef %s;", text)));
		*r = *f->base;
		r->cname = name;
		*g = *f;
		g->base = r;
		s->fty = f = g;
	}
	t = ty_str (pointer_to (f), inner);
	if (!t)
		error_at (s->name, "a virtual function of a type that cannot be named in C");
	return t;
}

// struct X__vt { void (*Paint__iic) (struct Widget *, int, int, char); ... };
static char *vt_struct_text (Class *c)
{
	Buf b = {0};
	Slot *s;
	buf_fmt (&b, "struct %.*s__vt {", c->name->len, c->name->loc);
	for (s = c->slots; s; s = s->next)
		buf_fmt (&b, " %s;", slot_type (s, xstrndup (s->name->loc, s->name->len)));
	buf_str (&b, " };");
	return b.p;
}

// [static] const struct X__vt X__vtbl = { (type) Label__Paint__iic, ... };
static char *vtbl_text (Class *c, const char *storage)
{
	Buf b = {0};
	Slot *s;
	if (!strcmp (storage, "weak"))
		// X6: one in a program (c4lc takes the attribute before the name)
		buf_fmt (&b, "const struct %.*s__vt __attribute__((weak)) %.*s__vtbl = {", c->name->len, c->name->loc,
		         c->name->len, c->name->loc);
	else
		buf_fmt (&b, "%sconst struct %.*s__vt %.*s__vtbl = {", storage, c->name->len, c->name->loc, c->name->len, c->name->loc);
	for (s = c->slots; s; s = s->next)
		buf_fmt (&b, " (%s) %.*s,", slot_type (s, ""), s->m->pure ? 10 : s->m->cname->len,
		         s->m->pure ? "__c4x_pure" : s->m->cname->loc);
	buf_str (&b, " };");
	return b.p;
}

// ---- X2: secondary polymorphic bases: their vtables and thunks ----

// the places of X's polymorphic bases not on the primary chain, at OFF in C
// through PATH (X's own vtable pointer is counted already)
static void collect_sites (Class *c, Class *x, int off, Field **path, int np, Site ***tail, int *k)
{
	int i, j;
	for (i = 0; i < x->nbases; i++) {
		Class *b = x->bases[i];
		Field *f = x->bfield[i];
		Field *p2[16];
		if (!b->poly || !f)
			continue;
		if (np >= 15)
			error_at (c->name, "bases nested too deep");
		for (j = 0; j < np; j++)
			p2[j] = path[j];
		p2[np] = f;
		if (b != x->primary) {
			Site *s = xalloc (sizeof *s);
			s->b = b;
			s->off = off + f->offset;
			for (j = 0; j <= np; j++)
				s->path[j] = p2[j];
			s->npath = np + 1;
			s->vtbl = make_ident (c->name, xformat ("%.*s__vtbl_%d", c->name->len, c->name->loc, (*k)++));
			**tail = s;
			*tail = &s->next;
		}
		collect_sites (c, b, off + f->offset, p2, np + 1, tail, k);
	}
}

// the final overrider in C of slot SL of the base at site S: a method of a
// class on the path from C to it, C's first, and that class; or 0 (the
// base's own entry stands)
static Method *site_overrider (Class *c, Site *st, Slot *sl, Class **in)
{
	Class *x = c;
	int i = 0;
	for (;;) {
		Method *me;
		if (x == st->b)
			return 0;
		if (sl->is_ddel && x->ddel) {
			*in = x;
			return x->ddel->m;
		}
		for (me = x->methods; me; me = me->next)
			if (sl->is_dtor ? me->is_dtor : !sl->is_ddel && !me->is_dtor && !me->is_ctor && !me->is_static && sl->m &&
			    same_tok (sl->m->name, me->name) && same_params (sl->fty, me->fty, 1, 1) && sl->m->is_const == me->is_const) {
				*in = x;
				return me;
			}
		if (i >= st->npath)
			return 0;
		// on to the base the path goes through
		{
			int j;
			Class *next = 0;
			for (j = 0; j < x->nbases; j++)
				if (x->bfield[j] == st->path[i])
					next = x->bases[j];
			if (!next)
				return 0;
			x = next;
			i++;
		}
	}
}

static Token *thunks_made[512];
static int n_thunks;

// a thunk to M (of class X, B's subobject at OFF in it), for slot SL:
// static RET M__thnOFF (struct R *p, A1 a1, ...) { return M ((struct X *)
// ((char *) p - OFF), a1, ...); }, once in the unit, after the class (POST)
static Token *thunk (Method *m, Class *x, int off, Slot *sl, Node *post_of)
{
	Token *name = make_ident (m->cname, xformat ("%.*s__thn%d", m->cname->len, m->cname->loc, off));
	Buf ps = {0}, as = {0};
	Ty *f = sl->fty;
	char *head;
	int i;
	for (i = 0; i < n_thunks; i++)
		if (same_tok (thunks_made[i], name))
			return name;
	if (f->variadic)
		error_at (m->cname, "a thunk to a variadic function is not supported");
	buf_str (&ps, ty_str (f->params[0], "p"));
	for (i = 1; i < f->nparams; i++) {
		char *an = xformat ("a%d", i);
		buf_fmt (&ps, ", %s", ty_str (f->params[i], an));
		buf_fmt (&as, ", %s", an);
	}
	head = ty_str (f->base, xformat ("%.*s (%s)", name->len, name->loc, ps.p));
	if (!head)
		error_at (m->cname, "a thunk of a type C cannot name");
	append (&post_of->post, raw (m->cname, xformat ("static %s { %s%.*s ((struct %.*s *) ((char *) p - %d)%s); }", head,
	        f->base->kind == T_VOID ? "" : "return ", m->cname->len, m->cname->loc, x->name->len, x->name->loc, off,
	        as.p ? as.p : "")));
	if (n_thunks < 512)
		thunks_made[n_thunks++] = name;
	return name;
}

// the secondary vtables' texts, [static] const struct B__vt C__vtbl_N = {...};
// (STORAGE), their thunks before them in POST_OF's post
static char *site_vtbls (Class *c, const char *storage, int define, Node *post_of)
{
	Buf b = {0};
	Site *st;
	buf_add (&b, "", 0);
	for (st = c->sites; st; st = st->next) {
		Slot *sl;
		if (!define) {
			buf_fmt (&b, " extern const struct %.*s__vt %.*s;", st->b->name->len, st->b->name->loc, st->vtbl->len, st->vtbl->loc);
			continue;
		}
		buf_fmt (&b, " %sconst struct %.*s__vt %.*s = {", storage, st->b->name->len, st->b->name->loc, st->vtbl->len,
		         st->vtbl->loc);
		for (sl = st->b->slots; sl; sl = sl->next) {
			Class *in = 0;
			Method *o = site_overrider (c, st, sl, &in);
			Token *e;
			if (o)
				e = thunk (o, in, base_offset (in, st->b), sl, post_of);
			else
				e = sl->m->pure ? make_ident (st->vtbl, "__c4x_pure") : sl->m->cname;
			buf_fmt (&b, " (%s) %.*s,", slot_type (sl, ""), e->len, e->loc);
		}
		buf_str (&b, " };");
	}
	return b.p;
}

// the statements that set the secondary vtable pointers: this->_b1._vp =
// (const struct R__vt *) &C__vtbl_N
static Node *set_sites (Class *c, Token *at)
{
	Node head = {0}, *cur = &head;
	Site *st;
	for (st = c->sites; st; st = st->next) {
		Node *m = mk_this (at), *v, *asg, *vp;
		int i;
		for (i = 0; i < st->npath; i++) {
			Node *mem = mk (ND_MEMBER, at);
			mem->lhs = m;
			mem->op = make_ident (at, i ? "." : "->");
			mem->name = st->path[i]->name;
			member (mem);
			m = mem;
		}
		vp = mk (ND_MEMBER, at);
		vp->lhs = m;
		vp->op = make_ident (at, ".");
		vp->name = make_ident (at, "_vp");
		member (vp);
		v = mk_ident (at, xstrndup (st->vtbl->loc, st->vtbl->len));
		v->ty = qualified (st->b->vt, Q_CONST);
		v->lvalue = 1;
		take_address (v);
		tcast (v, unqualified (vp->ty));
		asg = mk (ND_ASSIGN, at);
		asg->op = make_ident (at, "=");
		asg->lhs = vp;
		asg->rhs = v;
		asg->ty = unqualified (vp->ty);
		cur = cur->next = mk_stmt (asg);
	}
	return head.next;
}

// this->_vp = (const struct Root__vt *) &X__vtbl
static Node *set_vp (Class *c, Token *at)
{
	Node *lhs = mk (ND_MEMBER, at), *v = mk_ident (at, xformat ("%.*s__vtbl", c->name->len, c->name->loc)), *asg;
	lhs->lhs = mk_this (at);
	lhs->op = make_ident (at, "->");
	lhs->name = make_ident (at, "_vp");
	expr (lhs);
	v->ty = qualified (c->vt, Q_CONST);
	v->lvalue = 1;
	take_address (v);
	if (c != c->root)
		tcast (v, unqualified (lhs->ty));
	asg = mk (ND_ASSIGN, at);
	asg->op = make_ident (at, "=");
	asg->lhs = lhs;
	asg->rhs = v;
	asg->ty = unqualified (lhs->ty);
	return mk_stmt (asg);
}

// a member function's prototype, in OUT; its name in C, and the class's
// symbol for it
static void method_proto (Class *c, Method *me, Node **out, int storage)
{
	Decl *x = lowered (c, me, me->decl, storage);
	Node *n = mk (ND_DECL, me->decl->tok);
	Sym *y;
	Method *o;
	me->fty = decl_type (x->spec, x->type);
	for (o = c->methods; o != me; o = o->next)
		if (o->is_ctor == me->is_ctor && o->is_dtor == me->is_dtor && (me->is_ctor || same_tok (o->name, me->name)) &&
		    same_params (o->fty, me->fty, !o->is_static, !me->is_static) && o->is_const == me->is_const)
			error_at (me->decl->tok, "a member function declared twice");
	// its name in C: X__name__codes, X__C__codes, X__D (plan section 3.4),
	// and a const one's with K after (X2)
	if (!me->is_dtor)
		me->cname = mangled (me->decl->tok, xstrndup (me->cname->loc, me->cname->len), me->fty, !me->is_static);
	if (me->is_const)
		me->cname = make_ident (me->cname, xformat ("%.*sK", me->cname->len, me->cname->loc));
	x->name = cname_tok (x->name, me->cname);
	declaration (x, 1);
	// constructors and destructors are found as the class's (method_set,
	// c->dtor); under the class's name they would hide the class
	if (!me->is_ctor && !me->is_dtor) {
		y = add_sym (c->scope, me->name, S_METHOD, me->fty);
		y->m = me;
	}
	n->decl = x;
	append (out, n);
}

// X3: a type defined in class C's body (with a member or alone): its tag
// where the class is (OUTER), as Watcom-era code and friends outside take
// it, and in the class's scope, so that the class finds its own first;
// when the name is taken where the class is (Item::Type and Statement's),
// C names it Class__name
static Ty *nested_spec (Class *c, Spec *ms, Scope *outer)
{
	Token *orig = ms->tag;
	Scope *in_class = sc;
	Ty *nt;
	if (ms->rty || !orig || !ms->has_body || ms->kind == SP_WORDS)
		return spec_type (ms);
	sc = outer;
	if (find_tag (orig, 1) && c->name)
		ms->tag = make_ident (orig, xformat ("%.*s__%.*s", c->name->len, c->name->loc, orig->len, orig->loc));
	nt = spec_type (ms);
	sc = c->scope;
	add_tag (orig, nt->def ? nt->def : nt);
	sc = in_class;
	return nt;
}

static void cxx_record (Spec *sp, Ty *rec, int pack)
{
	Class *c = xalloc (sizeof *c);
	Field head = {0}, *cur = &head, *f;
	Decl kh = {0}, *kc = &kh, *m, *next;
	Method *me;
	Class *saved_owner;
	Scope *saved_where, *outer;
	int has_virtual = 0;
	Node **local;
	c->name = sp->tag;
	c->rec = rec;
	rec->cls = c;
	c->scope = xalloc (sizeof (Scope));
	c->scope->up = sc;
	c->scope->is_class = 1;
	if (sp->bases)
		base_class (c, sp->bases);
	for (m = sp->members; m; m = m->next)
		if (!m->is_pragma && m->spec && m->type && m->type->kind == TY_FUNC && ((m->spec->storage & ST_VIRTUAL) || m->pure))
			has_virtual = 1;
	{
		// the primary base: the first polymorphic one, whose vtable pointer
		// is the class's (X2)
		int i;
		for (i = 0; i < c->nbases && !c->primary; i++)
			if (c->bases[i]->poly)
				c->primary = c->bases[i];

	}
	c->poly = has_virtual || c->primary;
	if (c->poly) {
		if (!c->name || !cur_top)
			error_at (sp->tok, "an unnamed class with virtual functions is not supported");
		c->root = c->primary ? c->primary->root : c;
		c->vt = new_ty (T_STRUCT, -1, 1);
		c->vt->def = c->vt;
		c->vt->tag = make_ident (sp->tok, xformat ("%.*s__vt", c->name->len, c->name->loc));
		append (&cur_top->pre, raw (sp->tok, xformat ("struct %.*s__vt;", c->name->len, c->name->loc)));
	}
	if (c->root == c) {
		// const struct X__vt *_vp, first
		Spec *s = xalloc (sizeof *s);
		s->kind = SP_STRUCT;
		s->tag = c->vt->tag;
		s->qual = Q_CONST;
		s->tok = sp->tok;
		s->rty = c->vt;
		kc = kc->next = hidden_member (s, ptr_type (&sema_base), "_vp", sp->tok, pointer_to (qualified (c->vt, Q_CONST)), &cur);
	}
	{
		// the bases (X2): the primary first, as _b; then the others in their
		// order, _b (the first, without a primary) or _bN; an empty base, as
		// Itanium's, takes no room and has no member
		int i, pass;
		for (pass = 0; pass < 2; pass++)
			for (i = 0; i < c->nbases; i++) {
				Class *b = c->bases[i];
				Spec *s;
				if ((pass == 0) != (b == c->primary) || b->empty)
					continue;
				s = class_spec (b, sp->tok);
				s->rty = b->rec;
				kc = kc->next = hidden_member (s, &sema_base, c->base ? xformat ("_b%d", i) : "_b", sp->tok, b->rec, &cur);
				c->bfield[i] = cur;
				if (!c->base)
					c->base = b;
			}
	}
	saved_owner = enum_owner;
	saved_where = enum_where;
	enum_owner = c;
	enum_where = sc;
	// X3: the members typed in the class's scope, so that its own nested
	// types are found before another class's of the same name
	outer = sc;
	sc = c->scope;
	for (m = sp->members; m; m = next) {
		Spec *ms = m->spec;
		next = m->next;
		m->next = 0;
		if (m->is_pragma) {
			pragma (m->tok);
			kc = kc->next = m;
			continue;
		}
		// X1: a member template, kept for its instantiation (not yet), and
		// `using Base::name`, whose name is the class's already (no access
		// checks)
		if (m->tmpl && m->tmpl->kind == TM_FUNC) {
			// X2b: a member function template, instantiated where it is called
			Sym *y = add_sym (c->scope, m->tmpl->name, S_TMPL, ty_void);
			y->ti = xalloc (sizeof (TmplInfo));
			y->ti->tm = y->ti->decl = m->tmpl;
			y->ti->is_func = 1;
			y->ti->owner = c;
			continue;
		}
		if (m->tmpl || m->is_using)
			continue;
		if (!m->name && !m->width && m->type == 0) {
			if ((ms->kind == SP_STRUCT || ms->kind == SP_UNION) && !ms->tag && ms->has_body) {
				// an anonymous struct or union: named, as c4lc has none
				m->name = make_ident (m->tok, xformat ("_u%d", c->anon++));
				f = xalloc (sizeof *f);
				f->name = m->name;
				f->anon = 1;
				f->bit_width = -1;
				f->ty = m->rty = spec_type (ms);
				cur = cur->next = f;
				kc = kc->next = m;
			} else {
				// a nested type: where the class is; names in its member
				// functions found in the class too (X2b: Geometry's
				// ci_collection in Geometry::Class_info's constructor)
				Ty *nt = nested_spec (c, ms, outer);
				Class *nc;
				nc = class_of (nt);
				if (nc && nc != c && nc->scope->up == outer)
					nc->scope->up = c->scope;
				hoist (m);
			}
			continue;
		}
		if (ms->storage & ST_TYPEDEF) {
			Decl *x = xalloc (sizeof *x);
			*x = *m;
			x->next = 0;
			sc = outer;
			declaration (x, 0);
			sc = c->scope;
			hoist (x);
			continue;
		}
		if (m->type && m->type->kind == TY_FUNC) {
			if (!c->name)
				error_at (m->tok, "member functions in a class without a name");
			new_method (c, m, m->is_ctor, m->is_dtor, (ms->storage & ST_STATIC) != 0);
			continue;
		}
		if (ms->storage & ST_STATIC) {
			// a static data member: the global Class__name
			Ty *t;
			nested_spec (c, ms, outer);
			t = decl_type (ms, m->type);
			Sym *y = add_sym (c->scope, m->name, S_SVAR, t);
			Node *n = mk (ND_DECL, m->tok);
			Decl *x = xalloc (sizeof *x);
			Spec *s = xalloc (sizeof *s);
			if (!c->name || !cur_top)
				error_at (m->tok, "static members in a class without a name, or in a function");
			y->cname = make_ident (m->name, xformat ("%.*s__%.*s", c->name->len, c->name->loc, m->name->len, m->name->loc));
			*x = *m;
			*s = *ms;
			x->spec = s;
			x->first_of_spec = 1;
			x->name = y->cname;
			if (m->init) {
				// static const int N = 5: in each unit
				s->storage = ST_STATIC;
				initializer (m->init, t);
				if ((t->qual & Q_CONST) && is_integer (t) && !m->init->is_list && m->init->expr->is_const) {
					y->has_val = 1;
					y->val = truncate (m->init->expr->val, t);
				}
			} else
				s->storage = ST_EXTERN;
			x->rty = t;
			n->decl = x;
			append (&cur_top->post, n);
			continue;
		}
		f = xalloc (sizeof *f);
		f->name = m->name;
		f->bit_width = m->width ? (int)const_value (m->width) : -1;
		nested_spec (c, ms, outer);	// struct X { ... } x; (X3)
		f->ty = m->rty = decl_type (ms, m->type);
		if (has_memptr (f->ty))
			lower_memptr_decl (m);	// X2
		cur = cur->next = f;
		kc = kc->next = m;
	}
	sc = outer;
	enum_owner = saved_owner;
	enum_where = saved_where;
	if (!head.next && sp->kind == SP_STRUCT && sp->tag) {
		// a class with no data is one byte in C++ (and an empty struct none
		// in GNU C): Blood's CFX and CCheatMgr, g++'s size
		Spec *s = xalloc (sizeof *s);
		s->tok = sp->tok;
		s->words = xalloc (sizeof (Token *));
		s->words[0] = make_ident (sp->tok, "char");
		s->nwords = 1;
		s->rty = ty_char;
		kc = kc->next = hidden_member (s, &sema_base, "_e", sp->tok, ty_char, &cur);
		c->empty = !c->poly;	// as a base, it takes no room (X2)
	}
	// the data members are the struct; each declaration group printed from
	// the first that is left
	sp->members = kh.next;
	{
		Decl *prev = 0;
		for (m = sp->members; m; m = m->next) {
			if (m->is_pragma)
				continue;
			m->first_of_spec = !prev || prev->spec != m->spec;
			prev = m;
		}
	}
	rec->fields = head.next;
	layout (rec, has_attr (sp->tag_attrs, "packed") || has_attr (sp->tag_attrs, "__packed__") ? 1 : pack);
	if (pending)
		complete_pending (rec);
	{
		int al = attr_aligned (sp->tag_attrs);
		if (attr_aligned (sp->attrs) > al)
			al = attr_aligned (sp->attrs);
		if (al > rec->align) {
			rec->align = al;
			rec->size = (rec->size + al - 1) / al * al;
		}
	}
	add_fields (c, rec);
	for (f = rec->fields; f; f = f->next) {
		if (f->ty->kind == T_ARRAY && (needs (f->ty, 0) || needs (f->ty, 1)) &&
		    (f->ty->base->kind == T_ARRAY || f->ty->len < 1 || f->ty->len > 64))
			error_at (f->name ? f->name : sp->tok, "arrays of objects with constructors or destructors are supported of one dimension, 1 to 64 long");
		if (needs (f->ty, 0))
			c->needs_ctor = 1;
		if (needs (f->ty, 1))
			c->needs_dtor = 1;
	}
	{
		// an empty base has no member, but may have a constructor or
		// destructor (Sql_alloc's), which the class's calls (X2)
		int i;
		for (i = 0; i < c->nbases; i++) {
			if (c->bases[i]->needs_ctor)
				c->needs_ctor = 1;
			if (c->bases[i]->needs_dtor)
				c->needs_dtor = 1;
		}
	}
	if (c->ctor || c->poly)
		c->needs_ctor = 1;	// a polymorphic class's sets _vp
	if (c->dtor)
		c->needs_dtor = 1;
	if (c->needs_ctor && !c->ctor)
		implied (c, 0, sp->tok);
	if (c->needs_dtor && !c->dtor)
		implied (c, 1, sp->tok);
	local = cur_top ? &cur_top->post : 0;
	if (c->methods && !cur_top)
		error_at (sp->tok, "a local class with member functions is not supported");
	c->local = in_function;
	if (c->methods && in_function) {
		// X2b: a local class with member functions (sql_insert.cc's MY_HOOKS):
		// its struct, prototypes and vtable before the function, at file
		// scope; its bodies after it. It can use the function's types, but
		// not its variables, so it means the same there.
		Node *d = mk (ND_DECL, sp->tok);
		Decl *x = xalloc (sizeof *x);
		Spec *s2 = xalloc (sizeof *s2);
		Tag *tg;
		if (!c->name)
			error_at (sp->tok, "an unnamed local class with member functions is not supported");
		for (tg = file_scope->tags; tg; tg = tg->next)
			if (same_tok (tg->name, c->name))
				error_at (sp->tok, "a local class named as a class at file scope, or in another function, is not supported");
		*s2 = *sp;
		x->spec = s2;
		x->tok = sp->tok;
		x->first_of_spec = 1;
		d->decl = x;
		append (&cur_top->pre, d);
		sp->hoisted = 1;
		local = &cur_top->pre;
	}
	// prototypes for all, then the bodies written in the class
	// in the class's scope, as its members are (X3)
	sc = c->scope;
	for (me = c->methods; me; me = me->next)
		method_proto (c, me, local, me->inline_body ? once_storage (c) : 0);
	sc = outer;
	if (c->poly) {
		// the vtable's type; the vtable here, static, when no function is
		// its key, or else declared, and defined with the key function
		// (funcdef)
		Slot *s;
		vtable_slots (c);
		if (c->ddel) {
			// static void X__DD (struct Root *p) { Owner__D ((struct Owner *) p);
			// X__op_delete__Pvj ((void *) p, sizeof (struct X)); }
			Slot *ds;
			Method *od = usual_delete (c, "operator delete", sp->tok);
			char *param = ty_str (c->ddel->fty->params[0], "p");
			for (ds = c->slots; ds && !ds->is_dtor; ds = ds->next)
				;
			append (local, raw (sp->tok, xformat ("static void %.*s (%s) { %.*s ((struct %.*s *) p); %.*s ((void *) p%s); }",
			        c->ddel->m->cname->len, c->ddel->m->cname->loc, param, ds->m->cname->len, ds->m->cname->loc,
			        ds->m->owner->name->len, ds->m->owner->name->loc, od->cname->len, od->cname->loc,
			        od->fty->nparams == 2 ? xformat (", sizeof (struct %.*s)", c->name->len, c->name->loc) : "")));
		}
		append (local, raw (sp->tok, vt_struct_text (c)));
		for (s = c->slots; s; s = s->next)
			if (s->m->pure)
				rt_decls (sp->tok);
		{
			// X2: the secondary polymorphic bases' places and vtables
			Site **tail = &c->sites;
			Field *path[16];
			int k = 0;
			collect_sites (c, c, 0, path, 0, &tail, &k);
			if (c->sites)
				rt_decls (sp->tok);
		}
		append (local, raw (sp->tok, c->key ? xformat ("extern const struct %.*s__vt %.*s__vtbl;", c->name->len,
		                                                        c->name->loc, c->name->len, c->name->loc) :
		                                               vtbl_text (c, once_storage (c) == ST_WEAK ? "weak" : "static ")));
		if (c->sites) {
			char *t = site_vtbls (c, c->key ? "" : "static ", !c->key, cur_top);
			append (local, raw (sp->tok, t));
		}
	}
	for (me = c->methods; me; me = me->next) {
		Node *n;
		if (!me->inline_body)
			continue;
		n = mk (ND_FUNCDEF, me->decl->tok);
		sc = c->scope;	// its types as the class's (X3)
		n->decl = lowered (c, me, me->decl, once_storage (c));
		n->body = me->decl->body;
		function_body (n, c, me);
		sc = outer;
		if (me->deleted)
			continue;	// not usable: its prototype only (X2b)
		append (&cur_top->post, n);
	}
}

static Ty *record (Spec *sp)
{
	Ty *rec = 0;
	int kind = sp->kind == SP_STRUCT ? T_STRUCT : sp->kind == SP_UNION ? T_UNION : T_ENUM;
	if (sp->tag) {
		Tag *tg = sp->has_body ? find_tag (sp->tag, 1) : find_tag (sp->tag, 0);
		if (tg && tg->ty->kind == kind && !(sp->has_body && tg->ty->complete))
			rec = tg->ty;
	}
	if (!rec) {
		rec = new_ty (kind, kind == T_ENUM ? 4 : -1, kind == T_ENUM ? 4 : 1);
		rec->def = rec;
		rec->tag = sp->tag;
		if (kind == T_ENUM)
			rec->complete = 1;
		if (sp->tag) {
			// C++: struct X named first in a class's member, without its
			// body, is declared where the class is, not in the class
			// (X3: TABLE_LIST's struct st_nested_join *nested_join)
			Scope *saved = sc;
			if (opt_cplusplus && !sp->has_body)
				while (sc->is_class && sc->up)
					sc = sc->up;
			add_tag (sp->tag, rec);
			if (opt_cplusplus && !sp->has_body && kind != T_ENUM && cur_top && sc == file_scope && saved != sc)
				append (&cur_top->pre, raw (sp->tok, xformat ("%s %.*s;", kind == T_UNION ? "union" : "struct",
				                                              sp->tag->len, sp->tag->loc)));
			sc = saved;
		}
		if (opt_cplusplus && sp->tag && !sp->has_body && kind != T_ENUM && cur_top && sc == file_scope)
			// X3: struct X named first without its body (a friend's
			// parameter, opt_range.h's st_table_ref): declared before, as
			// C++ has it at file scope and C would scope it to the prototype
			append (&cur_top->pre, raw (sp->tok, xformat ("%s %.*s;", kind == T_UNION ? "union" : "struct",
			                                              sp->tag->len, sp->tag->loc)));
	}
	if (opt_cplusplus && sp->tag && rec->tag && !same_tok (sp->tag, rec->tag))
		sp->tag = rec->tag;	// X3: a nested type C names Class__name
	if (!sp->has_body)
		return rec;
	if (kind == T_ENUM) {
		Enumer *e;
		long long v = 0, lo = 0, hi = 0;
		int neg = 0;
		for (e = sp->enumers; e; e = e->next) {
			Sym *y;
			if (e->value)
				v = const_value (e->value);
			if (opt_cplusplus && enum_owner) {
				// X2: a class's enum: its enumerators in the class's scope, and
				// where the class is under their own names, as Watcom-era code
				// takes them, unless the name is taken there (Alter_drop's
				// KEY against the typedef KEY, or another class's enumerator,
				// as each Rows_log_event's TYPE_CODE): then C names it Class__name
				Scope *ws = enum_where ? enum_where : sc;
				Sym *z = find_in (ws, e->name);
				y = add_sym (enum_owner->scope, e->name, S_ENUMC, rec);
				y->val = v;
				if (z) {
					y->cname = make_ident (e->name, xformat ("%.*s__%.*s", enum_owner->name->len, enum_owner->name->loc,
					                                         e->name->len, e->name->loc));
					e->name = y->cname;
				} else {
					y = add_sym (ws, e->name, S_ENUMC, rec);
					y->val = v;
				}
			} else
				y = add_sym (sc, e->name, S_ENUMC, opt_cplusplus ? rec : ty_int);
			y->val = v;
			e->val = v;
			if (v < 0)
				neg = 1;
			if (e == sp->enumers || v < lo)
				lo = v;
			if (e == sp->enumers || v > hi)
				hi = v;
			v++;
		}
		rec->is_unsigned_enum = !neg;
		if (opt_short_enums) {
			// gcc -fshort-enums (Watcom's enums): the smallest type that holds
			// the values, unsigned when none is negative
			int s = !neg ? (hi <= 255 ? 1 : hi <= 65535 ? 2 : 4)
			             : (lo >= -128 && hi <= 127 ? 1 : lo >= -32768 && hi <= 32767 ? 2 : 4);
			rec->size = rec->align = s;
		}
		return rec;
	}
	if (opt_cplusplus) {
		cxx_record (sp, rec, pack_cur);
		return rec;
	}
	{
		Field head = {0}, *cur = &head;
		Decl *m;
		int pack = (has_attr (sp->tag_attrs, "packed") || has_attr (sp->tag_attrs, "__packed__")) ? 1 : pack_cur;
		for (m = sp->members; m; m = m->next) {
			Field *f;
			if (m->is_pragma) {
				pragma (m->tok);
				continue;
			}
			f = xalloc (sizeof *f);
			f->name = m->name;
			f->bit_width = m->width ? (int)const_value (m->width) : -1;
			if (!m->name && !m->width && m->type == 0)
				f->ty = spec_type (m->spec);
			else
				f->ty = decl_type (m->spec, m->type);
			m->rty = f->ty;
			if (has_attr (m->attrs, "packed") || has_attr (m->attrs, "__packed__"))
				f->ty = f->ty;	// a packed member: rare here; not modelled
			cur = cur->next = f;
		}
		rec->fields = head.next;
		layout (rec, pack);
		{
			int al = attr_aligned (sp->tag_attrs);
			if (attr_aligned (sp->attrs) > al)
				al = attr_aligned (sp->attrs);
			if (al > rec->align) {
				rec->align = al;
				rec->size = (rec->size + al - 1) / al * al;
			}
		}
	}
	return rec;
}

static Ty *spec_type (Spec *sp)
{
	Ty *t = 0;
	if (sp->rty)
		return sp->rty;
	if (sp->kind == SP_TYPEOF) {
		if (sp->typeof_type)
			t = type_name_type (sp->typeof_type);
		else {
			expr (sp->typeof_expr);
			t = sp->typeof_expr->ty;
		}
	} else if (sp->kind != SP_WORDS)
		t = record (sp);
	else if (sp->has_targs) {
		// X<args>: the instantiation, which C names by its tag
		Sym *y = find_sym (sp->words[0]);
		if (!y || y->kind != S_TMPL || !y->ti || y->ti->is_func)
			error_at (sp->words[0], "'%.*s' is not a class template", sp->words[0]->len, sp->words[0]->loc);
		t = instantiate_class (y, sp->targs, sp->words[0]);
		// a words array of its own: copies of the Spec share the old one
		{
			Token **w = xalloc (sizeof (Token *));
			w[0] = cname_tok (sp->words[0], t->def->tag);
			sp->words = w;
			sp->nwords = 1;
		}
		sp->has_targs = 0;
		sp->targs = 0;
		sp->kw = t->kind == T_UNION ? "union" : "struct";
	}
	else if (sp->is_typedef_name) {
		Sym *y = 0;
		if (opt_cplusplus && sp->nested_in) {
			// X::Inner: X's own first (X3: Statement::Pos, not Item::Pos)
			Sym *q = find_sym (sp->nested_in);
			Class *k = q && q->kind == S_TYPEDEF ? class_of (q->ty) : 0;
			if (k)
				y = find_in (k->scope, sp->words[0]);
			if (y && y->kind != S_TYPEDEF)
				y = 0;
		}
		if (!y)
			y = find_sym (sp->words[0]);
		if (!y || y->kind != S_TYPEDEF)
			error_at (sp->words[0], "not a type");
		t = y->ty;
		if (y->expand)
			sp->expand = 1;
		if (y->is_tagname) {
			sp->kw = t->kind == T_ENUM ? "enum" : t->kind == T_UNION ? "union" : "struct";
			if (t->def && t->def->tag && !same_tok (t->def->tag, sp->words[0])) {
				// X3: a nested type C names Class__name; its own words
				Token **w = xalloc (sp->nwords * sizeof *w);
				memcpy (w, sp->words, sp->nwords * sizeof *w);
				w[0] = cname_tok (sp->words[0], t->def->tag);
				sp->words = w;
			}
		}
	} else
		t = arith_type (sp);
	t = qualified (t, sp->qual & (Q_CONST | Q_VOLATILE));
	sp->rty = t;
	return t;
}

static Ty *adjust_param (Ty *t)
{
	if (t->kind == T_ARRAY)
		return pointer_to (t->base);
	if (t->kind == T_FUNC)
		return pointer_to (t);
	return t;
}

static Ty *chain (Spec *sp, Type *t)
{
	if (!t || t->kind == TY_BASE)
		return spec_type (sp);
	if (t->kind == TY_PTR)
		return qualified (pointer_to (chain (sp, t->base)), t->qual & (Q_CONST | Q_VOLATILE));
	if (t->kind == TY_REF)
		return ref_to (chain (sp, t->base));
	if (t->kind == TY_MEMPTR) {
		// X::*, of X declared, complete or not yet (item.h's Item_processor)
		Sym *y = find_sym (t->cls);
		if (!y || y->kind != S_TYPEDEF || (y->ty->kind != T_STRUCT && y->ty->kind != T_UNION))
			error_at (t->cls, "'%.*s' is not a class", t->cls->len, t->cls->loc);
		return qualified (memptr_to (chain (sp, t->base), y->ty->def), t->qual & (Q_CONST | Q_VOLATILE));
	}
	if (t->kind == TY_ARRAY) {
		int len = t->len ? (int)const_value (t->len) : -1;
		return array_of (chain (sp, t->base), len);
	}
	{
		Ty *f = func_type (chain (sp, t->base));
		Decl *p;
		int n = 0;
		f->variadic = t->variadic;
		f->oldstyle = t->oldstyle;
		if (!t->oldstyle) {
			for (p = t->params; p; p = p->next)
				n++;
			f->params = xalloc (sizeof (Ty *) * (n + 1));
			f->nparams = n;
			n = 0;
			for (p = t->params; p; p = p->next) {
				p->rty = p->real_ty ? p->real_ty : adjust_param (decl_type (p->spec, p->type));
				if (opt_cplusplus && has_memptr (p->rty) && !p->real_ty)
					lower_memptr_decl (p);	// X2
				if (p->init) {
					// C++: a default argument
					if (!f->defaults)
						f->defaults = xalloc (sizeof (Node *) * (f->nparams + 1));
					expr (p->init->expr);
					f->defaults[n] = p->init->expr;
				}
				f->params[n++] = unqualified (p->rty);
			}
		}
		return f;
	}
}

static Ty *decl_type (Spec *sp, Type *t)
{
	return chain (sp, t);
}

// C++: a function's declaration: another of its overloads, or the same one
// again; named in C by its mangled name, unless its linkage is C
static void cxx_function (Decl *d, Ty *t)
{
	Sym *y, *same = 0;
	int clink = d->cname_done || d->spec->extern_c || equal (d->name, "main");
	// C++'s inline is a definition in each unit that has it; C99's (not
	// extern) is no definition at all: static
	if ((d->spec->storage & ST_INLINE) && !(d->spec->storage & ST_EXTERN) && !d->cname_done)
		d->spec->storage = (d->spec->storage & ~ST_INLINE) |
		                   ((d->spec->storage & ST_STATIC) || in_function ? ST_STATIC : once_storage (0));
	for (y = sc->syms; y; y = y->next)
		if (same_tok (y->name, d->name) && y->kind == S_FUNC) {
			if (same_params (y->ty, t, 0, 0)) {
				same = y;
				break;
			}
			if (clink && y->c_link) {
				// a C function has one name: declared again with other
				// parameters (MySQL's stpcpy (char *, const char *)
				// against C4IX's libc.h (char *, char *)), it is the one
				// function, of its first type; the later declaration is
				// left out of the C (X2)
				d->name = cname_tok (d->name, y->cname ? y->cname : y->name);
				d->rty = y->ty;
				d->omit = 1;
				return;
			}
		}
	if (same) {
		// default arguments add up over the declarations (Blood's header
		// has them, its definition not)
		Ty *o = same->ty;
		int i;
		if (o->defaults && !t->defaults)
			t->defaults = o->defaults;
		else if (o->defaults)
			for (i = 0; i < t->nparams && i < o->nparams; i++)
				if (!t->defaults[i])
					t->defaults[i] = o->defaults[i];
		same->ty = t;
		y = same;
	} else {
		y = add_sym (sc, d->name, S_FUNC, t);
		y->c_link = clink;
		if (!clink)
			y->cname = mangled (d->name, c_name (d->name), t, 0);
	}
	if (y->cname)
		d->name = cname_tok (d->name, y->cname);
	d->rty = t;
}

// C++: is an object of type T const (a const integer, or an array of
// const), which at file scope has internal linkage?
static int const_object (Ty *t)
{
	while (t->kind == T_ARRAY)
		t = t->base;
	return (t->qual & Q_CONST) && t->kind != T_FUNC;
}

// C: is N a constant expression an object of static storage may be
// initialized with (arithmetic, or an address)?
static int addr_const (Node *n);

static int c_const (Node *n)
{
	if (n->is_const && !n->unsure)
		return 1;
	if (n->pmf_init)
		return 1;	// a constant initializer, as emit writes it (X2b)
	switch (n->kind) {
	case ND_NUM: case ND_CHAR: case ND_STR: case ND_SIZEOF_TYPE: case ND_SIZEOF_EXPR:
		return 1;
	case ND_IDENT:
		return n->ty && (n->ty->kind == T_ARRAY || n->ty->kind == T_FUNC);
	case ND_PREFIX:
		if (equal (n->op, "&"))
			return addr_const (n->lhs);
		if (equal (n->op, "*") || equal (n->op, "++") || equal (n->op, "--"))
			return 0;
		return c_const (n->lhs);
	case ND_CAST:
		return c_const (n->lhs);
	case ND_BINARY:
		return c_const (n->lhs) && c_const (n->rhs);
	case ND_COND:
		return c_const (n->cond) && c_const (n->then) && c_const (n->els);
	}
	return 0;
}

static int addr_const (Node *n)
{
	switch (n->kind) {
	case ND_IDENT: case ND_STR: case ND_COMPLIT:
		return 1;
	case ND_MEMBER:
		return equal (n->op, ".") ? addr_const (n->lhs) : c_const (n->lhs);
	case ND_INDEX:
		return (addr_const (n->lhs) || c_const (n->lhs)) && c_const (n->rhs);
	case ND_PREFIX:
		return equal (n->op, "*") && c_const (n->lhs);
	}
	return 0;
}

static int list_const (Init *in)
{
	InitItem *it;
	if (!in->is_list)
		return c_const (in->expr);
	for (it = in->items; it; it = it->next)
		if (!list_const (it->init))
			return 0;
	return 1;
}

// C++: a global initialized by what C cannot initialize it with (another
// global's value, a call): assigned in the unit's initializer
static void dynamic_init (Decl *d, Ty *t, int top)
{
	Node *lhs, *asg;
	if (list_const (d->init))
		return;
	if (!top)
		error_at (d->name, "a static local initialized at run time is not supported");
	if (t->kind == T_REF || (d->init->is_list && ((t->kind != T_STRUCT && t->kind != T_UNION) || !ty_str (t, ""))))
		error_at (d->name, "a global initialized at run time by a list (of other than a struct), or a reference, is not supported");
	if (d->spec->qual & Q_CONST)
		d->spec->qual &= ~Q_CONST;	// C would refuse the assignment
	lhs = mk (ND_IDENT, make_ident (d->name, xstrndup (d->name->loc, d->name->len)));
	lhs->ty = unqualified (t);
	lhs->lvalue = 1;
	asg = mk (ND_ASSIGN, d->name);
	asg->op = make_ident (d->name, "=");
	asg->lhs = lhs;
	if (d->init->is_list) {
		// AISTATE batBite = { 7, nBiteClient, ... }: batBite = (AISTATE) { ... }
		Node *c = mk (ND_COMPLIT, d->name);
		c->initz = d->init;
		c->ty = lhs->ty;
		c->lvalue = 1;
		asg->rhs = c;
	} else
		asg->rhs = d->init->expr;
	asg->ty = lhs->ty;
	asg = mk_stmt (asg);
	*init_tail = asg;
	init_tail = &asg->next;
	d->init = 0;
}

// &VAR[I]
static Node *elem_addr (Token *var, int i, Token *at)
{
	Node *n = mk (ND_INDEX, at);
	n->lhs = mk_ident (at, xstrndup (var->loc, var->len));
	n->rhs = num_node (at, i);
	expr (n);
	take_address (n);
	return n;
}

// C++: an object of a class with a constructor or destructor: the call to
// construct it (after its declaration, or in the unit's initializer), and
// its destruction at the end of its scope (or the unit's finalizer)
static void class_object (Decl *d, Ty *t, int top)
{
	Class *c = class_of (t);
	int global = top || (d->spec->storage & ST_STATIC);
	if (t->kind == T_ARRAY && (needs (t, 0) || needs (t, 1))) {
		// a global array of objects: each built by its default constructor
		// in the unit's initializer, and destroyed, last first, after main
		Class *k = class_of (t->base);
		int i;
		if (!top && !global && k && t->len > 0 && t->len <= 64 && !d->init && !d->has_args) {
			// a local array of objects (X2): built after its declaration,
			// element by element, and destroyed at its scope's end, the last
			// first
			Node *all = 0;
			for (i = 0; i < t->len; i++) {
				if (k->needs_ctor) {
					Node *call = ctor_call (k, elem_addr (d->name, i, d->tok), 0, d->tok, 0)->lhs;
					if (all) {
						Node *cm = mk (ND_COMMA, d->tok);
						cm->lhs = all;
						cm->rhs = call;
						cm->ty = call->ty;
						all = cm;
					} else
						all = call;
				}
				if (k->needs_dtor) {
					Obj *o = xalloc (sizeof *o);
					o->cls = k;
					o->var = d->name;
					o->index = i + 1;
					o->next = cs->objs;
					cs->objs = o;
				}
			}
			if (all)
				d->ctor = mk_stmt (all);
			return;
		}
		if (!top || !k || t->len < 0 || t->len > 4096 || d->init || d->has_args)
			error_at (d->name, "arrays of objects with constructors or destructors are supported as globals, or as locals of 1 to 64, of one dimension, without initializers");
		for (i = 0; i < t->len; i++) {
			if (k->needs_ctor) {
				Node *call = ctor_call (k, elem_addr (d->name, i, d->tok), 0, d->tok, 0);
				*init_tail = call;
				init_tail = &call->next;
			}
			if (k->needs_dtor) {
				Node *call = special_call (k->dtor, elem_addr (d->name, i, d->tok), 0, d->tok);
				call->next = fini_stmts;
				fini_stmts = call;
			}
		}
		return;
	}
	if (!c)
		return;
	if (c->ctor && (!d->init || !d->init->is_list)) {
		Node *call = 0;
		if (d->init) {
			// X x = v: a constructor of v (the user's copy constructor too),
			// or else a copy
			Node *v = d->init->expr;
			v->next = 0;
			call = ctor_call (c, var_addr (d->name, d->tok), v, d->tok, 1);
			if (call)
				d->init = 0;
			else if (!same_type (unqualified (v->ty), unqualified (t)))
				ctor_call (c, var_addr (d->name, d->tok), v, d->tok, 0);
		} else
			call = ctor_call (c, var_addr (d->name, d->tok), d->args, d->tok, 0);
		if (call && global && !top)
			error_at (d->name, "a static local object with a constructor is not supported");
		if (!call)
			;
		else if (top) {
			*init_tail = call;
			init_tail = &call->next;
		} else
			d->ctor = call;
	} else if (d->has_args)
		error_at (d->name, "constructor arguments for a class without a constructor");
	if (c->needs_dtor) {
		if (global) {
			Obj o = {0};
			Node *call;
			o.cls = c;
			o.var = d->name;
			call = dtor_call (&o, d->tok);
			call->next = fini_stmts;
			fini_stmts = call;
		} else {
			Obj *o = xalloc (sizeof *o);
			o->cls = c;
			o->var = d->name;
			o->next = cs->objs;
			cs->objs = o;
		}
	}
}

static void declaration (Decl *d, int top)
{
	for (; d; d = d->next) {
		Ty *t;
		int member_def = 0;	// T X::s = v (external, const or not)
		Sym *pre;		// declared before its initializer
		if (!d->name) {
			// struct x { ... }; and enum { ... };
			spec_type (d->spec);
			continue;
		}
		if (opt_cplusplus && d->qual) {
			// T X::s = v: the static member's definition, as its global
			Sym *y = find_in (class_named (d->qual)->scope, d->name);
			if (!y || y->kind != S_SVAR)
				error_at (d->name, "'%.*s' is not a static data member of '%.*s'", d->name->len, d->name->loc,
				          d->qual->len, d->qual->loc);
			d->name = make_ident (d->name, xstrndup (y->cname->loc, y->cname->len));
			d->qual = 0;
			member_def = 1;
			// `static char *X::s = "On"` (gamemenu.cpp): Watcom took the
			// static; the member's linkage is the class's
			d->spec->storage &= ~ST_STATIC;
		}
		t = d->real_ty ? d->real_ty : decl_type (d->spec, d->type);
		if (opt_cplusplus && has_memptr (t) && !d->real_ty) {
			d->rty = t;
			lower_memptr_decl (d);	// X2
		}
		if (d->spec->storage & ST_TYPEDEF) {
			Ty *rec = t;
			Sym *ty = add_sym (sc, d->name, S_TYPEDEF, t);
			if (opt_cplusplus && t->kind == T_ARRAY && t->len < 0) {
				// X3: typedef struct st_mysql_plugin builtin_plugin[]
				// (sql_builtin.cc), which c4lc refuses: left out, and the
				// declarations naming it written with their types
				ty->expand = 1;
				d->omit = 1;
			}
			if ((rec->kind == T_STRUCT || rec->kind == T_UNION || rec->kind == T_ENUM) && !rec->def->tag &&
			    !rec->def->name)
				rec->def->name = xstrndup (d->name->loc, d->name->len);
			d->rty = t;
			continue;
		}
		if (opt_cplusplus && d->spec->expand)
			d->rty = t;	// emit writes its type out (X3)
		if (opt_cplusplus && t->kind == T_FUNC) {
			cxx_function (d, t);
			continue;
		}
		if (opt_cplusplus && top && !d->init && cur_top && t->kind == T_ARRAY &&
		    (t->base->kind == T_STRUCT || t->base->kind == T_UNION) && !t->base->def->complete) {
			// X3: extern struct my_option my_long_options[], of a struct not
			// complete yet: C refuses it, so it is written once the struct
			// is (or not at all, if the unit never completes it)
			Pending *p = xalloc (sizeof *p);
			Decl *x = xalloc (sizeof *x);
			Spec *s2 = xalloc (sizeof *s2);
			*x = *d;
			*s2 = *d->spec;
			x->spec = s2;
			x->next = 0;
			x->first_of_spec = 1;
			p->d = x;
			p->rec = t->base->def;
			p->top = cur_top;
			p->next = pending;
			pending = p;
			d->omit = 1;
		}
		if (opt_cplusplus && d->has_args && !class_of (t)) {
			// int x(5)
			if (!d->args || d->args->next)
				error_at (d->name, "a scalar initialized with other than one value");
			d->init = xalloc (sizeof (Init));
			d->init->tok = d->args->tok;
			d->init->expr = d->args;
			d->has_args = 0;
			d->args = 0;
		}
		// C: a declarator's scope starts at its end, before its initializer
		// (Shadow Warrior's static STATE s_BonusGrab[] = { ..., &s_BonusGrab[1] })
		pre = 0;
		if (d->init && t->kind != T_FUNC && !find_in (sc, d->name))
			pre = add_sym (sc, d->name, S_VAR, t);
		if (pre && in_function && !(d->spec->storage & (ST_STATIC | ST_EXTERN)))
			pre->reg = 1;
		if (d->init) {
			initializer (d->init, t);
			if (t->kind == T_ARRAY && t->len < 0)
				t = array_of (t->base, init_length (d->init, t->base));
			if (opt_cplusplus && t->kind == T_REF && !d->init->is_list)
				bind_ref (d->init->expr, t);
			else if (opt_cplusplus && !d->init->is_list)
				conv (d->init->expr, t);
		}
		{
			Sym *old = 0;
			Scope *s;
			for (s = sc, old = 0; s && !old; s = 0) {
				Sym *y;
				for (y = s->syms; y; y = y->next)
					if (same_tok (y->name, d->name)) { old = y; break; }
			}
			// C++: a const object at file scope is internal (static), unless
			// declared extern before
			if (opt_cplusplus && top && !member_def && t->kind != T_FUNC && const_object (t) &&
			    !(d->spec->storage & (ST_EXTERN | ST_STATIC)) && !(old && old != pre && old->kind == S_VAR))
				d->spec->storage |= ST_STATIC;
			// a declaration again in the same scope: the later one, with
			// any length it learned, stands
			if (opt_cplusplus && old && old->kind == S_FUNC && t->kind == T_FUNC && !same_type (old->ty, t))
				error_at (d->name, "overloaded functions are not supported yet (M4)");
			if (old && old == pre) {
				// declared before its initializer: its type now, a length learned
				pre->ty = t;
				if ((t->qual & Q_CONST) && is_integer (t) && !d->init->is_list && d->init->expr->is_const) {
					pre->has_val = 1;
					pre->val = truncate (d->init->expr->val, t);
				}
			} else if (old && old->kind != S_TYPEDEF && old->kind != S_ENUMC) {
				if (!(t->kind == T_ARRAY && t->len < 0 && old->ty->kind == T_ARRAY))
					old->ty = t;
				else
					t = old->ty;
			} else {
				Sym *y = add_sym (sc, d->name, t->kind == T_FUNC ? S_FUNC : S_VAR, t);
				if (t->kind != T_FUNC && in_function && !(d->spec->storage & (ST_STATIC | ST_EXTERN)))
					y->reg = 1;
				if ((t->qual & Q_CONST) && is_integer (t) && d->init && !d->init->is_list &&
				    d->init->expr->is_const) {
					y->has_val = 1;
					y->val = truncate (d->init->expr->val, t);
				}
			}
		}
		d->rty = t;
		if (opt_cplusplus && t->kind != T_FUNC && !(d->spec->storage & ST_EXTERN))
			class_object (d, t, top);
		if (opt_cplusplus && d->init && (top || (d->spec->storage & ST_STATIC)) && t->kind != T_FUNC)
			dynamic_init (d, t, top);
	}
}

// ---- statements ----

static void stmt (Node *n);

static void stmts (Node *n)
{
	for (; n; n = n->next)
		stmt (n);
}

// a loop's or switch's body: break and continue destroy what is inside
static void body_of (Node *n, int kind)
{
	push_cs (kind);
	cs->blk = n;
	stmt (n);
	pop_cs (n->tok);
}

static void stmt (Node *n)
{
	switch (n->kind) {
	case ND_PRAGMA:
		pragma (n->tok);
		return;
	case ND_BLOCK:
		push_scope ();
		push_cs (CS_BLOCK);
		cs->blk = n;
		stmts (n->body);
		n->cleanup = pop_cs (n->tok);
		pop_scope ();
		return;
	case ND_NULL: case ND_ASM:
		return;
	case ND_BREAK:
		n->cleanup = cleanups (CS_SWITCH, n->tok);
		return;
	case ND_CONTINUE:
		n->cleanup = cleanups (CS_LOOP, n->tok);
		return;
	case ND_GOTO: {
		// the objects of the scopes it leaves destroyed before it (X2b)
		LabelInfo *li = find_label (n->name);
		if (!li) {
			if (live_objects ())
				error_at (n->tok, "a goto to an unknown label where objects with destructors are in scope");
			return;
		}
		n->cleanup = goto_cleanups (li, n->tok);
		return;
	}
	case ND_EXPR_STMT: case ND_DECL: {
		// a full expression: its temporaries destroyed after it (X2b)
		Obj *saved = full_temps, *o;
		int saved_ok = temps_ok;
		Node head = {0}, *cur = &head;
		full_temps = 0;
		temps_ok = 1;
		if (n->kind == ND_EXPR_STMT)
			expr (n->lhs);
		else
			declaration (n->decl, 0);
		for (o = full_temps; o; o = o->next)
			cur = cur->next = dtor_call (o, n->tok);
		n->cleanup = head.next;
		full_temps = saved;
		temps_ok = saved_ok;
		return;
	}
	case ND_IF:
		expr (n->cond);
		stmt (n->then);
		if (n->els)
			stmt (n->els);
		return;
	case ND_WHILE:
		expr (n->cond);
		body_of (n->body, CS_LOOP);
		return;
	case ND_SWITCH:
		expr (n->cond);
		body_of (n->body, CS_SWITCH);
		return;
	case ND_DO:
		body_of (n->body, CS_LOOP);
		expr (n->cond);
		return;
	case ND_FOR:
		push_scope ();
		push_cs (CS_LOOP);
		cs->blk = n;
		if (n->decl)
			declaration (n->decl, 0);
		if (cs->objs)
			error_at (n->tok, "an object with a destructor declared in a for is not supported");
		if (n->init_expr)
			expr (n->init_expr);
		if (n->cond)
			expr (n->cond);
		if (n->inc)
			expr (n->inc);
		stmt (n->body);
		pop_cs (n->tok);
		pop_scope ();
		return;
	case ND_CASE:
		const_value (n->cond);
		stmt (n->body);
		return;
	case ND_LABEL: {
		// where it is, for a goto back to it (X2b)
		LabelInfo *li = find_label (n->name);
		if (li) {
			li->seen_cs = cs;
			li->seen_objs = cs ? count_objs (cs->objs) : 0;
		}
		stmt (n->body);
		return;
	}
	case ND_DEFAULT:
		stmt (n->body);
		return;
	case ND_RETURN:
		if (opt_cplusplus && cur_method && cur_method->is_ctor) {
			if (n->lhs)
				error_at (n->tok, "a constructor returns no value");
			n->lhs = mk_this (n->tok);
		}
		{
			// the value's temporaries destroyed after it is kept, before the
			// scopes' objects (X2b)
			Obj *saved = full_temps, *o;
			int saved_ok = temps_ok;
			Node head = {0}, *cur = &head;
			full_temps = 0;
			temps_ok = 1;
			if (n->lhs)
				expr (n->lhs);
			if (opt_cplusplus) {
				if (n->lhs && cur_ret && cur_ret->kind == T_REF)
					bind_ref (n->lhs, cur_ret);
				else if (n->lhs && cur_ret)
					conv (n->lhs, cur_ret);
				for (o = full_temps; o; o = o->next)
					cur = cur->next = dtor_call (o, n->tok);
				cur->next = cleanups (CS_FUNC, n->tok);
				n->cleanup = head.next;
				n->ty = cur_ret;
			}
			full_temps = saved;
			temps_ok = saved_ok;
		}
		return;
	}
	error_at (n->tok, "sema: not a statement (%d)", n->kind);
}

// C++: a constructor's members, in declaration order: from its init list,
// or by their own constructors
// an anonymous union's or struct's member of a class, named in C (_u0)
static int anon_member (Field *f)
{
	return f->anon && f->name && f->name->len >= 2 && !strncmp (f->name->loc, "_u", 2) &&
	       (f->ty->kind == T_STRUCT || f->ty->kind == T_UNION);
}

// X2: which of C's bases an init list's NAME builds: by its class name, its
// template's (List_iterator_fast<Item_field> (...)), or a typedef of it
// (my_decimal's decimal_t); -1 if none
static int init_base (Class *c, Token *name)
{
	Sym *ty = 0;
	int i;
	for (i = 0; i < c->nbases; i++) {
		Class *b = c->bases[i];
		if (same_tok (name, b->name) || (b->tname && same_tok (name, b->tname)))
			return i;
	}
	ty = find_sym (name);
	if (ty && ty->kind == S_TYPEDEF)
		for (i = 0; i < c->nbases; i++)
			if (class_of (ty->ty) == c->bases[i])
				return i;
	return -1;
}

// the address of C's base I in a member function of C: &this->_bN, or for
// an empty base, which has no member, (struct B *) this
static Node *base_addr (Class *c, int i, Token *at)
{
	Node *n;
	if (c->bfield[i])
		return member_addr (c->bfield[i], at);
	n = mk_this (at);
	tcast (n, pointer_to (c->bases[i]->rec));
	return n;
}

static Method *building;	// X2b: the constructor ctor_inits builds

// a member's or base's constructor in BUILDING's init: when BUILDING is
// implicit and none fits, it is not usable (it is an error to use it, not to
// declare it: RPL_TABLE_LIST's table_def has no default constructor)
static Node *init_call (Class *k, Node *addr, Node *args, Token *at)
{
	Node *r;
	if (!building || !building->implicit)
		return ctor_call (k, addr, args, at, 0);
	r = ctor_call (k, addr, args, at, 1);
	if (!r) {
		building->deleted = 1;
		r = mk_stmt (num_node (at, 0));
	}
	return r;
}

// C++: a constructor's members, in declaration order: from its init list,
// or by their own constructors
static Node *ctor_inits (Class *c, MemInit *inits, Token *at)
{
	Node head = {0}, *cur = &head;
	MemInit *mi, *bm[8];
	Field *f;
	int i;
	memset (bm, 0, sizeof bm);
	for (mi = inits; mi; mi = mi->next) {
		if ((i = init_base (c, mi->name)) >= 0) {
			bm[i] = mi;
			continue;
		}
		for (f = c->rec->def->fields; f; f = f->next)
			if (f->name && !f->anon && same_tok (f->name, mi->name))
				break;
			else if (anon_member (f) && find_field (f->ty, mi->name, 0))
				break;	// a member of an anonymous union (partition_info's list_array)
		if (!f)
			error_at (mi->name, "'%.*s' is neither a member nor a base of '%.*s'",
			          mi->name->len, mi->name->loc, c->name->len, c->name->loc);
	}
	// the bases first, in their order, by the init list's constructors or
	// their default ones; then _vp, so that virtual calls from here on are
	// the class's own
	for (i = 0; i < c->nbases; i++) {
		Class *b = c->bases[i];
		MemInit *bi = bm[i];
		if (b->ctor)
			cur = cur->next = init_call (b, base_addr (c, i, at), bi ? bi->args : 0, bi ? bi->name : at);
		else if (bi && bi->args && !bi->args->next && c->bfield[i]) {
			// a base without a constructor built as a copy (X2): this->_bN =
			// *(struct Base *) &v, of the base or a class derived from it
			Node *v = bi->args, *lhs, *asg, *d;
			expr (v);
			if (!v->lvalue || !derives (class_of (v->ty), b))
				error_at (bi->name, "'%.*s' has no constructor, and is built from what is not one", bi->name->len, bi->name->loc);
			take_address (v);
			tcast (v, pointer_to (b->rec));
			d = mk (ND_PREFIX, bi->name);
			d->op = make_ident (bi->name, "*");
			d->lhs = v;
			d->ty = b->rec;
			d->lvalue = 1;
			lhs = mk (ND_MEMBER, bi->name);
			lhs->lhs = mk_this (bi->name);
			lhs->op = make_ident (bi->name, "->");
			lhs->name = c->bfield[i]->name;
			expr (lhs);
			asg = mk (ND_ASSIGN, bi->name);
			asg->op = make_ident (bi->name, "=");
			asg->lhs = lhs;
			asg->rhs = d;
			asg->ty = lhs->ty;
			cur = cur->next = mk_stmt (asg);
		} else if (bi && bi->args && c->bfield[i])
			error_at (bi->name, "'%.*s' has no constructor", bi->name->len, bi->name->loc);
	}
	if (c->poly) {
		cur = cur->next = set_vp (c, at);
		if (c->sites) {
			cur->next = set_sites (c, at);
			while (cur->next)
				cur = cur->next;
		}
	}
	for (f = c->rec->def->fields; f; f = f->next) {
		Class *fc = class_of (f->ty);
		Field *target = f;
		if (anon_member (f)) {
			// members of an anonymous union or struct, by their own names (X2)
			for (mi = inits; mi; mi = mi->next)
				if ((target = find_field (f->ty, mi->name, 0)))
					break;
			if (!mi)
				continue;
			fc = class_of (target->ty);
			if (fc && fc->needs_ctor)
				error_at (mi->name, "a member with a constructor in an anonymous union");
		} else if (!f->name || f->anon)
			continue;
		else
			for (mi = inits; mi; mi = mi->next)
				if (same_tok (f->name, mi->name))
					break;
		if (f->ty->kind == T_ARRAY && needs (f->ty, 0) && target == f) {
			// each element by its default constructor (X2: item.h's dec_buf)
			Class *ec = class_of (f->ty->base);
			int k;
			if (mi)
				error_at (mi->name, "an array of objects in an init list is not supported");
			for (k = 0; k < f->ty->len; k++)
				cur = cur->next = init_call (ec, element_addr (f, 0, k, at), 0, at);
		} else if (fc && fc->needs_ctor)
			cur = cur->next = init_call (fc, member_addr (f, at), mi ? mi->args : 0, mi ? mi->name : at);
		else if (mi) {
			Node *lhs = mk (ND_MEMBER, mi->name), *a = mi->args, *asg;
			if (a && a->next)
				error_at (mi->name, "a member initialized with more than one value");
			if (!a) {
				a = mk (ND_NUM, make_ident (mi->name, "0"));
				expr (a);
			}
			lhs->lhs = mk_this (mi->name);
			lhs->op = make_ident (mi->name, "->");
			lhs->name = target == f ? f->name : mi->name;
			if (target->ty->kind == T_REF && target == f) {
				// the pointer underneath
				lhs->ty = pointer_to (f->ty->base);
				lhs->lvalue = 1;
				expr (a);
				bind_ref (a, f->ty);
			} else {
				expr (lhs);
				expr (a);
				if ((lhs->ty->qual & Q_CONST) && lhs->ty->kind != T_ARRAY) {
					// a const member, initialized: C takes no assignment to
					// it, so *(T *) &this->m = v (X3: my_locale_st's
					// const bool is_ascii)
					Ty *u = unqualified (lhs->ty);
					Node *d = mk (ND_PREFIX, mi->name);
					take_address (lhs);
					tcast (lhs, pointer_to (u));
					d->op = make_ident (mi->name, "*");
					d->lhs = lhs;
					d->ty = u;
					d->lvalue = 1;
					lhs = d;
				}
			}
			asg = mk (ND_ASSIGN, mi->name);
			asg->op = make_ident (mi->name, "=");
			asg->lhs = lhs;
			asg->rhs = a;
			asg->ty = unqualified (lhs->ty);
			cur = cur->next = mk_stmt (asg);
		}
	}
	return head.next;
}

// a function's body: its parameters in scope, and in a member function of C
// the class's members and `this`
static void function_body (Node *n, Class *c, Method *m)
{
	Decl *d = n->decl, *p, *k;
	Scope *saved_sc = sc;
	Class *saved_class = cur_class;
	Method *saved_method = cur_method;
	Ty *saved_ret = cur_ret;
	CScope *saved_cs = cs;
	int saved_in = in_function;
	Scope *saved_fn = fn_scope;
	Node *saved_temps = fn_temps;
	LabelInfo *saved_labels = labels;
	declaration (d, 1);
	cur_class = c;
	cur_method = m;
	cur_ret = d->rty->kind == T_FUNC ? unqualified (d->rty->base) : ty_int;
	if (c)
		sc = c->scope;
	in_function = 1;
	push_scope ();
	fn_scope = sc;
	fn_temps = 0;
	if (d->type && d->type->kind == TY_FUNC) {
		Type *ftype = d->type;
		for (p = ftype->params; p; p = p->next) {
			Ty *pt = p->rty;
			if (!pt) {
				// K&R: a declaration below, or int
				pt = ty_int;
				for (k = d->kr; k; k = k->next)
					if (k->name && same_tok (k->name, p->name)) {
						pt = adjust_param (decl_type (k->spec, k->type));
						k->rty = pt;
					}
			}
			if (p->name)
				add_sym (sc, p->name, S_VAR, pt)->reg = 1;
		}
	}
	cs = 0;
	push_cs (CS_FUNC);
	cs->blk = n->body;
	{
		// the function's labels (X2b)
		Node *path[64];
		path[0] = n->body;
		labels = 0;
		label_scan_list (n->body->body, path, 1);
	}
	if (m && m->is_dtor) {
		// the members' destructors, last first, after the body, and the
		// base's after them
		Field *f;
		int i;
		// the bases', last first, after the members' (X2: each base)
		for (i = 0; i < c->nbases; i++)
			if (c->bases[i]->needs_dtor) {
				Obj *o = xalloc (sizeof *o);
				o->cls = c->bases[i];
				o->member = c->bfield[i];
				o->self = !c->bfield[i];
				o->next = cs->objs;
				cs->objs = o;
			}
		if (c->poly) {
			// _vp the class's own again: virtual calls in the body are its
			// (and the secondary ones, X2)
			Node *v = set_vp (c, n->body->tok), *t;
			v->next = set_sites (c, n->body->tok);
			for (t = v; t->next; t = t->next)
				;
			t->next = n->body->body;
			n->body->body = v;
		}
		for (f = c->rec->def->fields; f; f = f->next) {
			Class *fc = class_of (f->ty);
			if (f->name && !f->anon && fc && fc->needs_dtor) {
				Obj *o = xalloc (sizeof *o);
				o->cls = fc;
				o->member = f;
				o->next = cs->objs;
				cs->objs = o;
			} else if (f->name && !f->anon && f->ty->kind == T_ARRAY && needs (f->ty, 1)) {
				// an array of objects: the last element first (X2)
				int k;
				for (k = 0; k < f->ty->len; k++) {
					Obj *o = xalloc (sizeof *o);
					o->cls = class_of (f->ty->base);
					o->member = f;
					o->index = k + 1;
					o->next = cs->objs;
					cs->objs = o;
				}
			}
		}
	}
	if (m && m->is_ctor) {
		Node *init, *ret = mk (ND_RETURN, n->body->tok), **q;
		Method *saved_building = building;
		building = m;
		init = ctor_inits (c, d->inits, n->body->tok);
		building = saved_building;
		// the members, the body, and return this
		for (q = &init; *q; q = &(*q)->next)
			;
		*q = n->body->body;
		n->body->body = init;
		append (&n->body->body, ret);
	}
	stmts (n->body->body);
	n->body->cleanup = pop_cs (n->body->tok);
	if (fn_temps) {
		// the temporaries' storage, first
		append (&fn_temps, n->body->body);
		n->body->body = fn_temps;
	}
	fn_scope = saved_fn;
	fn_temps = saved_temps;
	labels = saved_labels;
	pop_scope ();
	sc = saved_sc;
	cur_class = saved_class;
	cur_method = saved_method;
	cur_ret = saved_ret;
	cs = saved_cs;
	in_function = saved_in;
}

static void funcdef (Node *n)
{
	Decl *d = n->decl;
	if (opt_cplusplus && d->qual) {
		// a member function defined outside its class
		Class *c = class_named (d->qual);
		Method *m;
		Scope *saved = sc;
		Ty *dt;
		// its parameters' types are looked up in the class (X3: Statement's
		// Type, not Item's)
		sc = c->scope;
		dt = decl_type (d->spec, d->type);
		sc = saved;
		for (m = c->methods; m; m = m->next)
			if ((d->is_ctor ? m->is_ctor : d->is_dtor ? m->is_dtor :
			     !m->is_ctor && !m->is_dtor && same_tok (m->name, d->name)) &&
			    same_params (m->fty, dt, !m->is_static, 0) &&
			    m->is_const == (d->type && d->type->kind == TY_FUNC && d->type->const_method))
				break;
		if (!m)
			error_at (d->name, "'%.*s' is not a member function of '%.*s'", d->name->len, d->name->loc,
			          d->qual->len, d->qual->loc);
		if (m->inline_body)
			error_at (d->name, "a member function defined twice");
		n->decl = lowered (c, m, d, d->spec->storage & ~(ST_STATIC | ST_VIRTUAL | ST_INLINE | ST_EXPLICIT));
		function_body (n, c, m);
		if (m == c->key) {
			// the class's vtable, in the unit of its key function (and its
			// secondary ones, X2)
			append (&n->post, raw (d->tok, vtbl_text (c, "")));
			if (c->sites)
				append (&n->post, raw (d->tok, site_vtbls (c, "", 1, n)));
		}
		return;
	}
	function_body (n, 0, 0);
}

// ---- C++: instantiating templates (X2) ----

static int in_list_storage (Token *t)
{
	return equal (t, "static") || equal (t, "inline") || equal (t, "extern") || equal (t, "typedef");
}

static int has_body (Template *tm)
{
	Token *t;
	for (t = tm->start; t && t != tm->end; t = t->next)
		if (equal (t, "{"))
			return 1;
	return 0;
}

static int nparams_of (Template *tm)
{
	TParam *p;
	int n = 0;
	for (p = tm->params; p; p = p->next)
		n++;
	return n;
}

// the tokens of a default argument, copied, ending in TK_EOF
static Token *copy_range (Token *start, Token *end)
{
	Token head = {0}, *cur = &head, *t;
	for (t = start; t && t != end && t->kind != TK_EOF; t = t->next)
		cur = cur->next = copy_token (t);
	t = copy_token (end ? end : start);
	t->kind = TK_EOF;
	t->len = 0;
	cur->next = t;
	return head.next;
}

// the arguments of TARGS for TM's parameters (defaults filling the rest), as
// types (TYPES[i]) and values (VALS[i], TYPES[i] 0); their number
static int eval_targs (Template *tm, TArg *targs, Ty **types, long long *vals, Token *at)
{
	TParam *p;
	TArg *a = targs;
	int n = 0;
	for (p = tm->params; p; p = p->next, n++) {
		TArg *x = a;
		if (n >= 16)
			error_at (at, "more than 16 template parameters");
		if (a)
			a = a->next;
		else if (p->def)
			x = parse_targ_from (copy_range (p->def, p->def_end), p->is_type);
		else
			error_at (at, "too few arguments for the template '%.*s'", tm->name->len, tm->name->loc);
		if (p->is_type) {
			if (!x->type)
				error_at (at, "a template's argument %d is a type", n + 1);
			types[n] = type_name_type (x->type);
			vals[n] = 0;
		} else {
			if (!x->expr)
				error_at (at, "a template's argument %d is a value", n + 1);
			types[n] = 0;
			vals[n] = const_value (x->expr);
		}
	}
	if (a)
		error_at (at, "too many arguments for the template '%.*s'", tm->name->len, tm->name->loc);
	return n;
}

static char *targs_key (int n, Ty **types, long long *vals, Token *at)
{
	Buf b = {0};
	int i;
	buf_add (&b, "", 0);
	for (i = 0; i < n; i++)
		if (types[i])
			mangle_ty (&b, types[i], at);
		else if (vals[i] < 0)
			buf_fmt (&b, "Ln%lldE", -vals[i]);
		else
			buf_fmt (&b, "L%lldE", vals[i]);
	return b.p;
}

// an explicit specialization's arguments, mangled (once): template<> class
// X<4> { ... }, its tokens' X<4>
static char *spec_key (Template *sp)
{
	Ty *types[16];
	long long vals[16];
	Token *after;
	TArg *a, *t;
	int n = 0;
	if (sp->key)
		return sp->key;
	a = parse_targs_at (sp->name->next, &after);
	for (t = a; t; t = t->next, n++) {
		if (n >= 16)
			error_at (sp->name, "more than 16 template arguments");
		types[n] = t->type ? type_name_type (t->type) : 0;
		vals[n] = t->type ? 0 : const_value (t->expr);
	}
	sp->key = targs_key (n, types, vals, sp->name);
	return sp->key;
}

// a parameter's name in the instance: a typedef of its argument, written in
// the C before the instance and known to the parser and to sema
static Token *param_type (Token *inst, Token *pname, Ty *ty, Node *outer, Token *at)
{
	Token *t = make_ident (at, xformat ("%.*s__%.*s", inst->len, inst->loc, pname->len, pname->loc));
	char *text;
	if (find_in (file_scope, t))
		return t;
	text = ty_str (ty, xstrndup (t->loc, t->len));
	if (!text)
		error_at (at, "a template argument of a type C cannot name");
	add_sym (file_scope, t, S_TYPEDEF, ty);
	parse_declare_type (t);
	append (&outer->pre, raw (at, xformat ("typedef %s;", text)));
	return t;
}

// TM's tokens copied for an instance: its parameters (PARAMS, by position)
// as the instance's typedefs or numbers; the template's name TNAME, where it
// is not followed by <args>, as CNAME; and if STRIP, `TNAME <args>` (a
// specialization's head, or X<T>:: before an outside member's name) as CNAME
// X3: a class template's nested types and typedefs, which C has at file
// scope: each instance's under its own name, Inst__name (sql_profile.h's
// Queue<T>::queue_item, one struct per instance). While NEST_N, the copies
// instance_tokens makes rename them
static Token *nest_names[32];
static int nest_n;
static Token *nest_inst;

static void nested_names (Template *tm, Token *inst)
{
	Token *t;
	int depth = 0, started = 0;
	nest_n = 0;
	nest_inst = inst;
	for (t = tm->start; t && t != tm->end && t->kind != TK_EOF; t = t->next) {
		if (equal (t, "{")) {
			depth++;
			started = 1;
			continue;
		}
		if (equal (t, "}")) {
			depth--;
			continue;
		}
		if (!started || depth != 1 || nest_n == 32)
			continue;
		if ((equal (t, "struct") || equal (t, "class") || equal (t, "union") || equal (t, "enum")) &&
		    t->next->kind == TK_IDENT && (equal (t->next->next, "{") || equal (t->next->next, ":")))
			nest_names[nest_n++] = t->next;
		else if (equal (t, "typedef")) {
			Token *u, *last = 0;
			int paren = 0, d = 0;
			for (u = t->next; u && u != tm->end && u->kind != TK_EOF && !(d == 0 && equal (u, ";")); u = u->next) {
				if (equal (u, "{") || equal (u, "(") || equal (u, "<")) d++, paren |= equal (u, "(");
				else if (equal (u, "}") || equal (u, ")") || equal (u, ">")) d--;
				else if (d == 0 && u->kind == TK_IDENT)
					last = u;
			}
			if (last && !paren)
				nest_names[nest_n++] = last;
		}
	}
}

static Token *instance_tokens (Template *tm, Token *tname, Token *cname, Token **ptoks, long long *vals, int np,
                               int strip, Token *rename_at)
{
	Token head = {0}, *cur = &head, *t, *prev = 0;
	for (t = tm->start; t && t != tm->end && t->kind != TK_EOF; t = t->next) {
		Token *c = copy_token (t);
		int member = prev && (equal (prev, ".") || equal (prev, "->") || equal (prev, "::"));
		prev = t;
		if (t == rename_at) {
			// a function template's own name: the instance's
			c->loc = cname->loc;
			c->len = cname->len;
			cur = cur->next = c;
			continue;
		}
		if (t->kind == TK_IDENT && !member && nest_n) {
			int k;
			for (k = 0; k < nest_n; k++)
				if (same_tok (t, nest_names[k]))
					break;
			if (k < nest_n) {
				char *x = xformat ("%.*s__%.*s", nest_inst->len, nest_inst->loc, t->len, t->loc);
				c->loc = x;
				c->len = strlen (x);
				cur = cur->next = c;
				continue;
			}
		}
		if (t->kind == TK_IDENT && !member) {
			TParam *p;
			int i = 0;
			for (p = tm->params; p && i < np; p = p->next, i++)
				if (p->name && t->len == p->name->len && !memcmp (t->loc, p->name->loc, t->len))
					break;
			if (p && i < np) {
				if (ptoks[i]) {
					c->loc = ptoks[i]->loc;
					c->len = ptoks[i]->len;
				} else if (vals[i] >= 0) {
					c->kind = TK_NUM;
					c->loc = xformat ("%lld", vals[i]);
					c->len = strlen (c->loc);
				} else {
					// (-5)
					Token *a = copy_token (t), *m = copy_token (t), *z = copy_token (t);
					a->kind = TK_PUNCT; a->loc = "("; a->len = 1;
					m->kind = TK_PUNCT; m->loc = "-"; m->len = 1;
					c->kind = TK_NUM; c->loc = xformat ("%lld", -vals[i]); c->len = strlen (c->loc);
					z->kind = TK_PUNCT; z->loc = ")"; z->len = 1;
					cur = cur->next = a;
					cur = cur->next = m;
					cur = cur->next = c;
					cur = cur->next = z;
					continue;
				}
				cur = cur->next = c;
				continue;
			}
			if (tname && same_tok (t, tname)) {
				if (strip && equal (t->next, "<")) {
					// X <args> [::]: the instance's name
					int d = 0;
					Token *u = t->next;
					do {
						if (equal (u, "<")) d++;
						else if (equal (u, ">")) d--;
						else if (equal (u, ">>")) d -= 2;
						u = u->next;
					} while (d > 0 && u->kind != TK_EOF);
					c->loc = cname->loc;
					c->len = cname->len;
					cur = cur->next = c;
					// go on after the '>'
					for (; t->next != u; t = t->next)
						;
					prev = t;
					continue;
				}
				if (!equal (t->next, "<")) {
					c->loc = cname->loc;
					c->len = cname->len;
				}
			}
		}
		cur = cur->next = c;
	}
	t = copy_token (tm->end ? tm->end : tm->start);
	t->kind = TK_EOF;
	t->len = 0;
	cur->next = t;
	return head.next;
}

// a declaration parsed again, typed at file scope as if it came before
// OUTER, and printed before it
static void sema_instance (Node *n, Node *outer)
{
	Scope *saved_sc = sc;
	Class *saved_class = cur_class;
	Method *saved_method = cur_method;
	Ty *saved_ret = cur_ret;
	CScope *saved_cs = cs;
	int saved_in = in_function, saved_pack = pack_cur;
	Scope *saved_fn = fn_scope;
	Node *saved_temps = fn_temps;
	Obj *saved_full = full_temps;
	int saved_ok = temps_ok, saved_branch = cond_branch;
	Ty *saved_target = fn_target;
	full_temps = 0;
	temps_ok = 0;
	cond_branch = 0;
	fn_target = 0;
	sc = file_scope;
	cur_class = 0;
	cur_method = 0;
	cur_ret = 0;
	cs = 0;
	in_function = 0;
	fn_scope = 0;
	fn_temps = 0;
	pack_cur = 0;
	cur_top = n;
	if (n->kind == ND_FUNCDEF)
		funcdef (n);
	else if (n->kind == ND_DECL)
		declaration (n->decl, 1);
	else
		error_at (n->tok, "an instantiation of what is not a class or function");
	cur_top = outer;
	sc = saved_sc;
	cur_class = saved_class;
	cur_method = saved_method;
	cur_ret = saved_ret;
	cs = saved_cs;
	in_function = saved_in;
	pack_cur = saved_pack;
	fn_scope = saved_fn;
	fn_temps = saved_temps;
	full_temps = saved_full;
	temps_ok = saved_ok;
	cond_branch = saved_branch;
	fn_target = saved_target;
	append (&outer->pre, n);
}

static void instantiate_member (TmplInfo *ti, Template *m, Inst *in, Node *outer);

// X<TARGS>: its instantiation (made once in a unit)
static Ty *instantiate_class (Sym *y, TArg *targs, Token *at)
{
	TmplInfo *ti = y->ti;
	Template *src = 0;
	Ty *types[16], *rec;
	Token *ptoks[16];
	long long vals[16];
	Inst *in;
	Node *outer = cur_top, *n;
	TParam *p;
	char *key;
	int np, i, kind = T_STRUCT;
	if (!ti->tm)
		error_at (at, "the class template '%.*s' is not declared", at->len, at->loc);
	if (!outer)
		error_at (at, "a template instantiated outside a declaration");
	np = eval_targs (ti->tm, targs, types, vals, at);
	key = targs_key (np, types, vals, at);
	for (in = ti->insts; in; in = in->next)
		if (!strcmp (in->key, key))
			return in->rec;
	for (i = 0; i < ti->nspecs; i++)
		if (!strcmp (spec_key (ti->specs[i]), key))
			src = ti->specs[i];
	if (!src)
		src = ti->tm;
	if (!has_body (src))
		error_at (at, "'%.*s<...>' is declared but not defined", at->len, at->loc);
	in = xalloc (sizeof *in);
	in->key = key;
	in->cname = make_ident (at, xformat ("%.*s_I%s_E", ti->tm->name->len, ti->tm->name->loc, key));
	in->nargs = np;
	for (i = 0; i < np; i++) {
		in->args[i] = types[i];
		in->vals[i] = vals[i];
	}
	in->next = ti->insts;
	ti->insts = in;
	{
		Token *t = src->start;
		while (in_list_storage (t))
			t = t->next;
		if (equal (t, "union"))
			kind = T_UNION;
	}
	// the class, incomplete until its body is typed, so that it may name itself
	rec = new_ty (kind, -1, 1);
	rec->def = rec;
	rec->tag = in->cname;
	{
		Scope *saved = sc;
		sc = file_scope;
		add_tag (in->cname, rec);
		sc = saved;
	}
	in->rec = rec;
	// the parameters' typedefs (a specialization has none of its own)
	for (p = src == ti->tm ? ti->tm->params : 0, i = 0; p; p = p->next, i++)
		ptoks[i] = types[i] && p->name ? param_type (in->cname, p->name, types[i], outer, at) : 0;
	nested_names (src, in->cname);
	n = parse_decl_from (instance_tokens (src, ti->tm->name, in->cname, ptoks, vals, src == ti->tm ? np : 0,
	                                      src != ti->tm, 0), 0, 0);
	nest_n = 0;
	sema_instance (n, outer);
	if (!rec->cls || !rec->complete)
		error_at (at, "'%.*s<...>' did not become a class", at->len, at->loc);
	rec->cls->ti = ti;
	rec->cls->inst = in;
	rec->cls->tname = ti->tm->name;
	// its members defined outside the class so far
	for (i = 0; i < ti->nmembers; i++)
		instantiate_member (ti, ti->members[i], in, outer);
	return rec;
}

// template <class T> ... X<T>::f (...) { ... } for the instance IN
static void instantiate_member (TmplInfo *ti, Template *m, Inst *in, Node *outer)
{
	Token *ptoks[16];
	TParam *p;
	int i, np = nparams_of (m);
	Node *n;
	if (np != in->nargs)
		error_at (m->tok, "a member of '%.*s' outside its class with %d template parameters, not %d", ti->tm->name->len,
		          ti->tm->name->loc, np, in->nargs);
	for (p = m->params, i = 0; p; p = p->next, i++)
		ptoks[i] = in->args[i] && p->name ? param_type (in->cname, p->name, in->args[i], outer, m->tok) : 0;
	nested_names (ti->tm, in->cname);
	n = parse_decl_from (instance_tokens (m, ti->tm->name, in->cname, ptoks, in->vals, np, 1, 0), 0, 0);
	nest_n = 0;
	// X6: made in every unit that has the instance: weak with -flinkonce
	if (opt_linkonce && n->decl && n->decl->spec && n->kind == ND_FUNCDEF)
		n->decl->spec->storage |= ST_WEAK;
	sema_instance (n, outer);
}

static int tparam_index (Template *tm, Token *name)
{
	TParam *p;
	int i = 0;
	for (p = tm->params; p; p = p->next, i++)
		if (p->name && same_tok (p->name, name))
			return i;
	return -1;
}

// does a type written with SP name one of TM's parameters?
static int dependent (Template *tm, Spec *sp)
{
	TArg *ta;
	if (sp->kind != SP_WORDS || !sp->nwords)
		return 0;
	if (sp->is_typedef_name && tparam_index (tm, sp->words[0]) >= 0)
		return 1;
	for (ta = sp->targs; ta; ta = ta->next)
		if ((ta->type && dependent (tm, ta->type->spec)) ||
		    (ta->expr && ta->expr->kind == ND_IDENT && tparam_index (tm, ta->expr->tok) >= 0))
			return 1;
	return 0;
}

// deduction (X2): what the parameter's type, as written (SP and the
// declarator chain T), says of TM's parameters, against an argument of type
// A; 0 if they disagree
static int deduce (Template *tm, Spec *sp, Type *t, Ty *a, int top, Ty **types, long long *vals, int *bound)
{
	if (!dependent (tm, sp))
		return 1;	// says nothing; the call's conversions decide
	if (t && t->kind == TY_REF)
		return deduce (tm, sp, t->base, a, 0, types, vals, bound);
	if (t && t->kind == TY_PTR) {
		a = decay (a);
		if (!is_ptr (a))
			return 0;
		return deduce (tm, sp, t->base, a->base, 0, types, vals, bound);
	}
	if (t && t->kind != TY_BASE)
		return 1;	// arrays, functions, members: nothing deduced from them
	if (sp->kind == SP_WORDS && sp->is_typedef_name && sp->nwords == 1 && !sp->has_targs) {
		int i = tparam_index (tm, sp->words[0]), q;
		Ty *b;
		if (i < 0)
			return 1;
		if (top)
			a = decay (a);
		q = a->qual & ~sp->qual & (Q_CONST | Q_VOLATILE);
		b = qualified (unqualified (a), top ? 0 : q);
		if (bound[i] == 2)
			return 1;	// given (f<char> (...)): the argument converts
		if (bound[i])
			return same_type (types[i], b) && (types[i]->qual & (Q_CONST | Q_VOLATILE)) == (b->qual & (Q_CONST | Q_VOLATILE));
		types[i] = b;
		bound[i] = 1;
		return 1;
	}
	if (sp->has_targs) {
		// X<T> against an instance of X
		Class *k = class_of (a);
		Sym *y = find_sym (sp->words[0]);
		TArg *ta;
		int j = 0;
		if (!y || y->kind != S_TMPL || !k || !k->ti || k->ti != y->ti)
			return 0;
		for (ta = sp->targs; ta; ta = ta->next, j++) {
			if (j >= k->inst->nargs)
				return 0;
			if (ta->type && k->inst->args[j]) {
				if (!deduce (tm, ta->type->spec, ta->type->type, k->inst->args[j], 0, types, vals, bound))
					return 0;
			} else if (ta->expr && ta->expr->kind == ND_IDENT && !k->inst->args[j]) {
				int i = tparam_index (tm, ta->expr->tok);
				if (i >= 0 && bound[i] != 2) {
					if (bound[i] && vals[i] != k->inst->vals[j])
						return 0;
					vals[i] = k->inst->vals[j];
					bound[i] = 1;
				}
			}
		}
	}
	return 1;
}

// f (ARGS) of the function template of Y, with TARGS given: the
// instantiation's function (made once in a unit)
static int deduce_call (TmplInfo *ti, Template *tm, TArg *targs, Node *args, Token *at, Ty **types, long long *vals);

static Sym *instantiate_function (Sym *y, TArg *targs, Node *args, Token *at)
{
	TmplInfo *ti = y->ti;
	Template *tm = ti->tm;
	Ty *types[16];
	Token *ptoks[16];
	long long vals[16];
	int np = nparams_of (tm), i;
	Inst *in;
	Node *outer = cur_top, *n;
	TParam *p;
	char *key;
	Sym *f;
	if (!outer)
		error_at (at, "a template instantiated outside a declaration");
	deduce_call (ti, tm, targs, args, at, types, vals);
	key = targs_key (np, types, vals, at);
	for (in = ti->insts; in; in = in->next)
		if (!strcmp (in->key, key))
			return in->fn;
	in = xalloc (sizeof *in);
	in->key = key;
	in->cname = make_ident (at, xformat ("%.*s_I%s_E", tm->name->len, tm->name->loc, key));
	in->nargs = np;
	for (i = 0; i < np; i++) {
		in->args[i] = types[i];
		in->vals[i] = vals[i];
	}
	in->next = ti->insts;
	ti->insts = in;
	for (p = tm->params, i = 0; p; p = p->next, i++)
		ptoks[i] = p->is_type && p->name ? param_type (in->cname, p->name, types[i], outer, at) : 0;
	n = parse_decl_from (instance_tokens (tm, 0, in->cname, ptoks, vals, np, 0, tm->name), 0, 0);
	// in each unit that uses it
	if (n->decl && n->decl->spec)
		n->decl->spec->storage = (n->decl->spec->storage & ~(ST_INLINE | ST_EXTERN | ST_STATIC)) |
		                         once_storage (0);
	sema_instance (n, outer);
	f = find_in (file_scope, in->cname);
	if (!f || f->kind != S_FUNC)
		error_at (at, "'%.*s<...>' did not become a function", at->len, at->loc);
	in->fn = f;
	return f;
}

static void method_proto (Class *c, Method *me, Node **out, int storage);

// X2b: a member function template's instance for a call, a member function
// of its class named f_I<args>_E (static in each unit that calls it): its
// prototype from the template declared in the class, its definition from the
// one outside it; the method
static Method *instantiate_method (Sym *y, TArg *targs, Node *args, Token *at)
{
	TmplInfo *ti = y->ti;
	Template *tm = ti->decl;
	Class *c = ti->owner;
	Ty *types[16];
	Token *ptoks[16];
	long long vals[16];
	int np = nparams_of (tm), i;
	Inst *in;
	Node *outer = cur_top, *n;
	TParam *p;
	char *key;
	Scope *saved_sc = sc;
	Method *me;
	if (!outer)
		error_at (at, "a template instantiated outside a declaration");
	if (ti->tm == ti->decl && has_body (tm))
		error_at (at, "a member template defined in its class is not supported (only outside it)");
	deduce_call (ti, tm, targs, args, at, types, vals);
	key = targs_key (np, types, vals, at);
	for (in = ti->insts; in; in = in->next)
		if (!strcmp (in->key, key))
			return in->m;
	in = xalloc (sizeof *in);
	in->key = key;
	in->cname = make_ident (at, xformat ("%.*s_I%s_E", tm->name->len, tm->name->loc, key));
	in->nargs = np;
	for (i = 0; i < np; i++) {
		in->args[i] = types[i];
		in->vals[i] = vals[i];
	}
	in->next = ti->insts;
	ti->insts = in;
	{
		Token *pre = make_ident (at, xformat ("%.*s__%.*s", c->name->len, c->name->loc, in->cname->len, in->cname->loc));
		for (p = tm->params, i = 0; p; p = p->next, i++)
			ptoks[i] = p->is_type && p->name ? param_type (pre, p->name, types[i], outer, at) : 0;
	}
	// the prototype
	n = parse_decl_from (instance_tokens (tm, 0, in->cname, ptoks, vals, np, 0, tm->name), 0, 0);
	if (n->kind != ND_DECL || !n->decl || !n->decl->type || n->decl->type->kind != TY_FUNC)
		error_at (at, "the member template '%.*s' is not a member function", tm->name->len, tm->name->loc);
	me = new_method (c, n->decl, 0, 0, (n->decl->spec->storage & ST_STATIC) != 0);
	sc = c->scope;
	method_proto (c, me, &outer->pre, once_storage (c));
	sc = saved_sc;
	in->m = me;
	// the definition, if this unit has it
	if (ti->tm != ti->decl) {
		n = parse_decl_from (instance_tokens (ti->tm, 0, in->cname, ptoks, vals, np, 0, ti->tm->name), 0, 0);
		if (n->decl && n->decl->spec)
			n->decl->spec->storage = (n->decl->spec->storage & ~(ST_INLINE | ST_EXTERN | ST_STATIC)) | once_storage (c);
		sema_instance (n, outer);
	}
	return me;
}

// the template arguments of a call of a function template: those given
// (f<int> (...)), then those deduced from the call's (typed) arguments, then
// the defaults
static int deduce_call (TmplInfo *ti, Template *tm, TArg *targs, Node *args, Token *at, Ty **types, long long *vals)
{
	int bound[16], np = nparams_of (tm), i;
	Node *a;
	Decl *d, *pd;
	TParam *p;
	TArg *ta;
	if (np > 16)
		error_at (at, "more than 16 template parameters");
	memset (bound, 0, sizeof bound);
	memset (types, 0, 16 * sizeof *types);
	memset (vals, 0, 16 * sizeof *vals);
	// the arguments given, f<int> (...)
	for (ta = targs, p = tm->params, i = 0; ta && p; ta = ta->next, p = p->next, i++) {
		if (p->is_type) {
			if (!ta->type)
				error_at (at, "a template's argument %d is a type", i + 1);
			types[i] = type_name_type (ta->type);
		} else {
			if (!ta->expr)
				error_at (at, "a template's argument %d is a value", i + 1);
			vals[i] = const_value (ta->expr);
		}
		bound[i] = 2;
	}
	if (ta)
		error_at (at, "too many template arguments");
	// the rest from the call's arguments
	if (!ti->pattern) {
		Token *names[16];
		int k = 0;
		for (p = tm->params; p; p = p->next)
			if (p->is_type && p->name)
				names[k++] = p->name;
		ti->pattern = parse_decl_from (copy_range (tm->start, tm->end), names, k);
	}
	d = ti->pattern->decl;
	if (!d || !d->type || d->type->kind != TY_FUNC)
		error_at (at, "the function template '%.*s' is not a function", at->len, at->loc);
	for (pd = d->type->params, a = args; pd && a; pd = pd->next, a = a->next)
		if (!deduce (tm, pd->spec, pd->type, a->ty, 1, types, vals, bound))
			error_at (at, "the arguments of '%.*s' disagree about its template parameters", at->len, at->loc);
	for (p = tm->params, i = 0; p; p = p->next, i++)
		if (!bound[i]) {
			TArg *x;
			if (!p->def)
				error_at (at, "'%.*s': its template parameter %d is not deduced", at->len, at->loc, i + 1);
			x = parse_targ_from (copy_range (p->def, p->def_end), p->is_type);
			if (p->is_type)
				types[i] = type_name_type (x->type);
			else
				vals[i] = const_value (x->expr);
		}
	return np;
}

// a template's declaration, as sema meets it at file scope
static void register_template (Node *n)
{
	Template *tm = n->tmpl;
	Sym *y;
	int i;
	switch (tm->kind) {
	case TM_CLASS: case TM_FUNC:
		if (tm->name->kind != TK_IDENT)
			error_at (tm->tok, "a template of what has no name");
		y = find_in (file_scope, tm->name);
		if (!y || y->kind != S_TMPL) {
			y = add_sym (file_scope, tm->name, S_TMPL, ty_void);
			y->ti = xalloc (sizeof (TmplInfo));
		}
		if (!y->ti->tm || has_body (tm))
			y->ti->tm = tm;
		y->ti->is_func = tm->kind == TM_FUNC;
		return;
	case TM_SPEC:
		if (tm->params)
			error_at (tm->tok, "partial specializations are not supported");
		if (!equal (tm->name->next, "<"))
			error_at (tm->tok, "explicit specializations of function templates are not supported");
		y = find_in (file_scope, tm->name);
		if (!y || y->kind != S_TMPL || y->ti->is_func)
			error_at (tm->name, "a specialization of '%.*s', which is not a class template", tm->name->len, tm->name->loc);
		if (y->ti->nspecs == 64)
			error_at (tm->tok, "more than 64 specializations of one template");
		y->ti->specs[y->ti->nspecs++] = tm;
		return;
	case TM_MEMBER:
		y = find_in (file_scope, tm->qual);
		if (y && y->kind == S_TMPL && !y->ti->is_func) {
			// X<T>::f: for each instance there is, and those to come
			Inst *in;
			if (y->ti->nmembers == 256)
				error_at (tm->tok, "more than 256 members of one class template outside it");
			y->ti->members[y->ti->nmembers++] = tm;
			for (in = y->ti->insts; in; in = in->next)
				instantiate_member (y->ti, tm, in, n);
			return;
		}
		// a member template of a class (THD::binlog_prepare_pending_rows_event):
		// its definition, instantiated where it is called (X2b)
		if (has_body (tm)) {
			Sym *t = find_sym (tm->qual);
			if (t && t->kind == S_TYPEDEF && class_of (t->ty)) {
				Class *k = class_of (t->ty);
				Sym *m = find_in (k->scope, tm->name);
				if (!m || m->kind != S_TMPL || !m->ti->owner)
					error_at (tm->name, "'%.*s' is not a member template of '%.*s'", tm->name->len, tm->name->loc,
					          tm->qual->len, tm->qual->loc);
				m->ti->tm = tm;
			}
		}
		return;
	case TM_INST:
		// template class X<Y>;: the instantiations are made where they are used
		(void)i;
		return;
	}
}

// C++: the unit's global objects constructed before main, and destroyed
// after it, last first (c4's .c4r constructor and destructor lists)
static Node *unit_function (const char *what, const char *attr, Node *body)
{
	Node *f = mk (ND_RAWFUNC, 0), *b = mk (ND_BLOCK, 0);
	const char *u = opt_unit ? opt_unit : "unit", *s = strrchr (u, '/');
	char *name = xstrndup (s ? s + 1 : u, strlen (s ? s + 1 : u)), *p;
	for (p = name; *p; p++)
		if (!isalnum ((unsigned char)*p))
			*p = '_';
	f->tok = make_ident (body->tok, xformat ("static void __attribute__ ((%s)) __c4x_%s_%s (void)", attr, what, name));
	b->body = body;
	f->body = b;
	return f;
}

void sema (Node *unit)
{
	Node *n, *last = 0;
	types_init ();
	sc = 0;
	push_scope ();
	file_scope = sc;
	pack_cur = 0;
	pack_sp = 0;
	cs = 0;
	init_stmts = 0;
	init_tail = &init_stmts;
	fini_stmts = 0;
	rt_declared = 0;
	pmf_declared = 0;
	pending = 0;
	n_thunks = 0;
	n_rettypes = 0;
	for (n = unit; n; n = n->next) {
		cur_top = n;
		// X1: in an unnamed namespace, functions and objects are the unit's
		if (n->anon_ns && (n->kind == ND_FUNCDEF || n->kind == ND_DECL)) {
			Decl *d;
			for (d = n->decl; d; d = d->next)
				if (d->name && d->spec && !(d->spec->storage & (ST_TYPEDEF | ST_EXTERN)))
					d->spec->storage |= ST_STATIC;
		}
		if (n->kind == ND_FUNCDEF)
			funcdef (n);
		else if (n->kind == ND_PRAGMA)
			pragma (n->tok);
		else if (n->kind == ND_TEMPLATE)
			register_template (n);	// X2
		else
			declaration (n->decl, 1);
		last = n;
	}
	cur_top = 0;
	{
		// X3: arrays of structs this unit never completes, as char[]
		Pending *p;
		for (p = pending; p; p = p->next)
			append (&p->top->pre, raw (p->d->name, xformat ("extern char %.*s[];", p->d->name->len, p->d->name->loc)));
		pending = 0;
	}
	if (last && init_stmts)
		append (&last->post, unit_function ("init", "constructor", init_stmts));
	if (last && fini_stmts)
		append (&last->post, unit_function ("fini", "destructor", fini_stmts));
}
