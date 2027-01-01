// body.h -- the driver, shared by both builds.
//
// c4sc-host.c INCLUDES the generated units, for the native binary the
// differential tests run. c4sc-main.c DECLARES them instead and is
// compiled by c4lc -c into an object that c4rlink joins to the seven
// generated objects, which is how the compiler becomes a .c4r. The
// modes below are identical either way; only how the units arrive
// differs.

int *sc_eval_str (char *text) {
	return eval(rd_read(text, cs_strlen(text)), sc_genv);
}

// tokens mode: c4lc-tokens.lisp, with lex:file compiled. The output has
// to match the interpreted driver line for line, which is what
// src/c4sp/tests/expected/c4lc-tokens.txt already pins for c4lc.
int sc_tokens (int argc, char **argv) {
	int *toks, *l;
	int  counting, conforming, n;
	char *file;

	counting = conforming = 0;
	if (argc > 0 && !memcmp(*argv, "-count", 7)) { counting = 1; --argc; ++argv; }
	else if (argc > 0 && !memcmp(*argv, "-conforming", 12)) { conforming = 1; --argc; ++argv; }
	if (argc < 1) { printf("usage: c4sc-host tokens [-count|-conforming] file.c\n"); return 1; }
	file = *argv;

	sc_init_lex();
	L_lex_58conforming = conforming ? cell_true : cell_false;
	toks = L_lex_58file(mk_string(file));
	if (c4sp_err) { printf("c4sc-host: %s\n", c4sp_err_msg); return 1; }

	if (counting) {
		n = 0; l = toks;
		while (cell_type(l) == T_CONS) { ++n; l = (int *)l[CELL_B]; }
		printf("tokens %d\n", n);
		return 0;
	}
	l = toks;
	while (cell_type(l) == T_CONS) {
		pr_reset();
		cell_write((int *)l[CELL_A], 0);
		printf("%s\n", pr_term());
		l = (int *)l[CELL_B];
	}
	return 0;
}

// pp mode: c4lc-ppdump.lisp, with the preprocessor compiled. The flags
// are parsed HERE rather than in a Lisp driver, because pp:paths is a
// global the compiled unit owns -- a driver's (set! pp:paths ...) would
// set the interpreter's copy and the compiled code would read its own.
// Same reason opt mode carries opt:fuse-on across by hand.
// -U NAME as the predefines have it, "!NAME" (c4lc-pp.lisp pp:predefine:
// -D and -U are applied in the order given)
static char sc_undef_pool[4096];
static int sc_undef_used;
static char *sc_undef_spec(char *name) {
	char *s;
	int n;
	n = 0;
	while (name[n]) ++n;
	if (sc_undef_used + n + 2 > (int)sizeof(sc_undef_pool)) { printf("c4sc-host: too many -U names\n"); return "!"; }
	s = sc_undef_pool + sc_undef_used;
	s[0] = '!';
	memcpy(s + 1, name, n + 1);
	sc_undef_used = sc_undef_used + n + 2;
	return s;
}

int sc_pp (int argc, char **argv) {
	int *paths, *tail, *e, *toks, *t, step;
	char *a, *v;

	sc_init_lex();
	sc_init_pp();
	paths = tail = 0;
	// -I DIR, -D NAME[=VALUE], -U NAME, or joined as cc users write them
	while (argc > 1 && **argv == '-') {
		a = *argv;
		if ((a[1] == 'I' || a[1] == 'D' || a[1] == 'U') && a[2]) { v = a + 2; step = 1; }
		else if (!memcmp(a, "-I", 3) || !memcmp(a, "-D", 3) || !memcmp(a, "-U", 3)) { v = argv[1]; step = 2; }
		else { printf("c4sc-host: unknown flag %s\n", a); return 1; }
		if (a[1] == 'I') {
			e = cons(mk_string(v), 0);
			if (tail) { tail[CELL_B] = (int)e; tail = e; } else paths = tail = e;
		} else L_pp_58predefine(mk_string(a[1] == 'U' ? sc_undef_spec(v) : v));
		argc = argc - step; argv = argv + step;
	}
	if (argc < 1) { printf("usage: c4sc-host pp [-I dir] [-D name[=value]] [-U name] file.c\n"); return 1; }
	L_pp_58paths = paths;

	toks = L_pp_58file(mk_string(*argv));
	if (c4sp_err) { printf("c4sc-host: %s\n", c4sp_err_msg); return 1; }
	while (cell_type(toks) == T_CONS) {
		// the driver prints (+ "" kind) and (+ "" value), which is
		// cell_write on each with a space between
		t = (int *)toks[CELL_A];
		pr_reset();
		cell_write(sc_head(t), 0);
		pr_ch(' ');
		cell_write(sc_head(sc_tail(t)), 0);
		printf("%s\n", pr_term());
		toks = (int *)toks[CELL_B];
	}
	return 0;
}

// cpp mode: the preprocessor as compile -P runs it, written out as C text,
// which is what cc -E prints (c99 in C4IX, src/c4ix/user/cc.c). Each token
// is spelled as pp:spell spells it: a literal as the source wrote it, an
// identifier by its name, a punctuator or keyword by its kind (the
// keywords pp:optext lacks from the lexer's own tables). One space goes
// between the tokens of a line. A token on a later line of the same file
// starts a new line, and blank lines keep the line numbers, as gcc -E
// keeps them. Where the file changes, or more than eight lines were
// skipped, a `# LINE "FILE"` marker says where the text comes from, in
// gcc's form. Tokens a macro made carry the line of its use (pp:reline),
// so an expansion stays on that line.
//
//   c4sc-host cpp [flags] file.c
//
// The flags are compile's: -I, -D and -U as there, -conforming lexes as
// there, and the others (-O, -g, -fno-builtin, -m...) are taken and mean
// nothing here.
static int sc_cpp_len (int *l) {
	int n;
	n = 0;
	while (cell_type(l) == T_CONS) { ++n; l = (int *)l[CELL_B]; }
	return n;
}
// the name the table L, of ("name" Kind) pairs, gives kind K; 0 if none
static int *sc_kwname (int *l, int *k) {
	int *e, *ek;
	while (cell_type(l) == T_CONS) {
		e = (int *)l[CELL_A];
		ek = sc_head(sc_tail(e));
		if (cell_type(ek) == T_ATOM && ek[CELL_A] == k[CELL_A]) return sc_head(e);
		l = (int *)l[CELL_B];
	}
	return 0;
}
// token T's spelling, in the print buffer
static void sc_cpp_spell (int *t) {
	int *k, *v, *s;
	char *name;
	k = sc_head(t);
	v = sc_head(sc_tail(t));
	name = cell_type(k) == T_ATOM ? atom_name(k[CELL_A]) : "";
	pr_reset();
	// a string the preprocessor made (#x, __FILE__): its value quoted, with
	// its newlines and tabs escaped, so it stays on one line
	if (!memcmp(name, "Str", 4) && sc_cpp_len(t) <= 4) { cell_write(v, 1); return; }
	s = L_pp_58spell(t);
	if (cell_type(s) == T_STRING && s[CELL_B] > 0) { cell_write(s, 0); return; }
	// a keyword pp:optext does not spell: the lexer's tables, by kind
	if (cell_type(k) == T_ATOM) {
		if (!(s = sc_kwname(L_lex_58keywords, k))) s = sc_kwname(L_lex_58keywords2, k);
		if (s) { cell_write(s, 0); return; }
	}
	cell_write(v, 1);
}
int sc_cpp (int argc, char **argv) {
	int *paths, *predefs, *ptail, *dtail, *e, *toks, *t, *fe;
	int  conf, loc, f, ln, curf, curl, first, dot;
	char *a, *v, *kind;

	conf = 0;
	paths = predefs = ptail = dtail = 0;
	while (argc > 1 && **argv == '-') {
		a = *argv;
		v = 0;
		if ((a[1] == 'I' || a[1] == 'D' || a[1] == 'U') && a[2]) v = a + 2;
		else if ((!memcmp(a, "-I", 3) || !memcmp(a, "-D", 3) || !memcmp(a, "-U", 3)) && argc > 2) {
			v = argv[1]; --argc; ++argv;
		}
		else if (!memcmp(a, "-conforming", 12)) conf = 1;
		if (v && a[1] == 'I') {
			e = cons(mk_string(v), 0);
			if (ptail) { ptail[CELL_B] = (int)e; ptail = e; } else paths = ptail = e;
		} else if (v) {
			e = cons(mk_string(a[1] == 'U' ? sc_undef_spec(v) : v), 0);
			if (dtail) { dtail[CELL_B] = (int)e; dtail = e; } else predefs = dtail = e;
		}
		--argc; ++argv;
	}
	if (argc < 1) { printf("usage: c4sc-host cpp [-I dir] [-D name[=value]] [-U name] [flags] file.c\n"); return 1; }

	sc_init_lex();
	sc_init_pp();
	L_lex_58conforming = conf ? cell_true : cell_false;
	L_lex_58cnums = conf ? cell_true : cell_false;
	L_lex_58locs = cell_true;          // each token's file, for the markers
	L_pp_58paths = paths;
	L_pp_58predefines(predefs);
	if (c4sp_err) { printf("c4sc-host: %s\n", c4sp_err_msg); return 1; }
	toks = L_pp_58file(mk_string(*argv));
	if (c4sp_err) { printf("c4sc-host: %s\n", c4sp_err_msg); return 1; }

	curf = -1; curl = 0; first = 1; dot = 0;
	while (cell_type(toks) == T_CONS) {
		t = (int *)toks[CELL_A];
		e = sc_head(t);
		kind = cell_type(e) == T_ATOM ? atom_name(e[CELL_A]) : "";
		if (!memcmp(kind, "Eof", 4)) break;
		e = sc_head(sc_tail(sc_tail(t)));
		loc = cell_type(e) == T_INT ? e[CELL_A] : 0;
		f = loc / 1048576; ln = loc % 1048576;
		if (f != curf || ln < curl || ln > curl + 8) {
			if (curf >= 0) printf("\n");
			fe = L_lex_58files;
			while (fe && f > 0 && cell_type(fe) == T_CONS) { fe = (int *)fe[CELL_B]; --f; }
			pr_reset();
			if (cell_type(fe) == T_CONS) cell_write(sc_head((int *)fe[CELL_A]), 1); else pr_s("\"\"");
			printf("# %d %s\n", ln, pr_term());
			curf = loc / 1048576; curl = ln; first = 1;
		}
		while (curl < ln) { printf("\n"); ++curl; first = 1; }
		sc_cpp_spell(t);
		// the lexer makes ... three Dots: written together again
		if (!memcmp(kind, "Dot", 4)) { printf(first || dot ? "%s" : " %s", pr_term()); dot = 1; }
		else { printf(first ? "%s" : " %s", pr_term()); dot = 0; }
		first = 0;
		toks = (int *)toks[CELL_B];
	}
	if (curf >= 0) printf("\n");
	return 0;
}

// pptok mode: lex an ALREADY preprocessed file in pp mode and dump the
// same kind/value pairs pp mode dumps. This is the gcc -E side of the
// differential test-c4fc uses: gcc preprocesses, we lex; we preprocess,
// we lex. The two token streams must agree, which is a stronger check
// than comparing text (whitespace and line markers differ).
int sc_pptok (int argc, char **argv) {
	int *toks, *t;

	if (argc < 1) { printf("usage: c4sc-host pptok file.i\n"); return 1; }
	// NOT pp mode: an ordinary lex SKIPS '#' lines, which is how gcc's
	// `# 12 "file"` markers stay out of the comparison. test-c4fc's
	// differential is built the same way, LEX-FILE against PP-FILE.
	sc_init_lex();
	toks = L_lex_58file(mk_string(*argv));
	if (c4sp_err) { printf("c4sc-host: %s\n", c4sp_err_msg); return 1; }
	while (cell_type(toks) == T_CONS) {
		t = (int *)toks[CELL_A];
		pr_reset();
		cell_write(sc_head(t), 0);
		pr_ch(' ');
		cell_write(sc_head(sc_tail(t)), 0);
		printf("%s\n", pr_term());
		toks = (int *)toks[CELL_B];
	}
	return 0;
}

// ast mode: c4lc-ast.lisp, with lex:file and parse:program compiled.
int sc_ast (int argc, char **argv) {
	int *ast, *l;
	int  checking, n;

	checking = 0;
	if (argc > 0 && !memcmp(*argv, "-check", 7)) { checking = 1; --argc; ++argv; }
	if (argc < 1) { printf("usage: c4sc-host ast [-check] file.c\n"); return 1; }

	sc_init_lex();
	sc_init_parse();
	ast = L_parse_58program(L_lex_58file(mk_string(*argv)));
	if (c4sp_err) { printf("c4sc-host: %s\n", c4sp_err_msg); return 1; }

	l = sc_tail(ast);
	if (checking) {
		n = 0;
		while (cell_type(l) == T_CONS) { ++n; l = (int *)l[CELL_B]; }
		printf("parse ok %s (%d decls)\n", *argv, n);
		return 0;
	}
	while (cell_type(l) == T_CONS) {
		pr_reset();
		cell_write((int *)l[CELL_A], 0);
		printf("%s\n", pr_term());
		l = (int *)l[CELL_B];
	}
	return 0;
}

// compile mode: c4lc.lisp, with every phase compiled -- lexer,
// preprocessor, parser, tree passes, code generator, peephole passes
// and the .c4r writer. Nothing is left in the interpreter but file:read
// and file:write, which is why this mode is the one the byte-identity
// test uses.
//
//   c4sc-host compile [-O] [-c] [-P] [-mcisc] [-mfuse] [-mfpu] [-minline] [-minline-why]
//                     [-conforming] [-fno-builtin] [-fpic] [-g] [-g0] [-mms-bitfields]
//                     [-funsigned-char] [-fshort-enums]
//                     [-I dir] [-D name]
//                     in.c out.c4r
//
// The flags are c4lc.lisp's, one for one, and mean what they mean there;
// the c4sc-host32 rule in the Makefile stops the build if the Lisp gains
// one this does not take. Built -m32 (c4sc-host32), this is the host's
// 32-bit c4lc: the Makefile's $(call lc32).
//
// -g gives the image a source map, as c4lc.lisp's -g does: the lexer
// keeps each token's file, the parser puts the lines in, and the writer
// adds the SMAP trailer (docs/c4-explorer.md 2.2). The code is the same
// either way. -g0, no map, is the default.
int sc_compile (int argc, char **argv) {
	int *paths, *predefs, *ptail, *dtail, *e, *ast, *m, *out, *r, *toks;
	int  pass, opt, obj, usepp, cisc, fuse, fpu, inl, inlrep, conf, nobuiltin, pic, lines, msbf, uchar, senum, lp64;
	char *in, *outname;

	opt = obj = usepp = cisc = fuse = fpu = inl = inlrep = conf = nobuiltin = pic = lines = msbf = uchar = senum = lp64 = 0;
	paths = predefs = ptail = dtail = 0;
	while (argc > 0 && **argv == '-') {
		if      (!memcmp(*argv, "-O", 3)) opt = 1;
		else if (!memcmp(*argv, "-c", 3)) obj = 1;
		else if (!memcmp(*argv, "-P", 3)) usepp = 1;
		else if (!memcmp(*argv, "-mcisc", 7)) cisc = 1;
		else if (!memcmp(*argv, "-mfuse", 7)) { fuse = 1; opt = 1; }
		else if (!memcmp(*argv, "-mfpu", 6)) fpu = 1;
		// -minline implies -O, as in c4lc.lisp; -minline-why also says
		// what the inliner decided about each function, and why
		else if (!memcmp(*argv, "-minline", 9)) { inl = 1; opt = 1; }
		else if (!memcmp(*argv, "-minline-why", 13)) { inl = inlrep = 1; opt = 1; }
		else if (!memcmp(*argv, "-conforming", 12)) conf = 1;
		else if (!memcmp(*argv, "-fno-builtin", 13)) nobuiltin = 1;
		else if (!memcmp(*argv, "-fpic", 6)) pic = 1;
		else if (!memcmp(*argv, "-g", 3)) lines = 1;
		else if (!memcmp(*argv, "-g0", 4)) lines = 0;
		else if (!memcmp(*argv, "-mms-bitfields", 15)) msbf = 1;
		else if (!memcmp(*argv, "-funsigned-char", 16)) uchar = 1;
		else if (!memcmp(*argv, "-fshort-enums", 14)) senum = 1;
		else if (!memcmp(*argv, "-mlp64", 7)) lp64 = 1;     // plan-lp64, as c4lc.lisp
		else if (!memcmp(*argv, "-milp64", 8)) lp64 = 0;
		else if (!memcmp(*argv, "-I", 3) && argc > 1) {
			usepp = 1;   // -I implies -P, exactly as c4lc.lisp does
			e = cons(mk_string(argv[1]), 0);
			if (ptail) { ptail[CELL_B] = (int)e; ptail = e; } else paths = ptail = e;
			--argc; ++argv;
		}
		else if (!memcmp(*argv, "-D", 3) && argc > 1) {
			usepp = 1;   // and so does -D
			e = cons(mk_string(argv[1]), 0);
			if (dtail) { dtail[CELL_B] = (int)e; dtail = e; } else predefs = dtail = e;
			--argc; ++argv;
		}
		// -U NAME: "!NAME" among the predefines, in the flags' order
		else if (!memcmp(*argv, "-U", 3) && argc > 1) {
			usepp = 1;
			e = cons(mk_string(sc_undef_spec(argv[1])), 0);
			if (dtail) { dtail[CELL_B] = (int)e; dtail = e; } else predefs = dtail = e;
			--argc; ++argv;
		}
		// -DNAME, -DNAME=VALUE, -UNAME and -IDIR, joined as cc users write them
		else if ((*argv)[0] == '-' && ((*argv)[1] == 'D' || (*argv)[1] == 'U') && (*argv)[2]) {
			usepp = 1;
			e = cons(mk_string((*argv)[1] == 'U' ? sc_undef_spec(*argv + 2) : *argv + 2), 0);
			if (dtail) { dtail[CELL_B] = (int)e; dtail = e; } else predefs = dtail = e;
		}
		else if ((*argv)[0] == '-' && (*argv)[1] == 'I' && (*argv)[2]) {
			usepp = 1;
			e = cons(mk_string(*argv + 2), 0);
			if (ptail) { ptail[CELL_B] = (int)e; ptail = e; } else paths = ptail = e;
		}
		else { printf("c4sc-host: unknown flag %s\n", *argv); return 1; }
		--argc; ++argv;
	}
	if (argc < 2) { printf("usage: c4sc-host compile [flags] in.c out.c4r\n"); return 1; }
	in = *argv; outname = argv[1];

	sc_init_lex();
	sc_init_pp();
	sc_init_parse();
	sc_init_c4r();
	sc_init_tree();
	sc_init_gen();
	sc_init_opt();

	L_lex_58conforming = conf ? cell_true : cell_false;
	// -mlp64 at 64 bits: C's types for literals too (c4lc.lisp the same)
	L_lex_58cnums = (conf || (lp64 && sizeof(void *) == 8)) ? cell_true : cell_false;
	L_gen_58objmode = obj ? cell_true : cell_false;
	L_gen_58cisc = cisc ? cell_true : cell_false;
	L_gen_58fuse = fuse ? cell_true : cell_false;
	L_gen_58fpu = fpu ? cell_true : cell_false;
	L_gen_58nobuiltin = nobuiltin ? cell_true : cell_false;
	L_gen_58pic = pic ? cell_true : cell_false;
	L_gen_58opt = opt ? cell_true : cell_false;
	// files numbered always, so a message names its file (E1, C9);
	// their sizes and CRCs only for -g's map (c4lc.lisp the same)
	L_lex_58locs = cell_true;
	L_lex_58srcmap = lines ? cell_true : cell_false;
	L_p_58lines = lines ? cell_true : cell_false;
	L_p_58msbf = msbf ? cell_true : cell_false;
	L_p_58uchar = uchar ? cell_true : cell_false;
	L_gen_58uchar = uchar ? cell_true : cell_false;
	L_p_58shortenums = senum ? cell_true : cell_false;
	L_p_58lp64 = lp64 ? cell_true : cell_false;
	L_gen_58lp64 = lp64 ? cell_true : cell_false;
	L_c4r_58lp64 = (lp64 && sizeof(void *) == 8) ? cell_true : cell_false;
	// what -mlp64 says to a header (c4lc.lisp the same, in the same order)
	if (lp64 && sizeof(void *) == 8) {
		static char *lpdefs[] = { "__LP64__=1", "_LP64=1", "__c4_lp64__=1" };
		int k;
		for (k = 0; k < 3; k++) {
			e = cons(mk_string(lpdefs[k]), 0);
			if (dtail) { dtail[CELL_B] = (int)e; dtail = e; } else predefs = dtail = e;
		}
	}

	if (usepp) {
		L_pp_58paths = paths;
		L_pp_58predefines(predefs);
		if (c4sp_err) { printf("c4sc-host: %s\n", c4sp_err_msg); return 1; }
		toks = L_pp_58file(mk_string(in));
	} else {
		toks = L_lex_58file(mk_string(in));
	}
	if (c4sp_err) { printf("c4sc-host: %s\n", c4sp_err_msg); return 1; }
	// twice when the first pass wanted a helper the parse left out, as
	// only the unit's headers said double or long long (c4lc-parse's
	// parse:lean): the second as before, the parser, the tree passes and
	// the generator afresh, their switches set again (c4lc.lisp the same)
	pass = 0;
	while (1) {
		ast = L_parse_58program(toks);
		if (c4sp_err) { printf("c4sc-host: %s\n", c4sp_err_msg); return 1; }
		if (opt) {
			L_tree_58objmode = obj ? cell_true : cell_false;
			L_tree_58lp64 = lp64 ? cell_true : cell_false;
			L_tree_58inlining = inl ? cell_true : cell_false;
			L_tree_58inlinereport = inlrep ? cell_true : cell_false;
			ast = L_tree_58optimize(ast);
			if (c4sp_err) { printf("c4sc-host: %s\n", c4sp_err_msg); return 1; }
		}
		m = L_gen_58module(ast);
		if (c4sp_err) { printf("c4sc-host: %s\n", c4sp_err_msg); return 1; }
		if (pass || !sc_true(L_gen_58needhelp)) break;
		pass = 1;
		sc_init_parse();
		sc_init_tree();
		sc_init_gen();
		L_parse_58lean = cell_false;
		L_gen_58objmode = obj ? cell_true : cell_false;
		L_gen_58cisc = cisc ? cell_true : cell_false;
		L_gen_58fuse = fuse ? cell_true : cell_false;
		L_gen_58fpu = fpu ? cell_true : cell_false;
		L_gen_58nobuiltin = nobuiltin ? cell_true : cell_false;
		L_gen_58pic = pic ? cell_true : cell_false;
		L_gen_58opt = opt ? cell_true : cell_false;
		L_gen_58uchar = uchar ? cell_true : cell_false;
		L_p_58lines = lines ? cell_true : cell_false;
		L_p_58msbf = msbf ? cell_true : cell_false;
		L_p_58uchar = uchar ? cell_true : cell_false;
		L_p_58shortenums = senum ? cell_true : cell_false;
		L_p_58lp64 = lp64 ? cell_true : cell_false;
		L_gen_58lp64 = lp64 ? cell_true : cell_false;
	}
	if (opt) {
		L_opt_58fuse_45on = fuse ? cell_true : cell_false;
		m = L_c4opt_58optimize(m);
		if (c4sp_err) { printf("c4sc-host: %s\n", c4sp_err_msg); return 1; }
	}

	// v3 for both objects and whole-program images: uninitialized
	// globals are segregated to BSS, exactly as c4lc.lisp does it.
	L_c4r_58v3 = cell_true;
	L_c4r_58bss_45extra = L_gen_58bssextra;
	L_c4r_58bss_45size = L_gen_58bsssize;    // how much of it is BSS (c4r.lisp)
	if (lines) L_c4r_58srcfiles = L_lex_58files;
	out = L_c4r_58encode(m);
	L_c4r_58bss_45extra = mk_int(0);
	L_c4r_58bss_45size = mk_int(0);
	if (c4sp_err) { printf("c4sc-host: %s\n", c4sp_err_msg); return 1; }

	// The size line comes BEFORE the write, because under bare c4m there
	// is no write syscall and the write is the only part that cannot
	// happen -- the compile itself has. Reporting first makes a hosted
	// run comparable with a native one on the number that matters.
	printf(";; c4lc: %s - %d bytes - %s\n", in, out[CELL_B], outname);
	r = sc_call_named("file:write", cons(mk_string(outname), cons(out, 0)));
	if (c4sp_err || cell_is_false(r)) { printf("c4sc: write failed\n"); return 1; }
	return 0;
}

// The driver proper. main() is a wrapper so that every one of the
// returns below passes through one place that hands the memory back --
// see gc_shutdown in src/c4sp/include/gc.h. Under a host that is
// courtesy; under C4KE, where this runs as a task and the kernel cannot
// see a task's own allocations, it is the difference between twelve
// compiles fitting in 32 MB and not.
static int sc_run (int argc, char **argv) {
	int *orig, *m, *m2, *out, *r;
	char *in, *outname;
	int   fuse, tokens, pp, ast, pptok, comp, cpp, cells;

	gc_stack_base = (int *)&orig;
	fuse = 0;
	tokens = pp = ast = pptok = comp = cpp = 0;
	cells = 4000000;   // the same default the timings use for c4sp
	--argc; ++argv;
	if (argc > 1 && !memcmp(*argv, "-c", 3)) {
		--argc; ++argv;
		cells = 0;
		in = *argv;
		while (*in >= '0' && *in <= '9') cells = cells * 10 + (*in++ - '0');
		--argc; ++argv;
	}
	// -C N: the arena grows to N cells at most (gc_collect); C4IX's cc
	// gives it from the memory the machine has free
	if (argc > 1 && !memcmp(*argv, "-C", 3)) {
		--argc; ++argv;
		gc_cells_max = 0;
		in = *argv;
		while (*in >= '0' && *in <= '9') gc_cells_max = gc_cells_max * 10 + (*in++ - '0');
		--argc; ++argv;
	}
	if (argc > 0 && !memcmp(*argv, "tokens", 7)) { tokens = 1; --argc; ++argv; }
	else if (argc > 0 && !memcmp(*argv, "compile", 8)) { comp = 1; --argc; ++argv; }
	else if (argc > 0 && !memcmp(*argv, "pptok", 6)) { pptok = 1; --argc; ++argv; }
	else if (argc > 0 && !memcmp(*argv, "cpp", 4)) { cpp = 1; --argc; ++argv; }
	else if (argc > 0 && !memcmp(*argv, "pp", 3)) { pp = 1; --argc; ++argv; }
	else if (argc > 0 && !memcmp(*argv, "ast", 4)) { ast = 1; --argc; ++argv; }
	else if (argc > 0 && !memcmp(*argv, "opt", 4)) { --argc; ++argv; }
	// opt mode's -mfuse, and only opt mode's: taken here for every mode,
	// it was "compile -mfuse"'s too, and compile never saw the flag -- an
	// unfused, unoptimized image where c4lc.lisp writes a fused one
	if (!tokens && !pp && !ast && !pptok && !comp && !cpp
	    && argc > 0 && !memcmp(*argv, "-mfuse", 7)) { fuse = 1; --argc; ++argv; }
	if (!tokens && !pp && !ast && !pptok && !comp && !cpp && argc < 2) { printf("usage: c4sc-host [opt] [-mfuse] in.c4r out.c4r\n"); return 1; }
	in = *argv; outname = (tokens || pp || ast || pptok || comp || cpp) ? 0 : argv[1];

	if (atoms_init()) return 1;
	if (gc_init(cells)) return 1;
	if (pr_init()) return 1;
	sc_genv = mk_env(0);
	gc_root_genv = sc_genv;
	stdlib_init(sc_genv);

	if (tokens) return sc_tokens(argc, argv);
	if (pp) return sc_pp(argc, argv);
	if (pptok) return sc_pptok(argc, argv);
	if (cpp) return sc_cpp(argc, argv);
	if (comp) return sc_compile(argc, argv);
	if (ast) return sc_ast(argc, argv);

	sc_init_c4r();
	sc_init_opt();

	// file:read and file:write stay in the interpreter: they are where
	// c4sp resolves a path and where it chooses between the host and
	// C4KE's ramfs, and duplicating that would be duplicating a policy.
	orig = sc_call_named("file:path", cons(mk_string(in), 0));
	orig = sc_call_named("file:read", cons(orig, 0));
	if (c4sp_err || !orig) { printf("c4sc-host: cannot read %s\n", in); return 1; }
	// its source map, if it has one, rides through the passes as items,
	// as in c4opt-run.lisp
	m = L_c4r_58smap_45carry(L_c4r_58decode(orig));
	if (c4sp_err) { printf("c4sc-host: %s\n", c4sp_err_msg); return 1; }

	L_opt_58fuse_45on = fuse ? cell_true : cell_false;
	m2 = L_c4opt_58optimize(m);
	if (c4sp_err) { printf("c4sc-host: %s\n", c4sp_err_msg); return 1; }

	out = L_c4r_58encode(m2);
	if (c4sp_err) { printf("c4sc-host: %s\n", c4sp_err_msg); return 1; }
	printf(";; c4opt: %s - %d -> %d bytes\n", in, orig[CELL_B], out[CELL_B]);
	r = sc_call_named("file:write", cons(mk_string(outname), cons(out, 0)));
	if (c4sp_err || cell_is_false(r)) { printf("c4sc-host: write failed\n"); return 1; }
	return 0;
}

int main (int argc, char **argv) {
	int r;
	r = sc_run(argc, argv);
	gc_shutdown();
	pr_shutdown();
	atoms_shutdown();
	stdlib_shutdown();
	return r;
}
