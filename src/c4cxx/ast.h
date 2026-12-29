// ast.h -- c4cxx's syntax tree (M1b: C as c4lc takes it)
//
// A declaration keeps its specifiers (Spec, shared by its declarators) and
// each declarator as a chain of derived types (pointer, array, function)
// ending at the specifiers (TY_BASE), so that it prints as it was written:
// a struct's body where it was defined, a typedef name as the name.
#ifndef C4CXX_AST_H
#define C4CXX_AST_H
#include "c4cxx.h"

typedef struct Spec Spec;
typedef struct Type Type;
typedef struct Decl Decl;
typedef struct Node Node;
typedef struct Init Init;
typedef struct InitItem InitItem;
typedef struct Desig Desig;
typedef struct Attr Attr;
typedef struct Enumer Enumer;
struct Ty;

// a GNU __attribute__((...)) (or __declspec, asm label), kept as its tokens
struct Attr { Attr *next; Token *start; Token *end; };

// C++ templates (X1): a template's declaration is kept as its tokens, to be
// parsed again for each instantiation with its parameters bound
typedef struct TParam TParam;
typedef struct TArg TArg;
typedef struct Template Template;
struct TParam {
	TParam *next;
	int is_type;		// class T / typename T; else a value (size_t N)
	Token *name;		// 0 if unnamed
	Decl *decl;		// a value's type (its Spec and declarator)
	Token *def;		// a default argument's first token, or 0
	Token *def_end;		// and the token after it
};
// an argument in X<...>: a type, or a constant expression
struct TArg { TArg *next; Decl *type; Node *expr; };
enum { TM_CLASS, TM_FUNC, TM_MEMBER, TM_SPEC, TM_INST };
struct Template {
	int kind;		// TM_: a class or function template; a member of a
				// class template (or a member template) defined outside
				// its class; an explicit specialization; an explicit
				// instantiation
	TParam *params;		// template <...>'s
	Token *start, *end;	// the declaration after template <...>, END not in it
	Token *name;		// the class's or function's name
	Token *qual;		// X in X<T>::f or X::f, or 0
	Token *tok;		// `template`
	char *key;		// X2, sema: an explicit specialization's arguments, mangled
};

enum { ST_TYPEDEF = 1, ST_EXTERN = 2, ST_STATIC = 4, ST_AUTO = 8, ST_REGISTER = 16, ST_INLINE = 32,
	// C++
	ST_VIRTUAL = 64, ST_EXPLICIT = 128, ST_MUTABLE = 256,
	// X6 (-flinkonce): a definition every unit that uses it makes, the
	// same in each: __attribute__((weak)), one kept by c4rlink (and ld)
	ST_WEAK = 512 };
enum { Q_CONST = 1, Q_VOLATILE = 2, Q_RESTRICT = 4 };
enum { SP_WORDS, SP_STRUCT, SP_UNION, SP_ENUM,
	SP_TYPEOF	// X2: gcc's __typeof (typeof_expr or typeof_type), glibc's headers
};

struct Enumer { Enumer *next; Token *name; Node *value; long long val; };

struct Spec {
	int storage;		// ST_ bits
	int qual;		// Q_ bits
	int kind;		// SP_
	Token **words;		// SP_WORDS: void, int, unsigned..., or a typedef name
	int nwords;
	int is_typedef_name;	// words[0] is a typedef name
	Token *tag;		// struct/union/enum
	int has_body;
	Decl *members;		// struct/union members (with their own Specs)
	Enumer *enumers;
	Attr *attrs;		// attributes among the specifiers
	Attr *tag_attrs;	// struct __attribute__((packed)) tag
	Token *tok;
	struct Ty *rty;		// sema: the type the specifiers name
	// C++
	int is_class;		// written `class`
	int hoisted;		// X2b: a local class, printed at file scope instead
	Token *nested_in;	// X3: X in X::Inner, a nested type's class
	int expand;		// X3: names a typedef of an array of unknown size,
				// which c4lc refuses: its declarations' types written out
	Token *bases;		// after ':' in a class head (M5), to the '{'
	int extern_c;		// inside extern "C"
	const char *kw;		// sema: a class or enum named by its tag alone, printed
				// with this keyword ("struct") before it
	TArg *targs;		// X1: words[0] is a class template, X<targs>
	int has_targs;
	Node *typeof_expr;	// SP_TYPEOF: __typeof (e)
	Decl *typeof_type;	// or __typeof (T)
};

enum { TY_BASE, TY_PTR, TY_ARRAY, TY_FUNC, TY_REF,
	TY_MEMPTR	// C++: X::*, a pointer to a member of class cls (X1: parsed)
};

struct Type {
	int kind;
	Type *base;		// what it points to, holds or returns
	int qual;		// TY_PTR: qualifiers after the '*'
	Attr *attrs;		// TY_PTR: attributes after the '*'
	Node *len;		// TY_ARRAY: the size, or 0
	Decl *params;		// TY_FUNC: (each with its own Spec)
	int variadic;		// TY_FUNC: ...
	int oldstyle;		// TY_FUNC: () or an identifier list
	int paren;		// written inside its own parentheses
	int const_method;	// TY_FUNC: `) const` (C++)
	Token *cls;		// TY_MEMPTR: X in X::*
};

// a constructor's init list entry: name(args)
typedef struct MemInit MemInit;
struct MemInit { MemInit *next; Token *name; Node *args; };

struct Decl {
	Decl *next;
	Spec *spec;
	Type *type;		// 0 or a chain ending at TY_BASE
	Token *name;		// 0 if abstract (or a member with a width only)
	Node *width;		// bit-field width
	Init *init;
	Attr *attrs;		// after the declarator
	Node *body;		// a function definition
	Decl *kr;		// K&R parameter declarations
	Token *tok;
	int is_pragma;		// a #pragma inside a struct body (tok)
	int first_of_spec;	// the first declarator of its Spec (prints the Spec)
	struct Ty *rty;		// sema: its type
	// C++
	Token *qual;		// X in X::name
	int is_ctor, is_dtor;	// X(...), ~X()
	int pure;		// = 0
	int has_args;		// X x(args): a constructor's arguments
	Node *args;
	MemInit *inits;		// X::X(...) : a(1), b(2)
	Node *ctor;		// sema: the constructor call to print after it
	int cname_done;		// sema: its name is already its name in C (a lowered member)
	int no_body;		// sema: a method's inline body moved out of the class
	Template *tmpl;		// X1: a member template, or a template's declaration
	int is_using;		// X1: `using X::name;` in a class (name, qual)
	int omit;		// X2: not written (a C function declared again otherwise)
	struct Ty *real_ty;	// X2: its type, when its syntax was made C's (a
				// pointer to a member's, written as int)
};

struct Desig { Desig *next; Token *field; Node *index; };
struct InitItem { InitItem *next; Desig *desig; Init *init; };
struct Init { Node *expr; InitItem *items; int is_list; Token *tok; };

enum {
	// expressions
	ND_NUM, ND_CHAR, ND_STR, ND_IDENT,
	ND_BINARY, ND_ASSIGN, ND_PREFIX, ND_POSTFIX, ND_COND, ND_COMMA,
	ND_CALL, ND_INDEX, ND_MEMBER,		// MEMBER: op is "." or "->"
	ND_CAST, ND_SIZEOF_TYPE, ND_SIZEOF_EXPR, ND_COMPLIT,
	// statements
	ND_BLOCK, ND_EXPR_STMT, ND_DECL, ND_IF, ND_WHILE, ND_DO, ND_FOR,
	ND_SWITCH, ND_CASE, ND_DEFAULT, ND_BREAK, ND_CONTINUE, ND_RETURN,
	ND_GOTO, ND_LABEL, ND_NULL, ND_PRAGMA,
	// top level
	ND_FUNCDEF,
	// C++ (parsed; new and delete are lowered in M5)
	ND_NEW, ND_DELETE,
	// lowering: &(type){ expr }, a const reference to an rvalue
	ND_TMPREF,
	// lowering: a function written as text (tok) with a body
	ND_RAWFUNC,
	// lowering (M5): (ty) lhs, a cast to a type sema has; and a top-level
	// declaration written as text (tok)
	ND_TCAST, ND_RAW,
	// gcc's builtins that take a type (M6, glibc's and gcc's headers):
	// __builtin_va_arg (lhs, decl), __builtin_offsetof (decl, name)
	ND_VA_ARG, ND_OFFSETOF,
	// X1: template <...> declaration at file scope (tmpl)
	ND_TEMPLATE,
	// X1, for glibc's and gcc's headers (the gcc oracle): ({ ... }) (body),
	// an asm statement kept as its text (tok), __alignof__ (decl or lhs)
	ND_STMTEXPR, ND_ASM, ND_ALIGNOF,
	// X2: a call through a pointer to a member function, (p->*pm) (args):
	// lhs the object's pointer, rhs the pointer to member (both simple),
	// args, tok's text the function pointer's type in C
	ND_PMFCALL
};

struct Node {
	int kind;
	Token *tok;		// where it starts (and the literal / name / op)
	Token *op;		// the operator
	int ntoks;		// ND_STR: how many adjacent string tokens
	int paren;		// ND_SIZEOF_EXPR: its operand written in parentheses
	Node *lhs, *rhs, *cond, *then, *els, *inc, *body;
	Node *init_expr;	// ND_FOR: an expression init
	Decl *decl;		// ND_DECL / ND_FOR's declaration / ND_FUNCDEF / type names
	Node *args;		// ND_CALL
	Node *next;		// in a list (arguments, statements)
	Init *initz;		// ND_COMPLIT
	Token *name;		// ND_MEMBER, ND_GOTO, ND_LABEL
	// sema
	struct Ty *ty;		// the expression's type, before arrays decay
	int lvalue;
	int bitfield;		// a bit-field member: its width plus one
	int is_const;		// an integer constant expression, of value val
	long long val;
	int implicit;		// ND_CALL: of a function declared by the call
	int cvar;		// is_const through a const variable (C++'s rule, not C's)
	int unsure;		// typed by a fallback (a c4lc-ism gcc would refuse)
	int *regflag;		// ND_IDENT: a function's variable gcc keeps in a
				// register while *regflag (emit's -fargs-rtl)
	// C++
	Token *qual;		// ND_IDENT: X in X::name
	int functional;		// ND_CAST: T(args)
	char *pmf_init;		// X2b: a member function pointer's value as an initializer, { (void *) f, 0 }
	int pmf_cmp;		// X3: ND_BINARY == or != of member function pointers (2: against 0)
	int is_array;		// ND_NEW: new T[n]; ND_DELETE: delete[]
	Node *pre, *post;	// lowering: top-level nodes printed before and after
	Node *cleanup;		// lowering: destructor calls before a return, break,
				// continue or the end of a block
	// X1
	Token *cast_kind;	// ND_CAST: static_cast, const_cast, reinterpret_cast
	Node *place;		// ND_NEW: new (place) T, the arguments
	TArg *targs;		// ND_IDENT: f<targs>
	Template *tmpl;		// ND_TEMPLATE
	int anon_ns;		// a top-level declaration in an unnamed namespace
	Desig *desig;		// ND_OFFSETOF: .m and [i] after the first member
};

// parse.c
Node *parse (Token *t);		// the unit: ND_DECL, ND_FUNCDEF, ND_PRAGMA in a list
// X2: templates parsed again for their instantiations
void parse_declare_type (Token *name);
Node *parse_decl_from (Token *toks, Token **types, int ntypes);
TArg *parse_targs_at (Token *lt, Token **after);
TArg *parse_targ_from (Token *toks, int is_type);
Token *make_ident (Token *like, const char *name);	// a made identifier where LIKE is
extern char *opt_unit;		// the unit's file name (its initializer's name)
// sema.c
void sema (Node *unit);
// emit.c
extern int emit_check;		// -check-types: add assertions of the types for gcc
void emit_unit (FILE *out, Node *unit);

#endif
