// c4sp: reader and printer
//
// A port of alisp's parser (parser.cpp / lib/parser.js): tokens are (, ),
// "strings", ;; comments and generic runs of non-delimiter characters.
// 'x reads as (quote x) -- the corrected behaviour from alisp efdf948.
// A string ends where alisp's ends (a backslash shields the next
// character), and its escapes are C's: \n \t \r \0 \\ \" and \xHH (two
// hex digits) are the bytes they name, so "a\nb" is three bytes. Any
// other backslash and the character after it are kept as they are, as
// alisp kept every escape (docs/codeengine.md, M1.3; until then c4sp
// translated none).
//
// The printer is the inverse and is also how the optimizer will emit its
// output, so it needs to be exact rather than pretty. Two modes:
//   display (pr_quote = 0): strings print raw, alisp's toString
//   write   (pr_quote = 1): strings print quoted, " \ and control bytes
//                           escaped, so output re-reads to the same bytes
//
// Character constants appear as numbers where C4's lexer would mangle the
// escape: only \n survives its single-escape rule (docs/internals.md 1.3).

// -- output buffer --

char *pr_buf;
int   pr_len, pr_cap;

int pr_init () {
	pr_cap = 65536;
	pr_len = 0;
	if (!(pr_buf = malloc(pr_cap))) {
		printf("c4sp: cannot allocate print buffer\n");
		return 1;
	}
	return 0;
}

void pr_reset () { pr_len = 0; }

// Give the print buffer back. See gc_shutdown in gc.h for why a program
// that is about to exit bothers.
void pr_shutdown () {
	if (pr_buf) free(pr_buf);
	pr_buf = 0;
	pr_len = pr_cap = 0;
}

void pr_ch (int c) {
	char *n;
	int i;
	if (pr_len + 2 > pr_cap) {
		pr_cap = pr_cap * 2;
		if (!(n = malloc(pr_cap))) { c4sp_error("print buffer overflow"); return; }
		i = 0;
		while (i < pr_len) { n[i] = pr_buf[i]; ++i; }
		free(pr_buf);
		pr_buf = n;
	}
	pr_buf[pr_len++] = c;
}

void pr_sn (char *s, int len) {
	int i;
	i = 0;
	while (i < len) pr_ch(s[i++]);
}

void pr_s (char *s) { while (*s) pr_ch(*s++); }

// Nul-terminate without consuming length, so pr_buf works with %s.
char *pr_term () {
	pr_buf[pr_len] = 0;
	return pr_buf;
}

void pr_uint (int v) {
	if (v >= 10) pr_uint(v / 10);
	pr_ch('0' + v % 10);
}

void pr_int (int v) {
	if (v < 0) { pr_ch('-'); pr_uint(-v); }
	else pr_uint(v);
}

// Print a binary32 value. Rendered at 6 digits then trimmed of trailing
// zeros (and a bare point), which reproduces how alisp's JS prints simple
// values: 0.5 -> "0.5", 1.0 -> "1", 3.14 -> "3.14".
char *pr_f32_buf;

void pr_f32 (int bits) {
	int n, dot, i;
	if (!pr_f32_buf) pr_f32_buf = malloc(64);
	n = f32_to_string(bits, pr_f32_buf, 6);
	dot = 0;
	i = 0;
	while (i < n) if (pr_f32_buf[i++] == '.') dot = 1;
	if (dot) {
		while (n > 1 && pr_f32_buf[n - 1] == '0') --n;
		if (n > 1 && pr_f32_buf[n - 1] == '.') --n;
	}
	pr_sn(pr_f32_buf, n);
}

// -- printer --

// A string's bytes as the reader would read them back: " and \ escaped,
// newline, tab, return and NUL as \n \t \r \0, any other control byte as
// \xHH. (Numbers, not character constants: see the top.)
void pr_quoted (char *s, int len) {
	int i, c;
	char *hx;
	hx = "0123456789abcdef";
	i = 0;
	while (i < len) {
		c = s[i++] & 255;
		if (c == 34 || c == 92) { pr_ch(92); pr_ch(c); }
		else if (c == 10) { pr_ch(92); pr_ch('n'); }
		else if (c == 9) { pr_ch(92); pr_ch('t'); }
		else if (c == 13) { pr_ch(92); pr_ch('r'); }
		else if (c == 0) { pr_ch(92); pr_ch('0'); }
		else if (c < 32 || c == 127) { pr_ch(92); pr_ch('x'); pr_ch(hx[c >> 4]); pr_ch(hx[c & 15]); }
		else pr_ch(c);
	}
}

void cell_write (int *x, int quote) {
	int t, first;
	if (!x) { pr_s("nil"); return; }
	t = x[CELL_TYPE];
	if (t == T_ATOM) { pr_s(atom_name(x[CELL_A])); return; }
	if (t == T_INT) { pr_int(x[CELL_A]); return; }
	if (t == T_FLOAT) { pr_f32(x[CELL_A]); return; }
	if (t == T_STRING) {
		if (quote) { pr_ch('"'); pr_quoted((char *)x[CELL_A], x[CELL_B]); pr_ch('"'); }
		else pr_sn((char *)x[CELL_A], x[CELL_B]);
		return;
	}
	if (t == T_CONS) {
		pr_ch('(');
		first = 1;
		while (cell_type(x) == T_CONS) {
			if (!first) pr_ch(' ');
			first = 0;
			cell_write((int *)x[CELL_A], quote);
			x = (int *)x[CELL_B];
		}
		if (x) { // improper list; nothing in the reader makes one
			pr_s(" . ");
			cell_write(x, quote);
		}
		pr_ch(')');
		return;
	}
	if (t == T_LAMBDA || t == T_MACRO || t == T_FASTMACRO) {
		// alisp prints closures env-first: (lambda (#env 2) (n) (body))
		if (t == T_LAMBDA) pr_s("(lambda ");
		else if (t == T_MACRO) pr_s("(macro ");
		else pr_s("(fastmacro ");
		cell_write((int *)x[CELL_C], quote);
		pr_ch(' ');
		cell_write((int *)x[CELL_A], quote);
		pr_ch(' ');
		cell_write((int *)x[CELL_B], quote);
		pr_ch(')');
		return;
	}
	if (t == T_PROC) { pr_s("#proc"); return; }
	if (t == T_CONT) { pr_s("#continuation"); return; }
	if (t == T_PROCENV) { pr_s("#procenv"); return; }
	if (t == T_ENV) {
		pr_s("(#env ");
		pr_int(x[CELL_C]);
		pr_ch(')');
		return;
	}
	pr_s("?cell?");
}

// -- equality --
//
// alisp's equal() dispatches on the FIRST argument's type, and its string
// and number cases fall back to comparing printed forms, so (= "-s" '-s)
// is true while (= '-s "-s") takes the atom path and is false. seval.lisp
// leans on exactly this when matching command line flags. Lives here
// rather than cells.h because the fallback needs the printer.

// Compare the display forms of two cells using the shared print buffer.
// Each leaf comparison is self-contained, so recursive list comparison
// interleaves safely with it.
int cell_display_equal (int *a, int *b) {
	int mark;
	pr_reset();
	cell_write(a, 0);
	mark = pr_len;
	cell_write(b, 0);
	if (pr_len - mark != mark) return 0;
	return !memcmp(pr_buf, pr_buf + mark, mark);
}

int cell_equal (int *a, int *b) {
	int ta, tb;
	if (a == b) return 1;
	ta = cell_type(a); tb = cell_type(b);
	// nil the value and nil the atom are the same thing (alisp's Nil IS
	// the atom nil; unevaluated program text holds the atom form)
	if (ta == T_NIL) return tb == T_ATOM && b[CELL_A] == A_NIL;
	if (tb == T_NIL) return ta == T_ATOM && a[CELL_A] == A_NIL;
	if (ta == T_STRING) {
		if (tb == T_STRING)
			return a[CELL_B] == b[CELL_B] &&
			       !memcmp((char *)a[CELL_A], (char *)b[CELL_A], a[CELL_B]);
		return cell_display_equal(a, b);
	}
	if (ta == T_INT || ta == T_FLOAT) {
		if (ta == T_INT && tb == T_INT) return a[CELL_A] == b[CELL_A];
		if (tb == T_INT || tb == T_FLOAT)
			// Mixed int/float, or float/float: alisp's one number type
			// makes (= 1 1.0) true; f32_eq also gets -0.0 == 0.0 and
			// NaN != NaN right, matching JS ===
			return f32_eq(ta == T_INT ? f32_from_int(a[CELL_A]) : a[CELL_A],
			              tb == T_INT ? f32_from_int(b[CELL_A]) : b[CELL_A]);
		return cell_display_equal(a, b);
	}
	if (ta != tb) return 0;
	if (ta == T_ATOM) return a[CELL_A] == b[CELL_A];
	if (ta == T_CONS)
		return cell_equal((int *)a[CELL_A], (int *)b[CELL_A]) &&
		       cell_equal((int *)a[CELL_B], (int *)b[CELL_B]);
	if (ta == T_LAMBDA || ta == T_MACRO || ta == T_FASTMACRO)
		return cell_equal((int *)a[CELL_A], (int *)b[CELL_A]) &&
		       cell_equal((int *)a[CELL_B], (int *)b[CELL_B]) &&
		       a[CELL_C] == b[CELL_C];
	// T_PROC/T_PROCENV/T_ENV: identity (a == b failed above)
	return a[CELL_A] == b[CELL_A] && ta != T_ENV;
}

// -- reader --

char *rd_src;
int   rd_pos, rd_len;

int rd_isspace (int c) { return c == 32 || c == 9 || c == 10 || c == 13 || c == 12 || c == 11; }
int rd_isdigit (int c) { return c >= '0' && c <= '9'; }
int rd_isdelim (int c) { return rd_isspace(c) || c == '(' || c == ')'; }

// Skip whitespace and ;; comments
void rd_skip () {
	int c;
	while (rd_pos < rd_len) {
		c = rd_src[rd_pos];
		if (rd_isspace(c)) ++rd_pos;
		else if (c == ';' && rd_pos + 1 < rd_len && rd_src[rd_pos + 1] == ';') {
			while (rd_pos < rd_len && rd_src[rd_pos] != 10 && rd_src[rd_pos] != 13)
				++rd_pos;
		}
		else return;
	}
}

// Classify and convert a generic token: integer, float, or interned atom.
// The integer path must win whenever the token has no point or exponent:
// binary32 cannot represent every int exactly (design, open questions).
int *rd_token_cell (char *s, int len) {
	int i, neg, v, isint, bits;
	char *end;
	// Numbers start with a digit, or a minus followed by a digit
	if (rd_isdigit(s[0]) || (len > 1 && s[0] == '-' && rd_isdigit(s[1]))) {
		neg = (s[0] == '-');
		i = neg ? 1 : 0;
		isint = 1;
		v = 0;
		while (i < len) {
			if (!rd_isdigit(s[i])) { isint = 0; i = len; }
			else v = v * 10 + (s[i++] - '0');
		}
		if (isint) return mk_int(neg ? -v : v);
		// A float literal ("1.5", "2e3"), binary32 via c4_float.h. The
		// token is not nul-terminated, so the whole span must be consumed.
		bits = f32_from_string(s, &end);
		if (end == s + len) return mk_float(bits);
		// "12abc" and friends: an atom, as good a choice as any
	}
	return mk_atom(atom_intern(s, len));
}

int rd_hex (int c) {
	if (c >= '0' && c <= '9') return c - '0';
	if (c >= 'a' && c <= 'f') return c - 'a' + 10;
	if (c >= 'A' && c <= 'F') return c - 'A' + 10;
	return -1;
}

// A string's LEN bytes from S, its escapes translated (see the top). One
// with no backslash is taken as it is.
int *rd_string (char *s, int len) {
	char *b;
	int i, n, c, h, l;
	i = 0;
	while (i < len && s[i] != 92) ++i;
	if (i == len) return mk_string_len(s, len);
	if (!(b = malloc(len + 1))) { c4sp_error("out of memory reading a string"); return 0; }
	i = 0;
	n = 0;
	while (i < len) {
		c = s[i++];
		if (c != 92 || i == len) { b[n++] = c; continue; }
		c = s[i++];
		if (c == 'n') b[n++] = 10;
		else if (c == 't') b[n++] = 9;
		else if (c == 'r') b[n++] = 13;
		else if (c == '0') b[n++] = 0;
		else if (c == 92 || c == 34) b[n++] = c;
		else if (c == 'x' && i + 1 < len && (h = rd_hex(s[i])) >= 0 && (l = rd_hex(s[i + 1])) >= 0) {
			b[n++] = h * 16 + l;
			i = i + 2;
		}
		else { b[n++] = 92; b[n++] = c; }   // not one of C's: both kept
	}
	b[n] = 0;
	return mk_string_own(b, n);
}

int *rd_expr () {
	int c, start;
	int *head, *tail, *e, escape;

	rd_skip();
	if (c4sp_err) return 0;
	if (rd_pos >= rd_len) { c4sp_error("unexpected end of input"); return 0; }
	c = rd_src[rd_pos];

	if (c == '(') {
		++rd_pos;
		head = tail = 0;
		while (1) {
			rd_skip();
			if (rd_pos >= rd_len) { c4sp_error("missing closing )"); return 0; }
			if (rd_src[rd_pos] == ')') { ++rd_pos; return head; }
			e = cons(rd_expr(), 0);
			if (c4sp_err) return 0;
			if (tail) { tail[CELL_B] = (int)e; tail = e; }
			else head = tail = e;
		}
	}
	if (c == ')') { c4sp_error("unexpected )"); return 0; }
	if (c == 39) { // quote character: 'x -> (quote x)
		++rd_pos;
		e = rd_expr();
		if (c4sp_err) return 0;
		return cons(mk_atom(A_QUOTE), cons(e, 0));
	}
	if (c == '"') {
		// alisp's escape scan: a backslash shields the next character from
		// ending the string; then its escapes are translated.
		start = rd_pos + 1;
		escape = 0;
		while (1) {
			++rd_pos;
			if (escape) --escape;
			if (rd_pos >= rd_len) { c4sp_error("unterminated string"); return 0; }
			if (rd_src[rd_pos] == 92) escape = 2;
			if (!escape && rd_src[rd_pos] == '"') {
				++rd_pos;
				return rd_string(rd_src + start, rd_pos - 1 - start);
			}
		}
	}
	// Generic token
	start = rd_pos;
	while (rd_pos < rd_len && !rd_isdelim(rd_src[rd_pos])) ++rd_pos;
	return rd_token_cell(rd_src + start, rd_pos - start);
}

// Parse the first expression in a string.
int *rd_read (char *src, int len) {
	rd_src = src;
	rd_pos = 0;
	rd_len = len;
	return rd_expr();
}

// -- file loading --

#if C4SP_C4IX
enum { C4SP_OPEN_MODE = 0 };      // C4IX's own open: read only
#else
enum { C4SP_OPEN_MODE = 0x8000 }; // matches load-c4r.c's FILE_OPEN_MODE
#endif

// Read a whole file into a malloc'd buffer; length in *out_len.
char *rd_file (char *path, int *out_len) {
	int fd, cap, len, n, i;
	char *buf, *nbuf;
	if ((fd = open(path, C4SP_OPEN_MODE)) < 0) return 0;
	cap = 65536;
	len = 0;
	if (!(buf = malloc(cap))) { close(fd); return 0; }
	while ((n = read(fd, buf + len, cap - len - 1)) > 0) {
		len = len + n;
		if (len + 1 >= cap) {
			cap = cap * 2;
			if (!(nbuf = malloc(cap))) { free(buf); close(fd); return 0; }
			i = 0;
			while (i < len) { nbuf[i] = buf[i]; ++i; }
			free(buf);
			buf = nbuf;
		}
	}
	close(fd);
	buf[len] = 0;
	*out_len = len;
	return buf;
}
