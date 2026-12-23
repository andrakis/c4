// c4sp: builtins
//
// A T_PROC or T_PROCENV cell holds an integer id dispatched through
// builtin_call() below. The distinction between the two types matters:
// seval.lisp switches on (typeof p) being 'proc or 'proc_env and invokes
// them through cell:proc / cell:proc_env, so each builtin must carry the
// same type it has in alisp's stdlib.
//
// The dispatch is one if-chain, which keeps c4sp runnable under unmodified
// c4 (no JSRI). Slow but portable; see design 7 for the c4m alternative.

enum {
	B_PRINT, B_ADD, B_SUB, B_MUL, B_DIV, B_EQ, B_NE,
	B_LT, B_LE, B_GT, B_GE, B_NOT,
	B_LENGTH, B_LIST, B_INDEX, B_HEAD, B_TAIL, B_EMPTY, B_TYPEOF, B_ERROR,
	B_CELL_LAMBDA, B_CELL_MACRO, B_CELL_FASTMACRO,
	B_CELL_LAMBDA_ARGS, B_CELL_LAMBDA_BODY, B_CELL_LAMBDA_ENV,
	B_CELL_PROC, B_CELL_PROC_ENV,
	B_ENV_CAPTURE, B_ENV_RECAPTURE, B_ENV_CURRENT, B_ENV_DEFINED,
	B_ENV_DEFINE, B_ENV_SET, B_ENV_NEW, B_ENV_GET, B_ENV_GETOR,
	B_GC, B_GC_STATS,
	B_STR_SPLIT, B_STR_JOIN, B_STR_SUBSTR, B_STR_REPEAT,
	B_FILE_EXISTS, B_FILE_PATH, B_FILE_READ, B_DEBUG_PARSE,
	// Byte-level plumbing for the .c4r reader/writer (M5). Strings are
	// byte buffers here; word access is host byte order, matching what
	// asm-c4r wrote and what x86 tolerates unaligned.
	B_STR_BYTE, B_STR_SETBYTE, B_STR_WORD, B_STR_SETWORD, B_STR_ALLOC,
	B_FILE_WRITE, B_SYS_WORDSIZE,
	B_BITAND, B_BITOR, B_BITXOR, B_BITSHL, B_BITSHR,
	B_CALLCC,
	B_TABLE_NEW, B_TABLE_GET, B_TABLE_SET, B_TABLE_DEL, B_STR_CRC32,
#if C4SP_SYSIO
	// io:, net: and json: (sysio.h): the native build and /bin/c4sp
	B_IO_READLINE, B_IO_READ, B_IO_WRITE, B_IO_GETENV, B_IO_EXIT,
	B_NET_CONNECT, B_NET_SEND, B_NET_RECVLINE, B_NET_RECV, B_NET_CLOSE, B_JSON_QUOTE,
	B_NET_LISTEN, B_NET_ACCEPT, B_IO_SLEEP,
#endif
	B__COUNT
};

// env_get/env_set with the variable's name in the error message. Defined
// here rather than cells.h because atom_name lives above this file in the
// include chain.
int *env_get_named (int *env, int id) {
	int *pair;
	if ((pair = env_find_pair(env, id))) return (int *)pair[CELL_B];
	c4sp_error_name("undefined variable", atom_name(id));
	return 0;
}

int *env_set_named (int *env, int id, int *value) {
	int *pair;
	if ((pair = env_find_pair(env, id))) {
		pair[CELL_B] = (int)value;
		return value;
	}
	c4sp_error_name("set! of undefined variable", atom_name(id));
	return 0;
}

// Singletons, created by stdlib_init
int *cell_true, *cell_false;

int *bool_cell (int b) { return b ? cell_true : cell_false; }

// Lisp-style falsiness: false, nil/() and integer 0 are the falsy
// values. A deliberate divergence from alisp, where only the atom false
// is false. Floats are always truthy (0.0 included), as in Common Lisp.
enum { DOS_SLURP_MAX = 1048576 };   // biggest source c4sp will read from DOS

int cell_is_false (int *x) {
	int t;
	t = cell_type(x);
	if (t == T_NIL) return 1;
	if (t == T_INT) return !x[CELL_A];
	if (t == T_ATOM) return x[CELL_A] == A_FALSE || x[CELL_A] == A_NIL;
	return 0;
}

// Resolve a symbol argument (atom or string) to an atom id.
int arg_atom_id (int *x) {
	int t;
	t = cell_type(x);
	if (t == T_ATOM) return x[CELL_A];
	if (t == T_STRING) return atom_intern((char *)x[CELL_A], x[CELL_B]);
	c4sp_error("expected a symbol");
	return 0;
}

// The typeof atom for a cell. nil reports 'atom, mirroring alisp where Nil
// is an atom; the empty list is indistinguishable from it here.
int *cell_typeof (int *x) {
	int t;
	char *n;
	t = cell_type(x);
	if (t == T_NIL) n = "atom";
	else if (t == T_ATOM) n = "atom";
	else if (t == T_INT) n = "number";
	else if (t == T_FLOAT) n = "number";
	else if (t == T_STRING) n = "string";
	else if (t == T_CONS) n = "list";
	else if (t == T_LAMBDA) n = "lambda";
	else if (t == T_MACRO) n = "macro";
	else if (t == T_FASTMACRO) n = "fastmacro";
	else if (t == T_PROC) n = "proc";
	else if (t == T_PROCENV) n = "proc_env";
	else if (t == T_ENV) n = "env";
	else if (t == T_CONT) n = "continuation";
	else n = "none";
	return mk_atom(atom_intern(n, cs_strlen(n)));
}

// Numeric fold for + - * /. Integers stay integers until a float joins,
// then everything promotes to binary32 -- alisp's single JS number type
// means 1 + 0.5 is 1.5, and this reproduces that. Integer division stays
// integer division: (/ 10 4) is 2 here and 2.5 in alisp, a documented
// divergence; write (/ 10.0 4) for the float answer.
int *builtin_numeric (int op, int *args) {
	int *rest, *a, t, isf, v, w;
	a = car(args);
	t = cell_type(a);
	if (t != T_INT && t != T_FLOAT) { c4sp_error("arithmetic on non-number"); return 0; }
	isf = (t == T_FLOAT);
	v = a[CELL_A];
	rest = cdr(args);
	while (rest) {
		a = car(rest);
		t = cell_type(a);
		if (t != T_INT && t != T_FLOAT) { c4sp_error("arithmetic on non-number"); return 0; }
		if (!isf && t == T_FLOAT) { v = f32_from_int(v); isf = 1; }
		if (isf) {
			w = (t == T_FLOAT) ? a[CELL_A] : f32_from_int(a[CELL_A]);
			if (op == B_ADD) v = f32_add(v, w);
			else if (op == B_SUB) v = f32_sub(v, w);
			else if (op == B_MUL) v = f32_mul(v, w);
			else v = f32_div(v, w);
		} else {
			w = a[CELL_A];
			if (op == B_ADD) v = v + w;
			else if (op == B_SUB) v = v - w;
			else if (op == B_MUL) v = v * w;
			else {
				if (!w) { c4sp_error("division by zero"); return 0; }
				v = v / w;
			}
		}
		rest = cdr(rest);
	}
	return isf ? mk_float(v) : mk_int(v);
}

// (+ ...): behaviour follows the first argument -- numeric sum, string
// concatenation (later arguments printed in display form), or list append.
// An empty list is nil, so nil-first also appends.
int *builtin_add (int *args) {
	int *first, *rest, *r, v, t;
	first = car(args);
	rest = cdr(args);
	t = cell_type(first);
	if (t == T_INT || t == T_FLOAT)
		return builtin_numeric(B_ADD, args);
	if (t == T_STRING) {
		pr_reset();
		cell_write(first, 0);
		while (rest) { cell_write(car(rest), 0); rest = cdr(rest); }
		return mk_string_len(pr_buf, pr_len);
	}
	if (t == T_CONS || t == T_NIL) {
		r = first;
		while (rest) {
			v = cell_type(car(rest));
			if (v == T_CONS || v == T_NIL)
				r = list_append(r, car(rest));
			else
				r = list_append(r, cons(car(rest), 0));
			rest = cdr(rest);
		}
		return r;
	}
	c4sp_error("cannot add to this type");
	return 0;
}

// <, <=, >, >=: numeric comparison when a float is involved, otherwise
// the raw value words, as alisp compares .value (atoms compare by id)
int *builtin_cmp (int op, int *args) {
	int *x, *y, a, b, tx, ty;
	x = car(args);
	y = list_index(args, 1);
	tx = cell_type(x);
	ty = cell_type(y);
	if ((tx == T_FLOAT || ty == T_FLOAT) &&
	    (tx == T_INT || tx == T_FLOAT) && (ty == T_INT || ty == T_FLOAT)) {
		a = (tx == T_FLOAT) ? x[CELL_A] : f32_from_int(x[CELL_A]);
		b = (ty == T_FLOAT) ? y[CELL_A] : f32_from_int(y[CELL_A]);
		if (op == B_LT) return bool_cell(f32_lt(a, b));
		if (op == B_LE) return bool_cell(f32_le(a, b));
		if (op == B_GT) return bool_cell(f32_gt(a, b));
		return bool_cell(f32_ge(a, b));
	}
	a = x ? x[CELL_A] : 0;
	b = y ? y[CELL_A] : 0;
	if (op == B_LT) return bool_cell(a < b);
	if (op == B_LE) return bool_cell(a <= b);
	if (op == B_GT) return bool_cell(a > b);
	return bool_cell(a >= b);
}

// string:substr with alisp (JS substr) semantics: (string:substr s start
// [length]); a negative start counts from the end.
int *builtin_substr (int *args) {
	int *s, start, count, len;
	s = car(args);
	if (cell_type(s) != T_STRING) { c4sp_error("string:substr needs a string"); return 0; }
	len = s[CELL_B];
	start = list_index(args, 1) ? list_index(args, 1)[CELL_A] : 0;
	if (start < 0) { start = len + start; if (start < 0) start = 0; }
	if (start > len) start = len;
	count = len - start;
	if (list_length(args) >= 3 && cell_type(list_index(args, 2)) == T_INT) {
		count = list_index(args, 2)[CELL_A];
		if (count < 0) count = 0;
		if (count > len - start) count = len - start;
	}
	return mk_string_len((char *)s[CELL_A] + start, count);
}

// (string:split sep str) -> list of strings
int *builtin_split (int *args) {
	int *sep, *s, *head, *tail, *piece, *n;
	char *sc, *str;
	int seplen, len, i, start;
	sep = car(args);
	s = list_index(args, 1);
	if (cell_type(sep) != T_STRING || cell_type(s) != T_STRING) {
		c4sp_error("string:split needs two strings");
		return 0;
	}
	sc = (char *)sep[CELL_A]; seplen = sep[CELL_B];
	str = (char *)s[CELL_A]; len = s[CELL_B];
	if (!seplen) { // JS "".split: every character separately
		head = tail = 0;
		i = 0;
		while (i < len) {
			n = cons(mk_string_len(str + i, 1), 0);
			if (tail) { tail[CELL_B] = (int)n; tail = n; } else head = tail = n;
			++i;
		}
		return head;
	}
	head = tail = 0;
	start = 0;
	i = 0;
	while (i <= len - seplen) {
		if (!memcmp(str + i, sc, seplen)) {
			piece = cons(mk_string_len(str + start, i - start), 0);
			if (tail) { tail[CELL_B] = (int)piece; tail = piece; } else head = tail = piece;
			i = i + seplen;
			start = i;
		} else ++i;
	}
	piece = cons(mk_string_len(str + start, len - start), 0);
	if (tail) tail[CELL_B] = (int)piece;
	else head = piece;
	return head;
}

// (string:join sep list) -> string
int *builtin_join (int *args) {
	int *sep, *l, first;
	sep = car(args);
	l = list_index(args, 1);
	pr_reset();
	first = 1;
	while (cell_type(l) == T_CONS) {
		if (!first) cell_write(sep, 0);
		first = 0;
		cell_write((int *)l[CELL_A], 0);
		l = (int *)l[CELL_B];
	}
	return mk_string_len(pr_buf, pr_len);
}

// (string:repeat s n) -> string
int *builtin_repeat (int *args) {
	int *s, n;
	s = car(args);
	if (cell_type(list_index(args, 1)) != T_INT) return s;
	n = list_index(args, 1)[CELL_A];
	pr_reset();
	while (n-- > 0) cell_write(s, 0);
	return mk_string_len(pr_buf, pr_len);
}

// file:path search order, mirroring alisp: as given, ./, ./lisp/, and this
// repo's sample directory.
int file_exists (char *path) {
	int fd;
	if ((fd = open(path, C4SP_OPEN_MODE)) < 0) return 0;
	close(fd);
	return 1;
}

char *file_path_buf;

// Released by stdlib_shutdown, below.

// Returns a nul-terminated path (static buffer), or the input name.
char *file_find (char *name, int len) {
	char *pre, *d, *s;
	int i, n;
	if (!file_path_buf) file_path_buf = malloc(1024);
	i = 0;
	while (i < 4) {
		if (i == 0) pre = "";
		else if (i == 1) pre = "./";
		else if (i == 2) pre = "./lisp/";
		else pre = "src/c4sp/lisp/";
		d = file_path_buf;
		s = pre;
		while (*s) *d++ = *s++;
		n = 0;
		while (n < len && d - file_path_buf < 1000) *d++ = name[n++];
		*d = 0;
		if (file_exists(file_path_buf)) return file_path_buf;
		++i;
	}
	// Not found: hand back the name itself
	d = file_path_buf;
	n = 0;
	while (n < len && n < 1000) { d[n] = name[n]; ++n; }
	d[n] = 0;
	return file_path_buf;
}

// C4KE RAM filesystem access. Under C4KE, file:write stores into the
// kernel RAM filesystem and file:read / file:exists / file:path consult
// it before the host -- so a Lisp program can write a .c4r that the
// kernel then executes, entirely in memory (the VM has no write
// syscall). Detection: only probe OP_REQUEST_SYMBOL (fixed number 128)
// when __c4_info reports an installed trap handler (C4I_TRAPH, 0x400) --
// under bare c4m the probe would print trap noise, and no handler means
// nobody can answer anyway. An answer above 128 means a C4KE kernel
// resolved the name (128 is what a missed trap leaves in the
// accumulator). The native build's c4m.h stubs make this all compile
// to 0.
int c4sp_vfs_checked, c4sp_op_vfs_put, c4sp_op_vfs_get;

int c4sp_vfs_ok () {
	if (!c4sp_vfs_checked) {
		c4sp_vfs_checked = 1;
		c4sp_op_vfs_put = c4sp_op_vfs_get = 0;
		if (__c4_info() & 0x400) { // C4I_TRAPH: someone services opcodes
			c4sp_op_vfs_put = __c4_opcode("OP_VFS_PUT", 128);
			c4sp_op_vfs_get = __c4_opcode("OP_VFS_GET", 128);
			if (c4sp_op_vfs_put <= 128) c4sp_op_vfs_put = 0;
			if (c4sp_op_vfs_get <= 128) c4sp_op_vfs_get = 0;
		}
	}
	return c4sp_op_vfs_put != 0;
}

// The RAM filesystem's copy of name, or 0. Kernel-owned buffer.
char *c4sp_vfs_get (char *name, int *plen) {
	if (!c4sp_vfs_ok()) return 0;
	return (char *)__c4_opcode(plen, name, c4sp_op_vfs_get);
}

int c4sp_vfs_put (char *name, char *buf, int len) {
	if (!c4sp_vfs_ok()) return -1;
	return __c4_opcode(len, buf, name, c4sp_op_vfs_put);
}

// (load "file") support: parse the named file and hand the expression
// back for the evaluator to run in the current environment -- a c4sp
// extension (alisp has no include mechanism), used to pull c4r.lisp into
// the optimizer programs. The name is taken unevaluated, string or atom.
int *c4sp_load (int *form) {
	char *path, *buf;
	int len;
	int *x;
	pr_reset();
	cell_write(list_index(form, 1), 0);
	path = file_find(pr_term(), pr_len);
	if (!(buf = rd_file(path, &len))) {
		c4sp_error_name("load: cannot open", path);
		return 0;
	}
	x = rd_read(buf, len);
	free(buf);
	return x;
}

#if C4SP_SYSIO
void stdlib_bind (int *env, char *name, int type, int id);
#include "src/c4sp/include/sysio.h"
#endif

// The builtin dispatcher. args is a cons list of evaluated arguments
// (unevaluated for macros, but macros never reach here); env is the
// caller's environment, used by the PROC_ENV builtins.
// ---- table: ---------------------------------------------------------
// (table:new), (table:get T KEY) -> the value or false, (table:set! T KEY
// VALUE), (table:del! T KEY): a hashed table of string keys. c4lc's macros
// are one (pp:macros): searched name by name in a list they were a third
// of a compile of one of configure's checks (helios
// ~/gate/plans/compiler-speed-investigation.md). A table is 256 buckets,
// association lists of (KEY . VALUE), at the leaves of a tree of conses 8
// deep, so the collector follows it as any list and only these functions
// change it. A key is a string: table:get of anything else is false,
// table:del! of it does nothing, table:set! of it is an error. A value of
// nil reads as none. Nothing walks a table, so its hash never shows.
int *table_tree (int d) {
	int *l, *r;
	if (!d) return 0;
	l = table_tree(d - 1);
	r = table_tree(d - 1);
	return cons(l, r);
}

// the slot of KEY's bucket in T: 8 bits of its hash, 7 to go down by and
// the last to pick A or B
int *table_slot (int *t, int *k) {
	char *s;
	int h, i, n, d;
	s = (char *)k[CELL_A];
	n = k[CELL_B];
	h = 5381;
	i = 0;
	while (i < n) { h = h * 33 + (s[i] & 255); ++i; }
	h = (h ^ (h >> 8) ^ (h >> 16)) & 255;
	d = 7;
	while (d) {
		if ((h >> d) & 1) t = (int *)t[CELL_B];
		else t = (int *)t[CELL_A];
		--d;
	}
	if (h & 1) return t + CELL_B;
	return t + CELL_A;
}

int table_ok (int *t, int *k) { return cell_type(t) == T_CONS && cell_type(k) == T_STRING; }

// whether string cell A holds the same bytes as string cell K
int table_same (int *a, int *k) {
	return a[CELL_B] == k[CELL_B] && !memcmp((char *)a[CELL_A], (char *)k[CELL_A], k[CELL_B]);
}

// KEY's (KEY . VALUE) in T, or 0
int *table_pair (int *t, int *k) {
	int *b, *p;
	b = (int *)*table_slot(t, k);
	while (b) {
		p = (int *)b[CELL_A];
		if (table_same((int *)p[CELL_A], k)) return p;
		b = (int *)b[CELL_B];
	}
	return 0;
}

int *table_get (int *t, int *k) {
	int *p;
	if (!table_ok(t, k)) return 0;
	p = table_pair(t, k);
	if (p) return (int *)p[CELL_B];
	return 0;
}

void table_set (int *t, int *k, int *v) {
	int *p, *s;
	if (!table_ok(t, k)) { c4sp_error("table:set! needs a table and a string"); return; }
	p = table_pair(t, k);
	if (p) { p[CELL_B] = (int)v; return; }
	p = cons(k, v);
	s = table_slot(t, k);
	*s = (int)cons(p, (int *)*s);
}

void table_del (int *t, int *k) {
	int *s, *b, *prev, *p;
	if (!table_ok(t, k)) return;
	s = table_slot(t, k);
	b = (int *)*s;
	prev = 0;
	while (b) {
		p = (int *)b[CELL_A];
		if (table_same((int *)p[CELL_A], k)) {
			if (prev) prev[CELL_B] = b[CELL_B];
			else *s = b[CELL_B];
			return;
		}
		prev = b;
		b = (int *)b[CELL_B];
	}
}

// ---- string:crc32 ----------------------------------------------------
// (string:crc32 S): the IEEE CRC-32 (gzip's, libarc's) of S's bytes, the
// one -g's source map gives each file read (c4lc's lex:crc, which worked
// it out a byte at a time in Lisp: a fifth of a compile under -g). The
// same value as that did: all 32 bits in an int, never negative at a
// 64-bit word, the top one the sign at a 32-bit one. The constants are
// made by multiplying, which -fwrapv defines, not by shifting.
int *str_crctab;
int str_crc32 (int *s) {
	int c, k, n, i, m, poly;
	char *p;
	m = 65535;
	m = m * 65536 + 65535;
	if (!str_crctab) {
		str_crctab = malloc(256 * sizeof(int));
		poly = 60856;
		poly = poly * 65536 + 33568;
		n = 0;
		while (n < 256) {
			c = n;
			k = 8;
			while (k) {
				if (c & 1) c = poly ^ ((c >> 1) & 2147483647);
				else c = (c >> 1) & 2147483647;
				--k;
			}
			str_crctab[n] = c;
			++n;
		}
	}
	p = (char *)s[CELL_A];
	n = s[CELL_B];
	c = m;
	i = 0;
	while (i < n) {
		c = m & (str_crctab[(c ^ (p[i] & 255)) & 255] ^ ((c >> 8) & 16777215));
		++i;
	}
	return m & (m ^ c);
}

int *builtin_call (int id, int *args, int *env) {
	int *a0, *a1, *a2, *x, *e;
	int  n, len;
	char *s;

	a0 = car(args);
	a1 = list_index(args, 1);
	a2 = list_index(args, 2);

	if (id == B_PRINT) {
		pr_reset();
		x = args;
		while (cell_type(x) == T_CONS) {
			if (x != args) pr_ch(' ');
			cell_write((int *)x[CELL_A], 0);
			x = (int *)x[CELL_B];
		}
		printf("%s\n", pr_term());
		return 0;
	}
	if (id == B_ADD) return builtin_add(args);
	if (id == B_SUB || id == B_MUL || id == B_DIV) return builtin_numeric(id, args);
	if (id == B_EQ) return bool_cell(cell_equal(a0, a1));
	if (id == B_NE) return bool_cell(!cell_equal(a0, a1));
	if (id == B_LT || id == B_LE || id == B_GT || id == B_GE)
		return builtin_cmp(id, args);
	if (id == B_NOT) return bool_cell(cell_is_false(a0));
	if (id == B_LENGTH) return mk_int(cell_size(a0));
	if (id == B_LIST) return args;
	if (id == B_INDEX) {
		if (cell_type(a1) != T_INT) return 0;
		return cell_clone(list_index(a0, a1[CELL_A]));
	}
	if (id == B_HEAD) return car(a0);
	if (id == B_TAIL) return cdr(a0);
	if (id == B_EMPTY) {
		n = cell_type(a0);
		if (n == T_NIL) return cell_true;
		if (n == T_STRING) return bool_cell(a0[CELL_B] == 0);
		return cell_false;
	}
	if (id == B_TYPEOF) return cell_typeof(a0);
	if (id == B_ERROR) {
		pr_reset();
		cell_write(a0, 0);
		c4sp_error(cs_strdup_len(pr_buf, pr_len));
		return 0;
	}

	// cell:*
	if (id == B_CELL_LAMBDA || id == B_CELL_MACRO || id == B_CELL_FASTMACRO) {
		e = a2 ? a2 : env;
		if (id == B_CELL_LAMBDA) return mk_closure(T_LAMBDA, a0, a1, e);
		if (id == B_CELL_MACRO) return mk_closure(T_MACRO, a0, a1, e);
		return mk_closure(T_FASTMACRO, a0, a1, mk_env(e));
	}
	if (id == B_CELL_LAMBDA_ARGS) return a0 ? (int *)a0[CELL_A] : 0;
	if (id == B_CELL_LAMBDA_BODY) return a0 ? (int *)a0[CELL_B] : 0;
	if (id == B_CELL_LAMBDA_ENV) return a0 ? (int *)a0[CELL_C] : 0;
	if (id == B_CELL_PROC) {
		if (cell_type(a0) != T_PROC) { c4sp_error("cell:proc needs a proc"); return 0; }
		return builtin_call(a0[CELL_A], a1, env);
	}
	if (id == B_CELL_PROC_ENV) {
		if (cell_type(a0) != T_PROCENV) { c4sp_error("cell:proc_env needs a proc_env"); return 0; }
		return builtin_call(a0[CELL_A], a1, a2 ? a2 : env);
	}

	// env:*
	if (id == B_ENV_CAPTURE) {
		e = mk_env(a2 ? a2 : env);
		env_bind(e, a0, a1);
		return e;
	}
	if (id == B_ENV_RECAPTURE) {
		env_bind(a0, a1, a2);
		return a0;
	}
	if (id == B_ENV_CURRENT) return env;
	if (id == B_ENV_DEFINED) {
		e = a1 ? a1 : env;
		return bool_cell(env_defined(e, arg_atom_id(a0)));
	}
	if (id == B_ENV_DEFINE) {
		e = a2 ? a2 : env;
		env_define(e, arg_atom_id(a0), cell_clone(a1));
		return cell_clone(a1);
	}
	if (id == B_ENV_SET) {
		e = a2 ? a2 : env;
		env_set(e, arg_atom_id(a0), cell_clone(a1));
		return cell_clone(a1);
	}
	if (id == B_ENV_NEW) {
		if (!args) return mk_env(env);
		if (!a0) return mk_env(0);
		return mk_env(a0);
	}
	if (id == B_ENV_GET) {
		e = a1 ? a1 : env;
		return env_get(e, arg_atom_id(a0));
	}
	if (id == B_ENV_GETOR) {
		e = a2 ? a2 : env;
		if (!env_defined(e, arg_atom_id(a0))) return a1;
		return env_get(e, arg_atom_id(a0));
	}

	// gc
	if (id == B_GC) { gc_collect(); return 0; }
	if (id == B_GC_STATS) {
		printf("c4sp gc: %d cells, %d free, %d allocs, %d collections, last freed %d live %d\n",
		       gc_ncells, gc_free_count, gc_total_allocs, gc_collections,
		       gc_last_freed, gc_last_live);
		return 0;
	}

	// string:*
	if (id == B_STR_SPLIT) return builtin_split(args);
	if (id == B_STR_JOIN) return builtin_join(args);
	if (id == B_STR_SUBSTR) return builtin_substr(args);
	if (id == B_STR_REPEAT) return builtin_repeat(args);

	// file:*, debug:parse. Under C4KE the RAM filesystem is consulted
	// first (exact names, no search prefixes), so images written there
	// read straight back.
	if (id == B_FILE_EXISTS) {
		pr_reset(); cell_write(a0, 0);
		if (c4sp_vfs_get(pr_term(), &len)) return cell_true;
		// The preprocessor asks this for every -I directory of every
		// #include, so DOS has to answer it too -- without this, c4lc
		// under C4DOS finds no header it did not already have.
		if (dos_readable() && (n = dos_fopen(pr_term())) >= 0) {
			dos_fclose(n);
			return cell_true;
		}
		return bool_cell(file_exists(file_find(pr_buf, pr_len)) != 0);
	}
	if (id == B_FILE_PATH) {
		pr_reset(); cell_write(a0, 0);
		if (c4sp_vfs_get(pr_term(), &len)) return mk_string(pr_buf);
		// A name DOS can open is already the name to use: the RAM disk
		// is flat and exact, with none of the host's search prefixes.
		if (dos_readable() && (n = dos_fopen(pr_term())) >= 0) {
			dos_fclose(n);
			return mk_string(pr_term());
		}
		s = file_find(pr_buf, pr_len);
		return mk_string(s);
	}
	if (id == B_FILE_READ) {
		pr_reset(); cell_write(a0, 0);
		if ((s = c4sp_vfs_get(pr_term(), &len)))
			return mk_string_len(s, len);
		// Under C4DOS, ask DOS before the host: its opener checks the
		// RAM disk first, so a source another tool just unpacked is
		// findable. A transient's own open() cannot see it.
		if (dos_readable()) {
			if (!(s = malloc(DOS_SLURP_MAX))) { c4sp_error("file:read: out of memory"); return 0; }
			if ((len = dos_slurp(pr_term(), s, DOS_SLURP_MAX - 1)) >= 0) {
				x = mk_string_len(s, len);
				free(s);
				return x;
			}
			free(s);
		}
		s = file_find(pr_buf, pr_len);
		if (!(s = rd_file(s, &len))) { c4sp_error("file:read: cannot open file"); return 0; }
		x = mk_string_len(s, len);
		free(s);
		return x;
	}
	if (id == B_DEBUG_PARSE) {
		if (cell_type(a0) != T_STRING) { c4sp_error("debug:parse needs a string"); return 0; }
		return rd_read((char *)a0[CELL_A], a0[CELL_B]);
	}

	// Byte-level string access (M5)
	if (id == B_STR_BYTE) {   // (string:byte s n) -> 0..255, or -1 out of range
		if (cell_type(a0) != T_STRING || cell_type(a1) != T_INT) { c4sp_error("string:byte needs a string and an index"); return 0; }
		n = a1[CELL_A];
		if (n < 0 || n >= a0[CELL_B]) return mk_int(-1);
		return mk_int(((char *)a0[CELL_A])[n] & 255);
	}
	if (id == B_STR_SETBYTE) { // (string:byte! s n v) -> s, mutated
		if (cell_type(a0) != T_STRING || cell_type(a1) != T_INT || cell_type(a2) != T_INT) { c4sp_error("string:byte! needs a string, index, value"); return 0; }
		n = a1[CELL_A];
		if (n < 0 || n >= a0[CELL_B]) { c4sp_error("string:byte! out of range"); return 0; }
		((char *)a0[CELL_A])[n] = a2[CELL_A];
		return a0;
	}
	if (id == B_STR_WORD) {   // (string:word s n) -> the word at BYTE offset n
		if (cell_type(a0) != T_STRING || cell_type(a1) != T_INT) { c4sp_error("string:word needs a string and an offset"); return 0; }
		n = a1[CELL_A];
		if (n < 0 || n + sizeof(int) > a0[CELL_B]) { c4sp_error("string:word out of range"); return 0; }
		return mk_int(*(int *)((char *)a0[CELL_A] + n));
	}
	if (id == B_STR_SETWORD) { // (string:word! s n v) -> s, mutated
		if (cell_type(a0) != T_STRING || cell_type(a1) != T_INT || cell_type(a2) != T_INT) { c4sp_error("string:word! needs a string, offset, value"); return 0; }
		n = a1[CELL_A];
		if (n < 0 || n + sizeof(int) > a0[CELL_B]) { c4sp_error("string:word! out of range"); return 0; }
		*(int *)((char *)a0[CELL_A] + n) = a2[CELL_A];
		return a0;
	}
	if (id == B_STR_CRC32) {
		if (cell_type(a0) != T_STRING) { c4sp_error("string:crc32 needs a string"); return 0; }
		return mk_int(str_crc32(a0));
	}
	if (id == B_TABLE_NEW) return table_tree(8);
	if (id == B_TABLE_GET) { x = table_get(a0, a1); return x ? x : bool_cell(0); }
	if (id == B_TABLE_SET) { table_set(a0, a1, a2); return a0; }
	if (id == B_TABLE_DEL) { table_del(a0, a1); return a0; }
	if (id == B_STR_ALLOC) {  // (string:alloc n) -> n nul bytes
		if (cell_type(a0) != T_INT || a0[CELL_A] < 0) { c4sp_error("string:alloc needs a size"); return 0; }
		n = a0[CELL_A];
		if (!(s = malloc(n + 1))) { c4sp_error("string:alloc: out of memory"); return 0; }
		memset(s, 0, n + 1);
		return mk_string_own(s, n);
	}
	if (id == B_FILE_WRITE) { // (file:write path s) -> true/false
		if (cell_type(a1) != T_STRING) { c4sp_error("file:write needs a string"); return 0; }
#if NATIVE
		pr_reset(); cell_write(a0, 0);
		n = open(pr_term(), O_WRONLY | O_CREAT | O_TRUNC | O_BINARY, 0600);
		if (n < 0) return cell_false;
		len = write(n, (char *)a1[CELL_A], a1[CELL_B]);
		close(n);
		return bool_cell(len == a1[CELL_B]);
#elif C4SP_C4IX
		// /bin/c4sp: C4IX's own files, through libc4ix
		pr_reset(); cell_write(a0, 0);
		n = uopen(pr_term(), O_WR | O_CREATE | O_TRUNCATE);
		if (n < 0) return cell_false;
		len = write(n, (char *)a1[CELL_A], a1[CELL_B]);
		uclose(n);
		return bool_cell(len == a1[CELL_B]);
#else
		// The C4 VM has no write syscall, but under C4KE the kernel RAM
		// filesystem takes the bytes -- and the kernel can execute an
		// image stored there. Under C4DOS the RAM disk does the same
		// job, through the API table the loader injects, which is what
		// lets a compiler run at the DOS rung at all.
		pr_reset(); cell_write(a0, 0);
		if (dos_can_write())
			return bool_cell(dos_put(pr_term(), (char *)a1[CELL_A], a1[CELL_B]) == a1[CELL_B]);
		if (c4sp_vfs_ok())
			return bool_cell(!c4sp_vfs_put(pr_term(), (char *)a1[CELL_A], a1[CELL_B]));
		c4sp_error("file:write needs C4KE (RAM filesystem) or a native build");
		return 0;
#endif
	}
	if (id == B_SYS_WORDSIZE) return mk_int(sizeof(int));

	// Bitwise (the C4 VM has AND/OR/SHL/SHR opcodes; alisp has no
	// equivalents, these are c4sp extensions for the .c4r tooling)
	if (id == B_BITAND) return mk_int((a0 ? a0[CELL_A] : 0) & (a1 ? a1[CELL_A] : 0));
	if (id == B_BITOR)  return mk_int((a0 ? a0[CELL_A] : 0) | (a1 ? a1[CELL_A] : 0));
	if (id == B_BITXOR) return mk_int((a0 ? a0[CELL_A] : 0) ^ (a1 ? a1[CELL_A] : 0));
	if (id == B_BITSHL) return mk_int((a0 ? a0[CELL_A] : 0) << (a1 ? a1[CELL_A] : 0));
	if (id == B_BITSHR) return mk_int((a0 ? a0[CELL_A] : 0) >> (a1 ? a1[CELL_A] : 0));

	if (id == B_CALLCC) {
		// Continuations are captured by the CEK machine, which intercepts
		// this id at apply time; reaching the plain dispatcher means the
		// recursive evaluator (or cell:proc) tried to call it.
		c4sp_error("call/cc requires the CEK machine (not -R)");
		return 0;
	}
#if C4SP_SYSIO
	if (id >= B_IO_READLINE && id < B__COUNT) return sysio_call(id, args);
#endif

	c4sp_error("unknown builtin");
	return 0;
}

// Bind one builtin into env. type is T_PROC or T_PROCENV, matching alisp.
void stdlib_bind (int *env, char *name, int type, int id) {
	env_define(env, atom_intern(name, cs_strlen(name)), mk_proc(type, id));
}

// Populate the global environment.
// The one buffer the library keeps between calls.
void stdlib_shutdown () {
	if (file_path_buf) free(file_path_buf);
	file_path_buf = 0;
}

void stdlib_init (int *env) {
	cell_true  = gc_root_true  = mk_atom(A_TRUE);
	cell_false = gc_root_false = mk_atom(A_FALSE);
	env_define(env, A_NIL, 0);
	env_define(env, A_TRUE, cell_true);
	env_define(env, A_FALSE, cell_false);
	stdlib_bind(env, "print", T_PROC, B_PRINT);
	stdlib_bind(env, "+", T_PROC, B_ADD);
	stdlib_bind(env, "-", T_PROC, B_SUB);
	stdlib_bind(env, "*", T_PROC, B_MUL);
	stdlib_bind(env, "/", T_PROC, B_DIV);
	stdlib_bind(env, "=", T_PROC, B_EQ);
	stdlib_bind(env, "!=", T_PROC, B_NE);
	stdlib_bind(env, "<", T_PROC, B_LT);
	stdlib_bind(env, "<=", T_PROC, B_LE);
	stdlib_bind(env, ">", T_PROC, B_GT);
	stdlib_bind(env, ">=", T_PROC, B_GE);
	stdlib_bind(env, "not", T_PROC, B_NOT);
	stdlib_bind(env, "length", T_PROC, B_LENGTH);
	stdlib_bind(env, "list", T_PROC, B_LIST);
	stdlib_bind(env, "index", T_PROC, B_INDEX);
	stdlib_bind(env, "head", T_PROC, B_HEAD);
	stdlib_bind(env, "tail", T_PROC, B_TAIL);
	stdlib_bind(env, "empty?", T_PROC, B_EMPTY);
	stdlib_bind(env, "typeof", T_PROC, B_TYPEOF);
	stdlib_bind(env, "error", T_PROCENV, B_ERROR);
	stdlib_bind(env, "cell:lambda", T_PROCENV, B_CELL_LAMBDA);
	stdlib_bind(env, "cell:macro", T_PROCENV, B_CELL_MACRO);
	stdlib_bind(env, "cell:fastmacro", T_PROCENV, B_CELL_FASTMACRO);
	stdlib_bind(env, "cell:lambda_args", T_PROC, B_CELL_LAMBDA_ARGS);
	stdlib_bind(env, "cell:lambda_body", T_PROC, B_CELL_LAMBDA_BODY);
	stdlib_bind(env, "cell:lambda_env", T_PROC, B_CELL_LAMBDA_ENV);
	stdlib_bind(env, "cell:proc", T_PROC, B_CELL_PROC);
	stdlib_bind(env, "cell:proc_env", T_PROCENV, B_CELL_PROC_ENV);
	stdlib_bind(env, "env:capture", T_PROCENV, B_ENV_CAPTURE);
	stdlib_bind(env, "env:recapture", T_PROC, B_ENV_RECAPTURE);
	stdlib_bind(env, "env:current", T_PROCENV, B_ENV_CURRENT);
	stdlib_bind(env, "env:defined", T_PROCENV, B_ENV_DEFINED);
	stdlib_bind(env, "env:define", T_PROCENV, B_ENV_DEFINE);
	stdlib_bind(env, "env:set!", T_PROCENV, B_ENV_SET);
	stdlib_bind(env, "env:new", T_PROCENV, B_ENV_NEW);
	stdlib_bind(env, "env:get", T_PROCENV, B_ENV_GET);
	stdlib_bind(env, "env:getor", T_PROCENV, B_ENV_GETOR);
	stdlib_bind(env, "gc", T_PROC, B_GC);
	stdlib_bind(env, "gc:stats", T_PROC, B_GC_STATS);
	stdlib_bind(env, "string:split", T_PROC, B_STR_SPLIT);
	stdlib_bind(env, "string:join", T_PROC, B_STR_JOIN);
	stdlib_bind(env, "string:substr", T_PROC, B_STR_SUBSTR);
	stdlib_bind(env, "string:repeat", T_PROC, B_STR_REPEAT);
	stdlib_bind(env, "file:exists", T_PROC, B_FILE_EXISTS);
	stdlib_bind(env, "file:path", T_PROC, B_FILE_PATH);
	stdlib_bind(env, "file:read", T_PROC, B_FILE_READ);
	stdlib_bind(env, "file:write", T_PROC, B_FILE_WRITE);
	stdlib_bind(env, "debug:parse", T_PROC, B_DEBUG_PARSE);
	stdlib_bind(env, "string:byte", T_PROC, B_STR_BYTE);
	stdlib_bind(env, "string:byte!", T_PROC, B_STR_SETBYTE);
	stdlib_bind(env, "string:word", T_PROC, B_STR_WORD);
	stdlib_bind(env, "string:word!", T_PROC, B_STR_SETWORD);
	stdlib_bind(env, "string:alloc", T_PROC, B_STR_ALLOC);
	stdlib_bind(env, "sys:wordsize", T_PROC, B_SYS_WORDSIZE);
	stdlib_bind(env, "bit:and", T_PROC, B_BITAND);
	stdlib_bind(env, "bit:or", T_PROC, B_BITOR);
	stdlib_bind(env, "bit:xor", T_PROC, B_BITXOR);
	stdlib_bind(env, "bit:shl", T_PROC, B_BITSHL);
	stdlib_bind(env, "bit:shr", T_PROC, B_BITSHR);
	stdlib_bind(env, "call/cc", T_PROC, B_CALLCC);
	stdlib_bind(env, "table:new", T_PROC, B_TABLE_NEW);
	stdlib_bind(env, "table:get", T_PROC, B_TABLE_GET);
	stdlib_bind(env, "table:set!", T_PROC, B_TABLE_SET);
	stdlib_bind(env, "table:del!", T_PROC, B_TABLE_DEL);
	stdlib_bind(env, "string:crc32", T_PROC, B_STR_CRC32);
#if C4SP_SYSIO
	sysio_init(env);
#endif
}
