// parse.c -- C (as c4lc takes it) to the syntax tree of ast.h
//
// Recursive descent. A name is a type when a typedef in scope says so, so
// the parser keeps block scopes of the names declared in them.
#include "ast.h"

static Token *T;	// the next token

// C++: what the last declarator's name said besides the name, and whether a
// '(' after a declaration's name may hold a constructor's arguments
static Token *name_qual;	// X in X::name
static int name_dtor;		// ~X
static int ctor_args_ok;
// extern "C" { } and extern "C++" { }, nested: 1 for C. Outside them a
// header found through -isystem is C.
static int link_sp, link_stack[64];
// C++ (X1): unnamed namespaces open, each with the linkage depth it began at
static int ns_sp, ns_stack[64];

static void link_push (int c)
{
	if (link_sp == 64)
		error_at (T, "linkage specifications nested too deep");
	link_stack[link_sp++] = c;
}
static Token *ctor_name_at;	// a constructor's name, where specifiers stop

Token *make_ident (Token *like, const char *name)
{
	Token *t = copy_token (like);
	t->kind = TK_IDENT;
	t->loc = (char *)name;
	t->len = strlen (name);
	t->next = 0;
	return t;
}

// ---- scopes ----

typedef struct Name Name;
struct Name { Name *next; Token *tok; int is_typedef; int tmpl; };	// tmpl: TN_
enum { TN_NONE, TN_CLASS, TN_FUNC };	// C++ (X1): a class or function template's name
typedef struct Scope Scope;
struct Scope {
	Scope *up; Name *names;
	// C++ (X1): a class's members, which hide names outside in its member
	// functions; its bases' are looked in too
	int is_class;
	Scope *bases[8];
	int nbases;
};
static Scope *scope;

static void push_scope (void)
{
	Scope *s = xalloc (sizeof *s);
	s->up = scope;
	scope = s;
}

static void pop_scope (void)
{
	scope = scope->up;
}

static void declare (Token *name, int is_typedef)
{
	Name *n;
	Scope *s = scope;
	if (!name)
		return;
	// a type declared in a class (a nested type, a typedef) is where the
	// class is, under its own name, as sema hoists it
	while (is_typedef && s->is_class && s->up)
		s = s->up;
	n = xalloc (sizeof *n);
	n->tok = name;
	n->is_typedef = is_typedef;
	n->next = s->names;
	s->names = n;
}

static int same_name (Token *a, Token *b)
{
	return a->len == b->len && !memcmp (a->loc, b->loc, a->len);
}

static Name *find_in_scope (Scope *s, Token *t, int depth)
{
	Name *n;
	int i;
	for (n = s->names; n; n = n->next)
		if (same_name (n->tok, t))
			return n;
	if (depth < 16)
		for (i = 0; i < s->nbases; i++)
			if ((n = find_in_scope (s->bases[i], t, depth + 1)))
				return n;
	return 0;
}

static Name *find_name (Token *t)
{
	Scope *s;
	Name *n;
	if (t->kind != TK_IDENT)
		return 0;
	for (s = scope; s; s = s->up)
		if ((n = find_in_scope (s, t, 0)))
			return n;
	return 0;
}

// C++ (X1): each class's scope by its name, for its out-of-line member
// functions and for classes derived from it
typedef struct ClassScope ClassScope;
struct ClassScope { ClassScope *next; Token *name; Scope *s; };
static ClassScope *class_scopes;

static Scope *class_scope (Token *name)
{
	ClassScope *c;
	for (c = class_scopes; c; c = c->next)
		if (same_name (c->name, name))
			return c->s;
	return 0;
}

// a class's scope, its bases' from the base clause's tokens (to the '{')
static Scope *new_class_scope (Token *name, Token *bases)
{
	Scope *s = xalloc (sizeof *s);
	ClassScope *c = xalloc (sizeof *c);
	Token *t;
	int angle = 0;
	s->up = scope;
	s->is_class = 1;
	for (t = bases; t && !equal (t, "{") && t->kind != TK_EOF; t = t->next) {
		Scope *b;
		if (equal (t, "<")) angle++;
		else if (equal (t, ">")) angle--;
		else if (equal (t, ">>")) angle -= 2;
		else if (!angle && t->kind == TK_IDENT && !equal (t->next, "::") && (b = class_scope (t)) && s->nbases < 8)
			s->bases[s->nbases++] = b;
	}
	c->name = name;
	c->s = s;
	c->next = class_scopes;
	class_scopes = c;
	return s;
}

static int is_typedef_name (Token *t)
{
	Name *n = find_name (t);
	return n && n->is_typedef;
}

// C++ (X1): a class template's name, or a function template's
static int is_template_class (Token *t)
{
	Name *n = find_name (t);
	return n && n->tmpl == TN_CLASS;
}

static int is_template_func (Token *t)
{
	Name *n = find_name (t);
	return n && n->tmpl == TN_FUNC;
}

static void declare_template (Token *name, int tn)
{
	declare (name, tn == TN_CLASS);
	scope->names->tmpl = tn;
}

// ---- tokens ----

static int is (const char *s)
{
	return equal (T, s);
}

static Token *advance (void)
{
	Token *t = T;
	if (T->kind != TK_EOF)
		T = T->next;
	return t;
}

static int accept (const char *s)
{
	if (is (s)) {
		advance ();
		return 1;
	}
	return 0;
}

static Token *expect (const char *s)
{
	if (!is (s))
		error_at (T, "expected '%s'", s);
	return advance ();
}

static const char *type_words[] = { "void", "char", "short", "int", "long", "float", "double",
	"signed", "unsigned", "_Bool", "__signed__", "__signed", "__builtin_va_list",
	"_Float32", "_Float64", "_Float128", "_Float32x", "_Float64x", 0 };
static const char *qual_words[] = { "const", "volatile", "restrict", "__restrict", "__restrict__",
	"__const", "__const__", "__volatile", "__volatile__", 0 };
static const char *storage_words[] = { "typedef", "extern", "static", "auto", "register",
	"inline", "__inline", "__inline__", 0 };
static const char *keywords[] = { "break", "case", "continue", "default", "do", "else", "enum",
	"for", "goto", "if", "return", "sizeof", "struct", "switch", "union", "while",
	"__attribute__", "__attribute", "__extension__", 0 };

// C++'s words on top of C's
static const char *cxx_storage_words[] = { "virtual", "explicit", "mutable", 0 };
static const char *cxx_keywords[] = { "bool", "class", "new", "delete", "operator", "template",
	"namespace", "public", "private", "protected", "friend", "using", "true", "false", "try",
	"catch", "throw", "typename", "static_cast", "dynamic_cast", "reinterpret_cast",
	"const_cast", "typeid", 0 };

static int in_list (Token *t, const char **l)
{
	int i;
	if (t->kind != TK_IDENT)
		return 0;
	for (i = 0; l[i]; i++)
		if (equal (t, l[i]))
			return 1;
	return 0;
}

static int is_type_word (Token *t)
{
	return in_list (t, type_words) || (opt_cplusplus && (equal (t, "bool") || equal (t, "wchar_t")));
}

static int is_storage_word (Token *t)
{
	return in_list (t, storage_words) || (opt_cplusplus && in_list (t, cxx_storage_words));
}

static int is_keyword (Token *t)
{
	return in_list (t, type_words) || in_list (t, qual_words) || is_storage_word (t) || in_list (t, keywords) ||
	       (opt_cplusplus && in_list (t, cxx_keywords));
}

static int is_attribute (Token *t)
{
	return equal (t, "__attribute__") || equal (t, "__attribute");
}

// C++: a class name before '::' qualifies a name; it does not start a type
static int is_type_ident (Token *t)
{
	return is_typedef_name (t) && !(opt_cplusplus && equal (t->next, "::"));
}

// is T a type's name in any scope, though a member of the same name may hide
// it here (X::Inner names the type: Item_type_holder's geometry_type)
static int is_any_typedef_name (Token *t)
{
	Scope *s;
	Name *n;
	int i;
	if (t->kind != TK_IDENT)
		return 0;
	for (s = scope; s; s = s->up) {
		for (n = s->names; n; n = n->next)
			if (same_name (n->tok, t) && n->is_typedef)
				return 1;
		for (i = 0; i < s->nbases; i++)
			if ((n = find_in_scope (s->bases[i], t, 0)) && n->is_typedef)
				return 1;
	}
	return 0;
}

// C++: X::Inner or X::Y::Inner, a nested type (not X::X, a constructor):
// its last name, or 0
static Token *nested_class;	// the X of the last nested_type_name found

static Token *nested_type_name (Token *t)
{
	Token *u;
	if (!opt_cplusplus || !is_typedef_name (t) || !equal (t->next, "::"))
		return 0;
	for (u = t->next->next; is_any_typedef_name (u) && equal (u->next, "::") && u->next->next->kind == TK_IDENT;
	     u = u->next->next)
		t = u;
	if (!is_any_typedef_name (u) || same_name (t, u) || equal (u->next, "::"))
		return 0;
	nested_class = t;
	return u;
}

static int is_nested_type (Token *t)
{
	return nested_type_name (t) != 0;
}

static int is_typeof (Token *t)
{
	return (equal (t, "__typeof") || equal (t, "__typeof__") || equal (t, "typeof")) && equal (t->next, "(");
}

// can a type name start here (a cast, sizeof, a parameter)?
static int is_typename_start (Token *t)
{
	return is_type_word (t) || in_list (t, qual_words) || equal (t, "struct") || is_typeof (t) ||
	       equal (t, "union") || equal (t, "enum") || is_type_ident (t) || is_nested_type (t) || is_attribute (t) ||
	       equal (t, "__extension__") || (opt_cplusplus && equal (t, "class"));
}

// can a declaration start here?
static int is_decl_start (Token *t)
{
	return is_typename_start (t) || is_storage_word (t);
}

// ---- nodes ----

static Node *new_node (int kind, Token *tok)
{
	Node *n = xalloc (sizeof *n);
	n->kind = kind;
	n->tok = tok;
	return n;
}

static Type *new_type (int kind, Type *base)
{
	Type *t = xalloc (sizeof *t);
	t->kind = kind;
	t->base = base;
	return t;
}

static Type base_type = { TY_BASE };

// C++ (X1): inside a template's argument list, outside parentheses, '>'
// ends the list rather than comparing
static int no_gt;

static Node *expr (void);
static Node *assign (void);
static Node *conditional (void);
static Node *cast_expr (void);
static Node *compound_stmt (void);
static Node *stmt (void);
static Spec *parse_spec (int allow_storage);
static Type *declarator (Type *base, Token **name);
static Init *initializer (void);
static Decl *type_name (void);
static TArg *template_args (void);
static Template *template_decl (void);

// ---- attributes ----

static Attr *parse_attr (void)
{
	Attr *a = xalloc (sizeof *a);
	Token *start = advance ();	// __attribute__
	int depth = 0;
	a->start = start;
	if (!is ("("))
		error_at (T, "expected '(' after __attribute__");
	do {
		if (is ("("))
			depth++;
		else if (is (")"))
			depth--;
		if (T->kind == TK_EOF)
			error_at (start, "the attribute does not end");
		advance ();
	} while (depth);
	a->end = T;
	return a;
}

static Attr *attrs (Attr *list)
{
	// and an asm label, `name proto __asm__ ("alias")` (glibc's __REDIRECT),
	// kept as its tokens for gcc
	while (is_attribute (T) || ((equal (T, "__asm__") || equal (T, "__asm")) && equal (T->next, "("))) {
		Attr *a = parse_attr (), **p = &list;
		while (*p)
			p = &(*p)->next;
		*p = a;
	}
	return list;
}

// ---- specifiers ----

static Decl *struct_members (void);
static Decl *class_members (Token *cname);

// is the name known in any scope (as anything)?
static int name_known (Token *t)
{
	Scope *s;
	Name *n;
	for (s = scope; s; s = s->up)
		for (n = s->names; n; n = n->next)
			if (same_name (n->tok, t))
				return 1;
	return 0;
}

// C++: a class or enum tag names a type. A tag that is only referred to
// (struct stat st, beside a function stat) declares nothing new.
static void declare_tag (Token *tag, int defining)
{
	if (opt_cplusplus && tag && (defining || is (";") || !name_known (tag)))
		declare (tag, 1);
}

static void struct_spec (Spec *sp)
{
	sp->kind = equal (T, "union") ? SP_UNION : SP_STRUCT;
	sp->is_class = equal (T, "class");
	advance ();
	sp->tag_attrs = attrs (0);
	// C++: struct X::Y, a nested type, which is at file scope under its name
	while (opt_cplusplus && T->kind == TK_IDENT && equal (T->next, "::") && T->next->next->kind == TK_IDENT) {
		advance ();
		advance ();
	}
	if (T->kind == TK_IDENT && !is ("{"))
		sp->tag = advance ();
	if (opt_cplusplus && is (":") && sp->tag) {
		// a base clause (M5): kept as its tokens
		advance ();
		sp->bases = T;
		while (!is ("{")) {
			if (T->kind == TK_EOF || is (";"))
				error_at (T, "expected '{' after the base classes");
			advance ();
		}
	}
	declare_tag (sp->tag, is ("{"));
	if (is ("{")) {
		Scope *saved = scope;
		advance ();
		sp->has_body = 1;
		// C++: a named class's members in its own scope (an unnamed struct's
		// or union's are its class's)
		if (opt_cplusplus && sp->tag)
			scope = new_class_scope (sp->tag, sp->bases);
		sp->members = opt_cplusplus ? class_members (sp->tag) : struct_members ();
		scope = saved;
		expect ("}");
	} else if (!sp->tag)
		error_at (T, "expected a struct tag or '{'");
}

static void enum_spec (Spec *sp)
{
	Enumer head = {0}, *cur = &head;
	sp->kind = SP_ENUM;
	advance ();
	sp->tag_attrs = attrs (0);
	// C++: enum X::Y, as struct X::Y
	while (opt_cplusplus && T->kind == TK_IDENT && equal (T->next, "::") && T->next->next->kind == TK_IDENT) {
		advance ();
		advance ();
	}
	if (T->kind == TK_IDENT && !is ("{"))
		sp->tag = advance ();
	declare_tag (sp->tag, is ("{"));
	if (!is ("{")) {
		if (!sp->tag)
			error_at (T, "expected an enum tag or '{'");
		return;
	}
	advance ();
	sp->has_body = 1;
	while (!is ("}")) {
		Enumer *e = xalloc (sizeof *e);
		if (T->kind != TK_IDENT)
			error_at (T, "expected an enumerator");
		e->name = advance ();
		declare (e->name, 0);
		if (accept ("="))
			e->value = conditional ();
		cur = cur->next = e;
		if (!accept (","))
			break;
	}
	sp->enumers = head.next;
	expect ("}");
}

static void add_word (Spec *sp, Token *t)
{
	Token **w = xalloc (sizeof (Token *) * (sp->nwords + 1));
	if (sp->nwords)
		memcpy (w, sp->words, sizeof (Token *) * sp->nwords);
	w[sp->nwords++] = t;
	sp->words = w;
}

static Spec *parse_spec (int allow_storage)
{
	Spec *sp = xalloc (sizeof *sp);
	sp->tok = T;
	sp->extern_c = link_sp ? link_stack[link_sp - 1] : (T->file && T->file->c_header);
	for (;;) {
		if (is_storage_word (T)) {
			if (!allow_storage)
				error_at (T, "a storage class is not allowed here");
			if (equal (T, "typedef")) sp->storage |= ST_TYPEDEF;
			else if (equal (T, "extern")) sp->storage |= ST_EXTERN;
			else if (equal (T, "virtual")) sp->storage |= ST_VIRTUAL;
			else if (equal (T, "explicit")) sp->storage |= ST_EXPLICIT;
			else if (equal (T, "mutable")) sp->storage |= ST_MUTABLE;
			else if (equal (T, "static")) sp->storage |= ST_STATIC;
			else if (equal (T, "auto")) sp->storage |= ST_AUTO;
			else if (equal (T, "register")) sp->storage |= ST_REGISTER;
			else sp->storage |= ST_INLINE;
			advance ();
			continue;
		}
		if (in_list (T, qual_words)) {
			if (equal (T, "const") || equal (T, "__const") || equal (T, "__const__")) sp->qual |= Q_CONST;
			else if (equal (T, "volatile") || equal (T, "__volatile") || equal (T, "__volatile__")) sp->qual |= Q_VOLATILE;
			else sp->qual |= Q_RESTRICT;
			advance ();
			continue;
		}
		if (is_attribute (T)) {
			sp->attrs = attrs (sp->attrs);
			continue;
		}
		if (equal (T, "__extension__")) {
			advance ();
			continue;
		}
		if (sp->kind == SP_WORDS && sp->nwords == 0 &&
		    (equal (T, "struct") || equal (T, "union") || (opt_cplusplus && equal (T, "class")))) {
			struct_spec (sp);
			continue;
		}
		if (sp->kind == SP_WORDS && sp->nwords == 0 && is_typeof (T)) {
			// __typeof (e) or __typeof (T): gcc's, as glibc's headers use it
			int save = no_gt;
			advance ();
			expect ("(");
			no_gt = 0;
			if (is_typename_start (T))
				sp->typeof_type = type_name ();
			else
				sp->typeof_expr = expr ();
			no_gt = save;
			expect (")");
			sp->kind = SP_TYPEOF;
			continue;
		}
		if (sp->kind == SP_WORDS && sp->nwords == 0 && equal (T, "enum")) {
			enum_spec (sp);
			continue;
		}
		if (is_type_word (T) && sp->kind == SP_WORDS && !sp->is_typedef_name) {
			add_word (sp, advance ());
			continue;
		}
		if (opt_cplusplus && equal (T, "typename") && sp->kind == SP_WORDS && sp->nwords == 0) {
			// typename X::Y: a type, as the name after it says
			advance ();
			continue;
		}
		if (opt_cplusplus && sp->kind == SP_WORDS && sp->nwords == 0 && is_template_class (T) &&
		    equal (T->next, "<") && T != ctor_name_at) {
			// X<args>, a class template's instantiation (X1)
			add_word (sp, advance ());
			sp->is_typedef_name = 1;
			sp->has_targs = 1;
			sp->targs = template_args ();
			continue;
		}
		if (opt_cplusplus && sp->kind == SP_WORDS && sp->nwords == 0 && is_nested_type (T)) {
			// X::Inner: a nested type, which is at file scope under its own name
			Token *u = nested_type_name (T);
			sp->nested_in = nested_class;	// X3: found in that class first
			T = u;
			add_word (sp, advance ());
			sp->is_typedef_name = 1;
			continue;
		}
		if (sp->kind == SP_WORDS && sp->nwords == 0 && is_type_ident (T) &&
		    // C++: X(...) inside class X, or X::X, is a constructor
		    !(opt_cplusplus && T == ctor_name_at)) {
			add_word (sp, advance ());
			sp->is_typedef_name = 1;
			continue;
		}
		break;
	}
	return sp;
}

// ---- declarators ----

static void ptr_quals (Type *p)
{
	for (;;) {
		if (in_list (T, qual_words)) {
			if (equal (T, "const") || equal (T, "__const") || equal (T, "__const__")) p->qual |= Q_CONST;
			else if (equal (T, "volatile") || equal (T, "__volatile") || equal (T, "__volatile__")) p->qual |= Q_VOLATILE;
			else p->qual |= Q_RESTRICT;
			advance ();
		} else if (is_attribute (T))
			p->attrs = attrs (p->attrs);
		else
			return;
	}
}

static Decl *params (Type *fn)
{
	Decl head = {0}, *cur = &head;
	if (is (")")) {
		fn->oldstyle = !opt_cplusplus;	// C++: f() is f(void)
		return 0;
	}
	if (equal (T, "void") && equal (T->next, ")")) {
		advance ();
		return 0;
	}
	// K&R: an identifier list
	if (!opt_cplusplus && T->kind == TK_IDENT && !is_typename_start (T) && !in_list (T, storage_words) &&
	    (equal (T->next, ",") || equal (T->next, ")"))) {
		fn->oldstyle = 1;
		for (;;) {
			Decl *d = xalloc (sizeof *d);
			if (T->kind != TK_IDENT)
				error_at (T, "expected a parameter name");
			d->name = d->tok = advance ();
			cur = cur->next = d;
			if (!accept (","))
				break;
		}
		return head.next;
	}
	for (;;) {
		Decl *d;
		if (is ("...")) {
			advance ();
			fn->variadic = 1;
			break;
		}
		d = xalloc (sizeof *d);
		d->tok = T;
		d->spec = parse_spec (1);
		d->first_of_spec = 1;
		d->type = declarator (&base_type, &d->name);
		d->attrs = attrs (0);
		if (opt_cplusplus && accept ("=")) {
			// a default argument
			d->init = xalloc (sizeof (Init));
			d->init->tok = T;
			d->init->expr = assign ();
		}
		cur = cur->next = d;
		if (!accept (","))
			break;
	}
	return head.next;
}

static Type *type_suffix (Type *base)
{
	if (is ("[")) {
		Type *a = new_type (TY_ARRAY, 0);
		advance ();
		while (equal (T, "static") || in_list (T, qual_words))
			advance ();
		if (!is ("]"))
			a->len = assign ();
		expect ("]");
		a->base = type_suffix (base);
		return a;
	}
	if (is ("(")) {
		Type *f = new_type (TY_FUNC, base);
		int save = ctor_args_ok;
		advance ();
		push_scope ();
		ctor_args_ok = 0;
		f->params = params (f);
		ctor_args_ok = save;
		pop_scope ();
		expect (")");
		if (opt_cplusplus) {
			while (is ("const") || is ("volatile")) {
				f->const_method = 1;
				advance ();
			}
			// throw (...) and noexcept [(...)] (glibc's __THROW): nothing,
			// with no exceptions at all
			if (is ("throw") || is ("noexcept")) {
				int d = 0;
				int paren = equal (T->next, "(");
				advance ();
				if (paren)
					do {
						if (T->kind == TK_EOF)
							error_at (T, "an unterminated exception specification");
						if (is ("("))
							d++;
						else if (is (")"))
							d--;
						advance ();
					} while (d > 0);
			}
		}
		return f;
	}
	return base;
}

// C++: after a declaration's name, does '(' begin parameters (a function)
// or a constructor's arguments (an object)?
static int looks_like_params (void)
{
	Token *n = T->next;
	return equal (n, ")") || equal (n, "...") || is_decl_start (n);
}

// C++: a name after 'operator', as one made token ("operator==")
static Token *operator_name (void)
{
	Token *op = advance ();	// operator
	char *s;
	if (equal (T, "(") && equal (T->next, ")")) {
		advance ();
		advance ();
		return make_ident (op, "operator()");
	}
	if (equal (T, "[") && equal (T->next, "]")) {
		advance ();
		advance ();
		return make_ident (op, "operator[]");
	}
	if (equal (T, "new") || equal (T, "delete")) {
		Token *w = advance ();
		int arr = equal (T, "[") && equal (T->next, "]");
		if (arr) {
			advance ();
			advance ();
		}
		return make_ident (op, xformat ("operator %.*s%s", w->len, w->loc, arr ? "[]" : ""));
	}
	if (T->kind != TK_PUNCT)
		error_at (T, "conversion operators are not supported");
	s = xformat ("operator%.*s", T->len, T->loc);
	advance ();
	return make_ident (op, s);
}

// does the '(' at T begin a nested declarator, rather than parameters?
static int nested_declarator (void)
{
	Token *n = T->next;
	if (equal (n, "*") || equal (n, "(") || equal (n, "[") || is_attribute (n))
		return 1;
	if (opt_cplusplus && (equal (n, "&") || (n->kind == TK_IDENT && equal (n->next, "::") && equal (n->next->next, "*"))))
		return 1;	// (&r), (X::*p)
	if (n->kind == TK_IDENT && !is_typename_start (n) && !in_list (n, storage_words) && !equal (n, "..."))
		return 1;
	return 0;
}

static Token *skip_parens (Token *t)
{
	int depth = 0;
	do {
		if (equal (t, "("))
			depth++;
		else if (equal (t, ")"))
			depth--;
		if (t->kind == TK_EOF)
			error_at (t, "unbalanced parentheses");
		t = t->next;
	} while (depth);
	return t;
}

static Type *declarator (Type *base, Token **name)
{
	name_qual = 0;
	name_dtor = 0;
	for (;;) {
		Type *p;
		if (is ("*") || (opt_cplusplus && is ("&"))) {
			p = new_type (is ("&") ? TY_REF : TY_PTR, base);
			advance ();
		} else if (opt_cplusplus && T->kind == TK_IDENT && equal (T->next, "::") && equal (T->next->next, "*")) {
			// X::*, a pointer to a member of X (X1: parsed)
			p = new_type (TY_MEMPTR, base);
			p->cls = advance ();
			advance ();
			advance ();
		} else
			break;
		ptr_quals (p);
		base = p;
	}
	if (opt_cplusplus && !is ("(")) {
		// a name, qualified (X::f, X::X, X::~X, ::f) or an operator
		Token *q = 0;
		int dtor = 0;
		Type *r;
		if (is ("::"))
			advance ();
		// X::f, and X::Y::f (a nested class's member: Y's, as nested
		// classes are at file scope under their own names)
		while (T->kind == TK_IDENT && equal (T->next, "::") && T->next->next->kind != TK_EOF) {
			q = advance ();
			advance ();
		}
		if (is ("~")) {
			advance ();
			dtor = 1;
		}
		if (is ("operator"))
			*name = operator_name ();
		else if (T->kind == TK_IDENT && !is_keyword (T))
			*name = advance ();
		else if (q || dtor)
			error_at (T, "expected a name");
		if (*name && ctor_args_ok && is ("(") && !looks_like_params ()) {
			r = base;	// X x(args): the caller reads the arguments
		} else
			r = type_suffix (base);
		name_qual = q;
		name_dtor = dtor;
		return r;
	}
	if (is ("(") && nested_declarator ()) {
		Token *start = T, *after;
		Type *suffixed, *inner;
		T = skip_parens (start);
		suffixed = type_suffix (base);
		after = T;
		T = start->next;
		inner = declarator (suffixed, name);
		expect (")");
		T = after;
		return inner;
	}
	if (T->kind == TK_IDENT && !is_keyword (T)) {
		*name = advance ();
	}
	return type_suffix (base);
}

static Decl *type_name (void)
{
	Decl *d = xalloc (sizeof *d);
	d->tok = T;
	d->spec = parse_spec (0);
	d->first_of_spec = 1;
	d->type = declarator (&base_type, &d->name);
	if (d->name)
		error_at (d->name, "a type name has no name");
	return d;
}

// ---- C++: templates (X1) ----

// '>' closing a template's list; '>>' closes two (C++98 wants '> >', g++
// takes both), so the first '>' is taken and the second stays
static void close_angle (void)
{
	if (is (">>")) {
		Token *t = copy_token (T);
		t->loc++;
		t->len = 1;
		T = t;
		return;
	}
	expect (">");
}

// <args> after a template's name: types, or constant expressions
static TArg *template_args (void)
{
	TArg head = {0}, *cur = &head;
	expect ("<");
	while (!is (">") && !is (">>")) {
		TArg *a = xalloc (sizeof *a);
		if (is_typename_start (T)) {
			a->type = type_name ();
		} else {
			no_gt++;
			a->expr = conditional ();
			no_gt--;
		}
		cur = cur->next = a;
		if (!accept (","))
			break;
	}
	close_angle ();
	return head.next;
}

// T past the end of the declaration that starts at T: a ';' at its own
// depth, or a body in braces (and for a class, the ';' after it)
static void skip_template_body (int is_class)
{
	int depth = 0;
	for (;;) {
		if (T->kind == TK_EOF)
			error_at (T, "the template's declaration does not end");
		if (is ("(") || is ("["))
			depth++;
		else if (is (")") || is ("]"))
			depth--;
		else if (depth == 0 && is (";")) {
			advance ();
			return;
		} else if (depth == 0 && is ("{")) {
			int b = 0;
			do {
				if (T->kind == TK_EOF)
					error_at (T, "the template's body does not end");
				if (is ("{"))
					b++;
				else if (is ("}"))
					b--;
				advance ();
			} while (b);
			if (!is_class)
				return;
			continue;
		}
		advance ();
	}
}

// template <params> declaration; template<> declaration (an explicit
// specialization); template declaration (an explicit instantiation). The
// declaration is kept as its tokens, and its name declared as a template's.
static Template *template_decl (void)
{
	Template *tm = xalloc (sizeof *tm);
	Token *t;
	int depth;
	tm->tok = expect ("template");
	if (!is ("<")) {
		tm->kind = TM_INST;
		tm->start = T;
		skip_template_body (0);
		tm->end = T;
		return tm;
	}
	advance ();
	{
		TParam head = {0}, *cur = &head;
		while (!is (">")) {
			TParam *p = xalloc (sizeof *p);
			if ((is ("class") || is ("typename")) && (equal (T->next, ">") || equal (T->next, ",") ||
			    equal (T->next, "=") || (T->next->kind == TK_IDENT && !is_keyword (T->next)))) {
				advance ();
				p->is_type = 1;
				if (T->kind == TK_IDENT && !is (">") && !is (","))
					p->name = advance ();
			} else if (is ("template"))
				error_at (T, "template template parameters are not supported");
			else {
				p->decl = xalloc (sizeof (Decl));
				p->decl->tok = T;
				p->decl->spec = parse_spec (0);
				p->decl->first_of_spec = 1;
				p->decl->type = declarator (&base_type, &p->name);
			}
			if (accept ("=")) {
				int d = 0;
				p->def = T;
				while (!(d == 0 && (is (",") || is (">")))) {
					if (T->kind == TK_EOF)
						error_at (T, "a template parameter's default does not end");
					if (is ("(") || is ("<"))
						d++;
					else if (is (")") || is (">"))
						d--;
					advance ();
				}
				p->def_end = T;
			}
			cur = cur->next = p;
			if (!accept (","))
				break;
		}
		tm->params = head.next;
	}
	expect (">");
	tm->start = T;
	// what it declares: a class (its tag; with <...> after the tag, a
	// specialization), or the name before the first '(' at depth 0
	t = T;
	while (in_list (t, storage_words) || equal (t, "virtual") || equal (t, "explicit"))
		t = t->next;
	if (equal (t, "class") || equal (t, "struct") || equal (t, "union")) {
		t = t->next;
		while (is_attribute (t)) {
			int d = 0;
			t = t->next;
			do {
				if (equal (t, "(")) d++;
				else if (equal (t, ")")) d--;
				t = t->next;
			} while (d);
		}
		if (t->kind == TK_IDENT && !equal (t->next, "::")) {
			// template <...> class X {...}; or class X; and with X<...>
			// after the tag, a specialization
			tm->name = t;
			tm->kind = equal (t->next, "<") ? TM_SPEC : TM_CLASS;
			if (tm->kind == TM_CLASS)
				declare_template (t, TN_CLASS);
			skip_template_body (1);
			tm->end = T;
			return tm;
		}
	}
	// a function (or a static data member) and where its name is: the
	// identifier before the first '(' at depth 0 (or before ';' or '=')
	depth = 0;
	for (t = T; ; t = t->next) {
		if (t->kind == TK_EOF)
			error_at (tm->tok, "the template's declaration does not end");
		if (depth == 0 && (equal (t->next, "(") || equal (t->next, ";") || equal (t->next, "=")) &&
		    (t->kind == TK_IDENT || equal (t, ">"))) {
			break;
		}
		if (equal (t, "<"))
			depth++;
		else if (equal (t, ">"))
			depth--;
		else if (equal (t, ">>"))
			depth -= 2;
		if (equal (t, "operator"))
			break;
	}
	tm->name = t;
	// X::f or X<T>::f: an out-of-line member, of class X
	if (t != T) {
		Token *q, *before = 0, *colons = 0;
		for (q = T; q->next != t; q = q->next)
			;
		if (equal (q, "::") && q != T) {
			colons = q;
			for (q = T; q->next != colons; q = q->next)
				;
			before = q;
		}
		if (before && before->kind == TK_IDENT)
			tm->qual = before;
		else if (before && equal (before, ">")) {
			// the identifier whose <...> ends there
			int d = 0;
			Token *s, *last = 0;
			for (s = T; s != colons; s = s->next) {
				if (s->kind == TK_IDENT && equal (s->next, "<") && d == 0)
					last = s;
				if (equal (s, "<")) d++;
				else if (equal (s, ">")) d--;
			}
			tm->qual = last;
		}
	}
	if (tm->qual)
		tm->kind = TM_MEMBER;
	else if (!tm->params)
		tm->kind = TM_SPEC;
	else {
		tm->kind = TM_FUNC;
		if (tm->name->kind == TK_IDENT && !equal (tm->name, "operator"))
			declare_template (tm->name, TN_FUNC);
	}
	skip_template_body (0);
	tm->end = T;
	return tm;
}

static Decl *struct_members (void)
{
	Decl head = {0}, *cur = &head;
	while (!is ("}")) {
		Spec *sp;
		int first = 1;
		if (T->kind == TK_PRAGMA) {
			Decl *d = xalloc (sizeof *d);
			d->is_pragma = 1;
			d->tok = advance ();
			cur = cur->next = d;
			continue;
		}
		if (accept (";"))
			continue;
		sp = parse_spec (0);
		if (is (";")) {
			// an anonymous struct or union member
			Decl *d = xalloc (sizeof *d);
			d->spec = sp;
			d->first_of_spec = 1;
			d->tok = sp->tok;
			cur = cur->next = d;
			advance ();
			continue;
		}
		for (;;) {
			Decl *d = xalloc (sizeof *d);
			d->spec = sp;
			d->tok = T;
			d->first_of_spec = first;
			first = 0;
			if (!is (":"))
				d->type = declarator (&base_type, &d->name);
			else
				d->type = &base_type;
			if (accept (":"))
				d->width = conditional ();
			d->attrs = attrs (0);
			cur = cur->next = d;
			if (!accept (","))
				break;
		}
		expect (";");
	}
	return head.next;
}

// C++: a constructor's init list, after the ':'
static MemInit *mem_inits (void)
{
	MemInit head = {0}, *cur = &head;
	for (;;) {
		MemInit *m = xalloc (sizeof *m);
		Node ah = {0}, *ac = &ah;
		if (T->kind != TK_IDENT)
			error_at (T, "expected a member to initialize");
		m->name = advance ();
		if (opt_cplusplus && is ("<") && is_template_class (m->name))
			template_args ();	// a base X<T> (X1), known by its name
		expect ("(");
		while (!is (")")) {
			ac = ac->next = assign ();
			if (!accept (","))
				break;
		}
		expect (")");
		m->args = ah.next;
		cur = cur->next = m;
		if (!accept (","))
			break;
	}
	return head.next;
}

// a function's body, its parameters in scope
static Node *function_body (Decl *d)
{
	Node *body;
	Decl *p;
	push_scope ();
	if (d->type && d->type->kind == TY_FUNC)
		for (p = d->type->params; p; p = p->next)
			declare (p->name, 0);
	body = compound_stmt ();
	pop_scope ();
	return body;
}

// X2b: friend functions, declared at file scope after the class's
// declaration, as g++'s friend injection did (MySQL's stringcmp,
// rb_delete_fixup and foreign_key_prefix are declared only so); none in a
// template's instance
static Node *friends, **friends_end = &friends;
static int no_friends;
static Node *declaration (int top);

// a friend declaration that declares a function: no class, no operator, no
// body (those are skipped as before)
static int friend_function (Token *t)
{
	int depth = 0;
	if (equal (t, "class") || equal (t, "struct") || equal (t, "union") || equal (t, "template"))
		return 0;
	for (; t->kind != TK_EOF; t = t->next) {
		if (depth == 0 && equal (t, ";"))
			return 1;
		if (equal (t, "operator") || equal (t, "{") || equal (t, "::"))
			return 0;
		if (equal (t, "(")) depth++;
		if (equal (t, ")")) depth--;
	}
	return 0;
}

// skip to the ';' that ends a declaration (friend), keeping to its braces
static void skip_declaration (void)
{
	int depth = 0;
	while (!(depth == 0 && is (";"))) {
		if (T->kind == TK_EOF)
			error_at (T, "the declaration does not end");
		if (is ("{") || is ("(")) depth++;
		if (is ("}") || is (")")) depth--;
		advance ();
	}
	advance ();
}

// C++: a class body. Data members as struct_members reads them, and member
// functions (declared, or defined inline), constructors, destructors,
// static members and nested types; access specifiers and friends are
// skipped.
static Decl *class_members (Token *cname)
{
	Decl head = {0}, *cur = &head;
	while (!is ("}")) {
		Spec *sp;
		int first = 1;
		Token *t;
		if (T->kind == TK_PRAGMA) {
			Decl *d = xalloc (sizeof *d);
			d->is_pragma = 1;
			d->tok = advance ();
			cur = cur->next = d;
			continue;
		}
		if (accept (";"))
			continue;
		if ((is ("public") || is ("private") || is ("protected")) && equal (T->next, ":")) {
			advance ();
			advance ();
			continue;
		}
		if (is ("friend")) {
			if (!no_friends && friend_function (T->next)) {
				Node *n;
				advance ();
				n = declaration (1);
				*friends_end = n;
				friends_end = &n->next;
				continue;
			}
			skip_declaration ();
			continue;
		}
		if (is ("template")) {
			// a member template (X1: kept as its tokens)
			Decl *d = xalloc (sizeof *d);
			d->tok = T;
			d->tmpl = template_decl ();
			d->name = d->tmpl->name;
			cur = cur->next = d;
			continue;
		}
		if (is ("using")) {
			// using Base::name; (MYSQL_BIN_LOG's, of a private base)
			Decl *d = xalloc (sizeof *d);
			d->tok = advance ();
			d->is_using = 1;
			if (is ("namespace"))
				error_at (T, "'using namespace' in a class");
			accept ("typename");
			accept ("::");
			while (T->kind == TK_IDENT && equal (T->next, "::")) {
				d->qual = advance ();
				advance ();
			}
			if (is ("operator"))
				d->name = operator_name ();
			else if (T->kind == TK_IDENT)
				d->name = advance ();
			else
				error_at (T, "expected a name after 'using'");
			expect (";");
			cur = cur->next = d;
			continue;
		}
		// a constructor or destructor: [specifiers] X( or [specifiers] ~X(
		for (t = T; is_storage_word (t); t = t->next)
			;
		ctor_name_at = 0;
		if (cname && t->kind == TK_IDENT && same_name (t, cname) && equal (t->next, "("))
			ctor_name_at = t;
		sp = parse_spec (1);
		ctor_name_at = 0;
		if (is (";")) {
			// an anonymous struct or union member, or a nested type
			Decl *d = xalloc (sizeof *d);
			d->spec = sp;
			d->first_of_spec = 1;
			d->tok = sp->tok;
			cur = cur->next = d;
			advance ();
			continue;
		}
		for (;;) {
			Decl *d = xalloc (sizeof *d);
			d->spec = sp;
			d->tok = T;
			d->first_of_spec = first;
			first = 0;
			if (!is (":"))
				d->type = declarator (&base_type, &d->name);
			else
				d->type = &base_type;
			d->qual = name_qual;
			d->is_dtor = name_dtor;
			if (cname && d->name && same_name (d->name, cname) && d->type->kind == TY_FUNC && !sp->nwords &&
			    sp->kind == SP_WORDS)
				d->is_ctor = !d->is_dtor;
			// a member's name hides the same name outside, in the class's
			// member functions (File_parser's file_type, an enum outside)
			if (d->name && !(sp->storage & ST_TYPEDEF) && !d->is_ctor && !d->is_dtor && !d->qual)
				declare (d->name, 0);
			if (d->type && d->type->kind == TY_FUNC && (sp->storage & ST_TYPEDEF)) {
				// typedef void Copy_func (Copy_field *); a function type's name
				declare (d->name, 1);
				d->attrs = attrs (0);
				cur = cur->next = d;
				if (!accept (","))
					break;
				continue;
			}
			if (d->type && d->type->kind == TY_FUNC) {
				d->attrs = attrs (0);
				if (is ("=") && equal (T->next, "0")) {
					advance ();
					advance ();
					d->pure = 1;
				}
				if (accept (":")) {
					if (!d->is_ctor)
						error_at (T, "an init list on what is not a constructor");
					d->inits = mem_inits ();
					if (!is ("{"))
						error_at (T, "expected the constructor's body");
				}
				if (is ("{")) {
					d->body = function_body (d);
					cur = cur->next = d;
					accept (";");
					break;
				}
				cur = cur->next = d;
				if (!accept (","))
					break;
				continue;
			}
			if (sp->storage & ST_TYPEDEF)
				declare (d->name, 1);
			if (accept (":"))
				d->width = conditional ();
			d->attrs = attrs (0);
			if (accept ("="))
				d->init = initializer ();	// a static const member's value
			cur = cur->next = d;
			if (!accept (","))
				break;
		}
		if (cur->body)
			continue;
		expect (";");
	}
	return head.next;
}

// ---- initializers ----

static Init *initializer (void)
{
	Init *in = xalloc (sizeof *in);
	in->tok = T;
	if (!is ("{")) {
		in->expr = assign ();
		return in;
	}
	advance ();
	in->is_list = 1;
	{
		InitItem head = {0}, *cur = &head;
		while (!is ("}")) {
			InitItem *it = xalloc (sizeof *it);
			Desig dh = {0}, *dc = &dh;
			for (;;) {
				if (is (".") && T->next->kind == TK_IDENT) {
					Desig *d = xalloc (sizeof *d);
					advance ();
					d->field = advance ();
					dc = dc->next = d;
				} else if (is ("[")) {
					Desig *d = xalloc (sizeof *d);
					advance ();
					d->index = conditional ();
					expect ("]");
					dc = dc->next = d;
				} else
					break;
			}
			it->desig = dh.next;
			if (it->desig)
				expect ("=");
			it->init = initializer ();
			cur = cur->next = it;
			if (!accept (","))
				break;
		}
		in->items = head.next;
	}
	expect ("}");
	return in;
}

// ---- declarations ----

static int is_function (Type *t)
{
	return t && t->kind == TY_FUNC;
}

// a declaration (Spec and declarators); a function definition if top and
// the first declarator is a function with a body
static Node *declaration (int top)
{
	Node *n = new_node (ND_DECL, T);
	Spec *sp = parse_spec (1);
	Decl head = {0}, *cur = &head;
	int first = 1;
	if (is (";")) {
		Decl *d = xalloc (sizeof *d);
		d->spec = sp;
		d->first_of_spec = 1;
		d->tok = sp->tok;
		n->decl = d;
		advance ();
		return n;
	}
	for (;;) {
		Decl *d = xalloc (sizeof *d);
		d->spec = sp;
		d->tok = T;
		d->first_of_spec = first;
		ctor_args_ok = opt_cplusplus && !(sp->storage & ST_TYPEDEF);
		d->type = declarator (&base_type, &d->name);
		ctor_args_ok = 0;
		d->qual = name_qual;
		d->is_dtor = name_dtor;
		d->attrs = attrs (0);
		if (!d->name)
			error_at (d->tok, "expected a name in the declaration");
		if (d->qual && is_function (d->type) && same_name (d->qual, d->name) && !sp->nwords && sp->kind == SP_WORDS)
			d->is_ctor = !d->is_dtor;
		// X::f names a member, not a new name here
		if (!d->qual)
			declare (d->name, (sp->storage & ST_TYPEDEF) != 0);
		if (opt_cplusplus && is ("(") && !is_function (d->type)) {
			// X x(args)
			Node ah = {0}, *ac = &ah;
			advance ();
			while (!is (")")) {
				ac = ac->next = assign ();
				if (!accept (","))
					break;
			}
			expect (")");
			d->has_args = 1;
			d->args = ah.next;
		}
		if (top && first && is_function (d->type) && !(sp->storage & ST_TYPEDEF) &&
		    (is ("{") || (opt_cplusplus && is (":")) ||
		     (d->type->oldstyle && d->type->params && !is (";") && !is (",")))) {
			Node *f = new_node (ND_FUNCDEF, n->tok);
			Decl *p;
			if (opt_cplusplus && accept (":")) {
				if (!d->is_ctor)
					error_at (T, "an init list on what is not a constructor");
				d->inits = mem_inits ();
			}
			// K&R parameter declarations
			if (!is ("{")) {
				Decl kh = {0}, *kc = &kh;
				push_scope ();
				while (!is ("{")) {
					Node *kd = declaration (0);
					Decl *x = kd->decl;
					kc->next = x;
					while (kc->next)
						kc = kc->next;
				}
				pop_scope ();
				d->kr = kh.next;
			}
			{
				// X::f's body sees X's members (X1)
				Scope *saved = scope, *cls = opt_cplusplus && d->qual ? class_scope (d->qual) : 0;
				if (cls) {
					Scope *s = xalloc (sizeof *s);
					s->up = scope;
					s->is_class = 1;
					s->bases[0] = cls;
					s->nbases = 1;
					scope = s;
				}
				push_scope ();
				for (p = d->type->params; p; p = p->next)
					declare (p->name, 0);
				for (p = d->kr; p; p = p->next)
					declare (p->name, 0);
				f->decl = d;
				f->body = compound_stmt ();
				pop_scope ();
				scope = saved;
			}
			return f;
		}
		if (accept ("="))
			d->init = initializer ();
		cur = cur->next = d;
		first = 0;
		if (!accept (","))
			break;
	}
	expect (";");
	n->decl = head.next;
	return n;
}

// ---- statements ----

static Node *compound_stmt (void)
{
	Node *n = new_node (ND_BLOCK, T);
	Node head = {0}, *cur = &head;
	expect ("{");
	push_scope ();
	while (!is ("}")) {
		if (T->kind == TK_EOF)
			error_at (n->tok, "the block does not end");
		cur = cur->next = stmt ();
	}
	pop_scope ();
	advance ();
	n->body = head.next;
	return n;
}

static int is_label (void)
{
	return T->kind == TK_IDENT && !is_keyword (T) && equal (T->next, ":") && !is_typedef_name (T);
}

// C++: a condition's declaration, `T x = e` up to its ')' (X1)
static Node *condition_decl (void)
{
	Node *d;
	Decl *x = xalloc (sizeof *x);
	x->tok = T;
	x->spec = parse_spec (0);
	x->first_of_spec = 1;
	x->type = declarator (&base_type, &x->name);
	if (!x->name)
		error_at (x->tok, "expected a name in the condition's declaration");
	declare (x->name, 0);
	expect ("=");
	x->init = xalloc (sizeof (Init));
	x->init->tok = T;
	x->init->expr = assign ();
	expect (")");
	d = new_node (ND_DECL, x->tok);
	d->decl = x;
	return d;
}

static Node *stmt (void)
{
	Token *t = T;
	Node *n;
	if (T->kind == TK_PRAGMA) {
		n = new_node (ND_PRAGMA, advance ());
		return n;
	}
	if (is ("{"))
		return compound_stmt ();
	if (accept (";"))
		return new_node (ND_NULL, t);
	if (accept ("if")) {
		n = new_node (ND_IF, t);
		expect ("(");
		if (opt_cplusplus && is_decl_start (T)) {
			// if (int e = f ()) ...: { int e = f (); if (e) ... } (X1)
			Node *b = new_node (ND_BLOCK, t), *d;
			push_scope ();
			d = condition_decl ();
			n->cond = new_node (ND_IDENT, d->decl->name);
			n->then = stmt ();
			if (accept ("else"))
				n->els = stmt ();
			pop_scope ();
			d->next = n;
			b->body = d;
			return b;
		}
		n->cond = expr ();
		expect (")");
		n->then = stmt ();
		if (accept ("else"))
			n->els = stmt ();
		return n;
	}
	if (accept ("while")) {
		n = new_node (ND_WHILE, t);
		expect ("(");
		if (opt_cplusplus && is_decl_start (T)) {
			// while (T *x = e) s: for (;;) { T *x = e; if (x) ; else break; s }
			// (X2b: List_iterator's `while (TABLE_LIST *tbl= li++)`)
			Node *f = new_node (ND_FOR, t), *b = new_node (ND_BLOCK, t), *d, *i;
			push_scope ();
			d = condition_decl ();
			i = new_node (ND_IF, t);
			i->cond = new_node (ND_IDENT, d->decl->name);
			i->then = new_node (ND_NULL, t);
			i->els = new_node (ND_BREAK, t);
			d->next = i;
			i->next = stmt ();
			pop_scope ();
			b->body = d;
			f->body = b;
			return f;
		}
		n->cond = expr ();
		expect (")");
		n->body = stmt ();
		return n;
	}
	if (accept ("do")) {
		n = new_node (ND_DO, t);
		n->body = stmt ();
		expect ("while");
		expect ("(");
		n->cond = expr ();
		expect (")");
		expect (";");
		return n;
	}
	if (accept ("for")) {
		n = new_node (ND_FOR, t);
		expect ("(");
		push_scope ();
		if (is_decl_start (T))
			n->decl = declaration (0)->decl;
		else {
			if (!is (";"))
				n->init_expr = expr ();
			expect (";");
		}
		if (!is (";"))
			n->cond = expr ();
		expect (";");
		if (!is (")"))
			n->inc = expr ();
		expect (")");
		n->body = stmt ();
		pop_scope ();
		return n;
	}
	if (accept ("switch")) {
		n = new_node (ND_SWITCH, t);
		expect ("(");
		n->cond = expr ();
		expect (")");
		n->body = stmt ();
		return n;
	}
	if (accept ("case")) {
		n = new_node (ND_CASE, t);
		n->cond = conditional ();
		expect (":");
		n->body = is ("}") ? new_node (ND_NULL, T) : stmt ();
		return n;
	}
	if (accept ("default")) {
		n = new_node (ND_DEFAULT, t);
		expect (":");
		n->body = is ("}") ? new_node (ND_NULL, T) : stmt ();
		return n;
	}
	if (accept ("break")) {
		expect (";");
		return new_node (ND_BREAK, t);
	}
	if (accept ("continue")) {
		expect (";");
		return new_node (ND_CONTINUE, t);
	}
	if (accept ("return")) {
		n = new_node (ND_RETURN, t);
		if (!is (";"))
			n->lhs = expr ();
		expect (";");
		return n;
	}
	if (accept ("goto")) {
		n = new_node (ND_GOTO, t);
		if (T->kind != TK_IDENT)
			error_at (T, "expected a label");
		n->name = advance ();
		expect (";");
		return n;
	}
	if (is_label ()) {
		n = new_node (ND_LABEL, t);
		n->name = advance ();
		advance ();	// ':'
		n->body = is ("}") ? new_node (ND_NULL, T) : stmt ();
		return n;
	}
	if ((is ("__asm__") || is ("__asm") || is ("asm")) &&
	    (equal (T->next, "(") || equal (T->next, "volatile") || equal (T->next, "__volatile__"))) {
		// an asm statement (glibc's and MySQL's, under __i386__: the gcc
		// oracle), kept as its text for gcc
		Buf b = {0};
		int d = 0;
		while (!(d == 0 && is (";"))) {
			if (T->kind == TK_EOF)
				error_at (t, "the asm statement does not end");
			if (is ("(")) d++;
			else if (is (")")) d--;
			if (b.n)
				buf_char (&b, ' ');
			buf_add (&b, T->loc, T->len);
			advance ();
		}
		advance ();
		buf_char (&b, ';');
		return new_node (ND_ASM, make_ident (t, b.p));
	}
	if (is_decl_start (T))
		return declaration (0);
	n = new_node (ND_EXPR_STMT, t);
	n->lhs = expr ();
	expect (";");
	return n;
}

// ---- expressions ----

static Node *binary (int kind, Token *op, Node *l, Node *r)
{
	Node *n = new_node (kind, l->tok);
	n->op = op;
	n->lhs = l;
	n->rhs = r;
	return n;
}

static Node *expr (void)
{
	Node *n = assign ();
	while (is (",")) {
		Token *op = advance ();
		n = binary (ND_COMMA, op, n, assign ());
	}
	return n;
}

static const char *assign_ops[] = { "=", "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=", "<<=", ">>=", 0 };

static Node *assign (void)
{
	Node *n = conditional ();
	int i;
	if (T->kind == TK_PUNCT)
		for (i = 0; assign_ops[i]; i++)
			if (is (assign_ops[i])) {
				Token *op = advance ();
				return binary (ND_ASSIGN, op, n, assign ());
			}
	return n;
}

static Node *logor (void);

static Node *conditional (void)
{
	Node *c = logor ();
	if (is ("?")) {
		Node *n = new_node (ND_COND, c->tok);
		n->op = advance ();
		n->cond = c;
		n->then = expr ();
		expect (":");
		n->els = conditional ();
		return n;
	}
	return c;
}

// the binary levels, loosest first
static const char *levels[][5] = {
	{ "||", 0 }, { "&&", 0 }, { "|", 0 }, { "^", 0 }, { "&", 0 },
	{ "==", "!=", 0 }, { "<", ">", "<=", ">=", 0 }, { "<<", ">>", 0 },
	{ "+", "-", 0 }, { "*", "/", "%", 0 },
	{ ".*", "->*", 0 }	// C++: a pointer to a member's (X1: parsed)
};
#define NLEVELS 11

static Node *binlevel (int lv)
{
	Node *n;
	if (lv == NLEVELS)
		return cast_expr ();
	n = binlevel (lv + 1);
	for (;;) {
		int i, hit = 0;
		for (i = 0; levels[lv][i]; i++)
			if (T->kind == TK_PUNCT && is (levels[lv][i]) && !(no_gt && (is (">") || is (">>") || is (">=")))) {
				Token *op = advance ();
				n = binary (ND_BINARY, op, n, binlevel (lv + 1));
				hit = 1;
				break;
			}
		if (!hit)
			return n;
	}
}

static Node *logor (void)
{
	return binlevel (0);
}

static Node *postfix (Node *n);
static Node *unary (void);

// C++: in (X (a, b)), X (a, b) is a functional cast, not a cast to X; a
// cast to a function pointer type through a typedef, (X (*) (int)), is one
static int functional_in_parens (Token *t)
{
	Token *n = t->next;
	Token *p;
	if (!opt_cplusplus || !is_type_ident (n) || is_type_word (n) || !equal (n->next, "("))
		return 0;
	p = n->next->next;
	return !((equal (p, "*") || equal (p, "&")) && equal (p->next, ")"));
}

static Node *cast_expr (void)
{
	if (is ("(") && is_typename_start (T->next) && !functional_in_parens (T)) {
		Token *t = advance ();
		Decl *ty = type_name ();
		expect (")");
		if (is ("{")) {
			Node *n = new_node (ND_COMPLIT, t);
			n->decl = ty;
			n->initz = initializer ();
			return postfix (n);
		}
		{
			Node *n = new_node (ND_CAST, t);
			n->decl = ty;
			n->lhs = cast_expr ();
			return n;
		}
	}
	return unary ();
}

static Node *primary (void);

static Node *unary (void)
{
	Token *t = T;
	if (is ("++") || is ("--") || is ("&") || is ("*") || is ("+") || is ("-") || is ("~") || is ("!")) {
		Node *n = new_node (ND_PREFIX, t);
		n->op = advance ();
		n->lhs = (equal (n->op, "++") || equal (n->op, "--")) ? unary () : cast_expr ();
		return n;
	}
	if (opt_cplusplus && (is ("new") || (is ("::") && equal (T->next, "new")))) {
		// new T, new T(args), new T[n] (lowered in M5)
		Node *n = new_node (ND_NEW, t);
		Decl *d = xalloc (sizeof *d);
		accept ("::");
		advance ();
		if (is ("(") && !is_typename_start (T->next)) {
			// new (args) T: placement, or a class's operator new's arguments (X1)
			Node ph = {0}, *pc = &ph;
			int save = no_gt;
			advance ();
			no_gt = 0;
			while (!is (")")) {
				pc = pc->next = assign ();
				if (!accept (","))
					break;
			}
			no_gt = save;
			expect (")");
			n->place = ph.next;
			if (!ph.next)
				error_at (T, "new () with no arguments");
		}
		if (is ("("))
			error_at (T, "new (T) is not supported");
		d->tok = T;
		d->spec = parse_spec (0);
		d->first_of_spec = 1;
		d->type = &base_type;
		while (is ("*")) {
			Type *p = new_type (TY_PTR, d->type);
			advance ();
			ptr_quals (p);
			d->type = p;
		}
		n->decl = d;
		if (accept ("[")) {
			n->is_array = 1;
			n->rhs = expr ();
			expect ("]");
		} else if (accept ("(")) {
			Node ah = {0}, *ac = &ah;
			n->functional = 1;
			while (!is (")")) {
				ac = ac->next = assign ();
				if (!accept (","))
					break;
			}
			expect (")");
			n->args = ah.next;
		}
		return n;
	}
	if (opt_cplusplus && (is ("delete") || (is ("::") && equal (T->next, "delete")))) {
		Node *n = new_node (ND_DELETE, t);
		accept ("::");
		advance ();
		if (accept ("[")) {
			expect ("]");
			n->is_array = 1;
		}
		n->lhs = cast_expr ();
		return n;
	}
	if (opt_cplusplus && (((is_type_word (T) || is_type_ident (T)) && equal (T->next, "(")) ||
	                      (is_template_class (T) && equal (T->next, "<")))) {
		// T(args): a functional cast (a class's temporary, for M4); X<a>(args)
		Node *n = new_node (ND_CAST, t), ah = {0}, *ac = &ah;
		Decl *d = xalloc (sizeof *d);
		d->tok = T;
		if (is_template_class (T) && equal (T->next, "<"))
			d->spec = parse_spec (0);
		else {
			d->spec = xalloc (sizeof (Spec));
			d->spec->tok = T;
			add_word (d->spec, advance ());
			d->spec->is_typedef_name = !is_type_word (d->spec->words[0]);
		}
		d->first_of_spec = 1;
		d->type = &base_type;
		n->decl = d;
		n->functional = 1;
		expect ("(");
		while (!is (")")) {
			ac = ac->next = assign ();
			if (!accept (","))
				break;
		}
		expect (")");
		n->args = ah.next;
		n->lhs = n->args;
		return postfix (n);
	}
	if ((is ("__builtin_va_arg") || is ("__builtin_offsetof")) && equal (T->next, "(")) {
		// gcc's, as its stdarg.h and stddef.h use them: a type for an argument
		Node *n = new_node (is ("__builtin_va_arg") ? ND_VA_ARG : ND_OFFSETOF, t);
		advance ();
		expect ("(");
		if (n->kind == ND_VA_ARG) {
			n->lhs = assign ();
			expect (",");
			n->decl = type_name ();
		} else {
			n->decl = type_name ();
			expect (",");
			if (T->kind != TK_IDENT)
				error_at (T, "__builtin_offsetof of other than a member's name is not supported");
			n->name = advance ();
			{
				// and .m, [i] after it (glibc's offsetof (STATUS_VAR,
				// com_stat[(uint) SQLCOM_ALTER_DB]), X1)
				Desig dh = {0}, *dc = &dh;
				for (;;) {
					Desig *d;
					if (is (".") && T->next->kind == TK_IDENT) {
						d = xalloc (sizeof *d);
						advance ();
						d->field = advance ();
					} else if (is ("[")) {
						d = xalloc (sizeof *d);
						advance ();
						d->index = expr ();
						expect ("]");
					} else
						break;
					dc = dc->next = d;
				}
				n->desig = dh.next;
			}
		}
		expect (")");
		return n;
	}
	if (is ("__extension__")) {
		advance ();
		return cast_expr ();
	}
	if (is ("__alignof__") || is ("__alignof") || is ("_Alignof")) {
		// gcc's (MY_ALIGNOF with glibc's headers, X1): a constant
		Node *n = new_node (ND_ALIGNOF, t);
		advance ();
		if (is ("(") && is_typename_start (T->next)) {
			advance ();
			n->decl = type_name ();
			expect (")");
		} else
			n->lhs = unary ();
		return n;
	}
	if (is ("sizeof")) {
		advance ();
		if (is ("(") && is_typename_start (T->next)) {
			Node *n;
			advance ();
			n = new_node (ND_SIZEOF_TYPE, t);
			n->decl = type_name ();
			expect (")");
			return n;
		}
		{
			// sizeof (x) and sizeof x mean the same, but c4lc folds only
			// the first when x is a call with arguments (sizeof f (a) is a
			// run-time size to it), so the parentheses are kept.
			Node *n = new_node (ND_SIZEOF_EXPR, t);
			Token *start = T;
			n->lhs = unary ();
			n->paren = equal (start, "(") && skip_parens (start) == T;
			return n;
		}
	}
	return postfix (primary ());
}

static Node *postfix (Node *n)
{
	for (;;) {
		Token *t = T;
		if (is ("[")) {
			Node *x = new_node (ND_INDEX, n->tok);
			advance ();
			x->lhs = n;
			x->rhs = expr ();
			expect ("]");
			n = x;
			continue;
		}
		if (is ("(")) {
			Node *c = new_node (ND_CALL, n->tok), head = {0}, *cur = &head;
			int save = no_gt;
			advance ();
			no_gt = 0;
			c->lhs = n;
			while (!is (")")) {
				cur = cur->next = assign ();
				if (!accept (","))
					break;
			}
			no_gt = save;
			expect (")");
			c->args = head.next;
			n = c;
			continue;
		}
		if (is (".") || is ("->")) {
			Node *m = new_node (ND_MEMBER, n->tok);
			m->op = advance ();
			m->lhs = n;
			if (opt_cplusplus && is ("operator"))
				m->name = operator_name ();	// obj.operator= (x) (X1)
			else if (opt_cplusplus && is ("~")) {
				// p->~X (): an explicit destructor call (X1)
				Token *tl = advance ();
				if (T->kind != TK_IDENT)
					error_at (T, "expected a class name after '~'");
				m->name = make_ident (tl, xformat ("~%.*s", T->len, T->loc));
				advance ();
			} else {
				if (opt_cplusplus && T->kind == TK_IDENT && equal (T->next, "::")) {
					// obj.Base::f (): the base's, qualified (X1: Base kept in qual)
					m->qual = advance ();
					advance ();
				}
				if (m->qual && is ("operator"))
					m->name = operator_name ();
				else if (m->qual && is ("~")) {
					Token *tl = advance ();
					if (T->kind != TK_IDENT)
						error_at (T, "expected a class name after '~'");
					m->name = make_ident (tl, xformat ("~%.*s", T->len, T->loc));
					advance ();
				} else {
					if (T->kind != TK_IDENT)
						error_at (T, "expected a member name");
					m->name = advance ();
				}
			}
			n = m;
			continue;
		}
		if (is ("++") || is ("--")) {
			Node *p = new_node (ND_POSTFIX, n->tok);
			p->op = advance ();
			p->lhs = n;
			n = p;
			continue;
		}
		(void)t;
		return n;
	}
}

static Node *primary (void)
{
	Token *t = T;
	if (is ("(") && equal (T->next, "{")) {
		// ({ ... }): gcc's statement expression (glibc's headers, X1)
		Node *n = new_node (ND_STMTEXPR, t);
		int save = no_gt;
		advance ();
		no_gt = 0;
		n->body = compound_stmt ();
		no_gt = save;
		expect (")");
		return n;
	}
	if (is ("(")) {
		Node *n;
		int save = no_gt;
		advance ();
		no_gt = 0;
		n = expr ();
		no_gt = save;
		expect (")");
		return n;
	}
	if (T->kind == TK_NUM) {
		advance ();
		return new_node (ND_NUM, t);
	}
	if (T->kind == TK_CHAR) {
		advance ();
		return new_node (ND_CHAR, t);
	}
	if (T->kind == TK_STR) {
		Node *n = new_node (ND_STR, t);
		while (T->kind == TK_STR) {
			advance ();
			n->ntoks++;
		}
		return n;
	}
	if (opt_cplusplus) {
		if (is ("true") || is ("false")) {
			advance ();
			return new_node (ND_NUM, make_ident (t, equal (t, "true") ? "1" : "0"));
		}
		if (is ("::") && T->next->kind == TK_IDENT) {
			// ::name, at file scope (sema looks it up from there)
			Node *n;
			advance ();
			n = new_node (ND_IDENT, advance ());
			n->qual = t;
			return n;
		}
		if (T->kind == TK_IDENT && equal (T->next, "::")) {
			// X::name
			Node *n;
			Token *q = advance ();
			advance ();
			// X::Y::name: Y's (nested classes are at file scope)
			while (T->kind == TK_IDENT && equal (T->next, "::")) {
				q = advance ();
				advance ();
			}
			if (is ("operator")) {
				// X::operator= (rhs): a base's operator, called by name (X1)
				n = new_node (ND_IDENT, operator_name ());
				n->qual = q;
				return n;
			}
			if (is ("~")) {
				// X::~X (): its destructor, called by name (X1)
				Token *tl = advance ();
				if (T->kind != TK_IDENT)
					error_at (T, "expected a class name after '~'");
				n = new_node (ND_IDENT, make_ident (tl, xformat ("~%.*s", T->len, T->loc)));
				advance ();
				n->qual = q;
				return n;
			}
			if (T->kind != TK_IDENT)
				error_at (T, "expected a name after '::'");
			n = new_node (ND_IDENT, advance ());
			n->qual = q;
			return n;
		}
		if (is ("static_cast") || is ("reinterpret_cast") || is ("const_cast")) {
			// X_cast<T>(e) (X1)
			Node *n = new_node (ND_CAST, t);
			int save = no_gt;
			n->cast_kind = advance ();
			expect ("<");
			n->decl = type_name ();
			close_angle ();
			expect ("(");
			no_gt = 0;
			n->lhs = expr ();
			no_gt = save;
			expect (")");
			return n;
		}
		if (is ("dynamic_cast") || is ("typeid") || is ("throw") || is ("operator"))
			error_at (T, "'%.*s' is not supported", T->len, T->loc);
		if (T->kind == TK_IDENT && is_template_func (T) && equal (T->next, "<")) {
			// f<args>, a function template's explicit arguments (X1)
			Node *n = new_node (ND_IDENT, advance ());
			n->targs = template_args ();
			return n;
		}
	}
	if (T->kind == TK_IDENT && !is_keyword (T)) {
		advance ();
		return new_node (ND_IDENT, t);
	}
	error_at (T, "expected an expression");
	return 0;
}

// ---- the unit ----

Node *parse (Token *t)
{
	Node head = {0}, *cur = &head;
	T = t;
	push_scope ();
	while (T->kind != TK_EOF) {
		if (T->kind == TK_PRAGMA) {
			cur = cur->next = new_node (ND_PRAGMA, advance ());
			continue;
		}
		if (accept (";"))
			continue;
		if (opt_cplusplus && is ("extern") && T->next->kind == TK_STR) {
			// extern "C" { ... } or extern "C" declaration; "C++" too
			int c;
			advance ();
			c = !(T->len == 5 && !memcmp (T->loc, "\"C++\"", 5));
			advance ();
			link_push (c);
			if (accept ("{"))
				continue;
			cur = cur->next = declaration (1);
			link_sp--;
			// [dcl.link]: a declaration directly in it is extern, so
			// `extern "C" volatile byte keystatus[256];` declares and does
			// not define (key.h, in every unit that includes it)
			if (cur->kind == ND_DECL && cur->decl && cur->decl->spec &&
			    !(cur->decl->spec->storage & (ST_STATIC | ST_TYPEDEF | ST_EXTERN)))
				cur->decl->spec->storage |= ST_EXTERN;
			continue;
		}
		if (opt_cplusplus && ns_sp && is ("}") && ns_stack[ns_sp - 1] == link_sp) {
			// the end of an unnamed namespace
			advance ();
			ns_sp--;
			continue;
		}
		if (opt_cplusplus && link_sp && is ("}")) {
			advance ();
			link_sp--;
			continue;
		}
		if (opt_cplusplus && is ("namespace") && equal (T->next, "{")) {
			// namespace { ... }: its names are the unit's own (X1)
			advance ();
			advance ();
			if (ns_sp == 64)
				error_at (T, "namespaces nested too deep");
			ns_stack[ns_sp++] = link_sp;
			continue;
		}
		if (opt_cplusplus && (is ("namespace") || is ("using")))
			error_at (T, "'%.*s' is not supported (only an unnamed namespace is)", T->len, T->loc);
		if (opt_cplusplus && is ("template")) {
			Node *n = new_node (ND_TEMPLATE, T);
			n->tmpl = template_decl ();
			n->anon_ns = ns_sp > 0;
			cur = cur->next = n;
			continue;
		}
		cur = cur->next = declaration (1);
		cur->anon_ns = ns_sp > 0;
		if (friends) {
			// the class's friend functions, after it (X2b)
			cur->next = friends;
			while (cur->next)
				cur = cur->next;
			friends = 0;
			friends_end = &friends;
		}
	}
	return head.next;
}

// ---- C++: templates parsed again, for sema's instantiations (X2) ----

static Scope *root_scope (void)
{
	Scope *s = scope;
	while (s->up)
		s = s->up;
	return s;
}

// NAME, a type's name at file scope (an instantiation's parameter: a typedef
// sema writes in the C)
void parse_declare_type (Token *name)
{
	Scope *saved = scope;
	scope = root_scope ();
	declare (name, 1);
	scope = saved;
}

// one declaration from TOKS (ending in TK_EOF), at file scope; with NTYPES
// names in TYPES known as types (a function template's pattern, parsed with
// its parameters as they are)
Node *parse_decl_from (Token *toks, Token **types, int ntypes)
{
	Token *saveT = T, *save_ctor = ctor_name_at;
	Scope *saved = scope;
	int save_link = link_sp, save_gt = no_gt, save_args = ctor_args_ok, i;
	Node *n;
	scope = root_scope ();
	if (ntypes) {
		push_scope ();
		for (i = 0; i < ntypes; i++)
			declare (types[i], 1);
	}
	link_sp = 0;
	no_gt = 0;
	ctor_name_at = 0;
	ctor_args_ok = 0;
	T = toks;
	no_friends++;
	if (is ("template")) {
		n = new_node (ND_TEMPLATE, T);
		n->tmpl = template_decl ();
	} else
		n = declaration (1);
	no_friends--;
	if (T->kind != TK_EOF)
		error_at (T, "a template's declaration, parsed again, goes on past its end");
	T = saveT;
	scope = saved;
	link_sp = save_link;
	no_gt = save_gt;
	ctor_name_at = save_ctor;
	ctor_args_ok = save_args;
	return n;
}

// <args> at LT, in the unit's tokens; *AFTER the token after the '>'
TArg *parse_targs_at (Token *lt, Token **after)
{
	Token *saveT = T;
	int save_gt = no_gt;
	TArg *a;
	T = lt;
	no_gt = 0;
	a = template_args ();
	*after = T;
	T = saveT;
	no_gt = save_gt;
	return a;
}

// a template argument from TOKS (a default's, ending in TK_EOF): a type, or
// a constant expression
TArg *parse_targ_from (Token *toks, int is_type)
{
	Token *saveT = T;
	Scope *saved = scope;
	int save_gt = no_gt;
	TArg *a = xalloc (sizeof *a);
	T = toks;
	scope = root_scope ();
	no_gt = 0;
	if (is_type)
		a->type = type_name ();
	else
		a->expr = conditional ();
	if (T->kind != TK_EOF)
		error_at (T, "a template parameter's default goes on past its end");
	T = saveT;
	scope = saved;
	no_gt = save_gt;
	return a;
}
