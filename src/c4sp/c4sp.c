// c4sp -- a Lisp interpreter in C4, modelled on alisp
//
// See docs/c4sp-design.md. Runs natively (gcc), and -- compiled by c4lc
// (c4lc -O, run by the native c4sp) to a .c4r -- under c4m, inside C4KE,
// and on c4bb. The image carries the C4DOS file API (below).
//
// Build:
//   native:  make c4sp        (gcc -O2: safe because gc_collect() spills
//                              the callee-saved registers with setjmp
//                              before scanning the stack; see gc.h)
//   c4r:     make c4sp.c4r    (gcc -E -DC4SP_DOS=1, then c4lc -O)
//   run:     ./c4m load-c4r.c -- c4sp.c4r file.lisp [args...]
//   C4KE:    ./c4m load-c4r.c -- c4ke.c4r c4sp.c4r file.lisp
//   C4IX:    /bin/c4sp, built -D C4SP_C4IX against libc4ix (disk64.sh,
//            build-images.sh): files are C4IX's own
//
// The native build and /bin/c4sp have io:, net: and json: too
// (src/c4sp/include/sysio.h: standard input and output, the environment, TCP),
// for Lisp that serves (docs/codeengine.md); the DOS image has not.
//
// Usage:
//   c4sp [-p] [-R] [-i] [-c ncells] [file.lisp] [args...]
//     -p         parse only: print the canonical written form
//     -R         use the recursive reference evaluator instead of the CEK
//                machine (kept as the oracle the machine is diffed against)
//     -i         interactive REPL (after running file.lisp, when given)
//     -c ncells  first block of the cell arena (default 65536; it grows)

// The native build's sockets (sysio-posix.h), before c4.h makes int a word
#if !defined(__c4cc__) && !defined(C4SP_C4IX) && !defined(C4SP_DOS)
#include <sys/types.h>
#include <sys/socket.h>
#include <netdb.h>
#include <netinet/in.h>
#include <unistd.h>
#endif
#include "c4.h"
#include "c4m.h"
#include "c4_float.h"
// The C4DOS API, for file:read and file:write. A transient's own open()
// only ever sees the host disk (src/c4cc/c4cc.c:2016), so a compiler
// running under C4DOS reaches the RAM disk the way every other tool
// here does: through the table the DOS loader injects.
//
// gcc takes the stubs -- there is no DOS on a host, and dos_can_write()
// answering 0 is the honest result. The IMAGE builds take the real
// header, selected by -DC4SP_DOS=1 at the gcc -E step, because that is
// the only build where the answer can be yes. c4cc.c makes the same
// choice by skipping '#' lines; c4sp.c is preprocessed, so it says so.
#ifdef C4SP_DOS
#include "c4dos.h"
#else
#include "c4dos_native.h"
#endif

#ifdef C4SP_C4IX
#include "c4ix_user.h"
#include "c4ix_net.h"
#endif

#include "src/c4sp/include/cell.h"
#include "src/c4sp/include/gc.h"
#include "src/c4sp/include/cells.h"
#include "src/c4sp/include/atoms.h"
#include "src/c4sp/include/read.h"
// io:, net: and json: (stdlib.h includes sysio.h): a platform's calls
#if NATIVE
#define C4SP_SYSIO 1
#include "src/c4sp/include/sysio-posix.h"
#elif defined(C4SP_C4IX)
#define C4SP_SYSIO 1
#include "src/c4sp/include/sysio-c4ix.h"
#endif
#include "src/c4sp/include/stdlib.h"
#include "src/c4sp/include/eval.h"
#include "src/c4sp/include/cek.h"

void c4sp_usage () {
	printf("usage: c4sp [-p] [-R] [-i] [-c ncells] [file.lisp] [args...]\n");
}

// Evaluate with whichever evaluator was selected, printing any error.
// Returns the result; *ok is cleared on error.
int c4sp_opt_recursive;

int *c4sp_eval_top (int *x, int *genv) {
	if (c4sp_opt_recursive) return eval(x, genv);
	return eval_cek(x, genv);
}

// The interactive loop: one expression per line, errors reported and
// cleared so the session continues.
void c4sp_repl (int *genv) {
	char *line;
	int   pos, r, done, blank, *x;

	if (!(line = malloc(4096))) return;
	while (1) {
		printf("c4sp> ");
#if NATIVE
		fflush(stdout);
#endif
		// Read one line, byte at a time (no break in C4: a done flag)
		pos = 0;
		done = 0;
		r = 1;
		while (!done && pos < 4095) {
			r = read(0, line + pos, 1);
			if (r <= 0) done = 1;             // EOF or error
			else if (line[pos] == 10) done = 1; // newline ends the line
			else ++pos;
		}
		if (r <= 0 && pos == 0) { printf("\n"); return; } // EOF
		// Skip blank lines
		blank = 1;
		r = 0;
		while (r < pos) if (!rd_isspace(line[r++])) blank = 0;
		if (blank) continue;
		x = rd_read(line, pos);
		if (c4sp_err) {
			printf("c4sp: parse error: %s\n", c4sp_err_msg);
			c4sp_err = 0;
			continue;
		}
		x = c4sp_eval_top(x, genv);
		if (c4sp_err) {
			printf("c4sp: error: %s\n", c4sp_err_msg);
			c4sp_err = 0;
			continue;
		}
		pr_reset();
		cell_write(x, 0);
		printf("%s\n", pr_term());
	}
}

// See gc_shutdown in include/gc.h: main() wraps the driver so that every
// exit path returns the arena, which matters when this runs as a task
// under a kernel that cannot see a task's own allocations.
static int c4sp_run (int argc, char **argv) {
	int   opt_parse, opt_cells, opt_repl, endopts;
	char *file, *src;
	int   srclen;
	int  *x, *genv, *head, *tail, *e;
	int   stack_base_marker;

	// The address of a local in main is the upper bound for the
	// conservative stack scan (M2).
	gc_stack_base = &stack_base_marker;

	opt_parse = 0;
	opt_repl = 0;
	c4sp_opt_recursive = 0;
	opt_cells = 65536;
	endopts = 0;
	file = 0;

	--argc; ++argv;
	while (argc > 0 && !endopts) {
		if (**argv == '-' && (*argv)[1]) {
			if ((*argv)[1] == 'p') opt_parse = 1;
			else if ((*argv)[1] == 'R') c4sp_opt_recursive = 1;
			else if ((*argv)[1] == 'i') opt_repl = 1;
			else if ((*argv)[1] == 'c') {
				--argc; ++argv;
				if (!argc) { c4sp_usage(); return 1; }
				opt_cells = 0;
				src = *argv;
				while (*src >= '0' && *src <= '9')
					opt_cells = opt_cells * 10 + (*src++ - '0');
				if (opt_cells < 256) { printf("c4sp: -c needs at least 256 cells\n"); return 1; }
			}
			else { c4sp_usage(); return 1; }
		} else {
			file = *argv;
			endopts = 1; // everything after the file belongs to the script
		}
		--argc; ++argv;
	}
	if (!file && !opt_repl) { c4sp_usage(); return 1; }

	if (atoms_init()) return 1;
	if (gc_init(opt_cells)) return 1;
	if (pr_init()) return 1;

	// Global environment first: the REPL needs it even with no file.
	// Remaining command line arguments are parsed as expressions into
	// argv, as alisp does.
	genv = mk_env(0);
	gc_root_genv = genv;
	stdlib_init(genv);
	head = tail = 0;
	while (argc > 0) {
		e = cons(rd_read(*argv, cs_strlen(*argv)), 0);
		if (c4sp_err) {
			printf("c4sp: cannot parse argument '%s': %s\n", *argv, c4sp_err_msg);
			return 1;
		}
		if (tail) { tail[CELL_B] = (int)e; tail = e; }
		else head = tail = e;
		--argc; ++argv;
	}
	env_define(genv, atom_intern("argv", 4), head);

	if (file) {
		if (!(src = rd_file(file, &srclen))) {
			printf("c4sp: unable to open '%s'\n", file);
			return 1;
		}
		x = rd_read(src, srclen);
		if (c4sp_err) {
			printf("c4sp: parse error: %s\n", c4sp_err_msg);
			return 2;
		}
		if (opt_parse) {
			pr_reset();
			cell_write(x, 1);
			printf("%s\n", pr_term());
			return 0;
		}
		x = c4sp_eval_top(x, genv);
		if (c4sp_err) {
			printf("c4sp: error: %s\n", c4sp_err_msg);
			return 2;
		}
		// alisp prints the final result
		pr_reset();
		cell_write(x, 0);
		printf("%s\n", pr_term());
	}

	if (opt_repl) c4sp_repl(genv);
	return 0;
}

int main (int argc, char **argv) {
	int r;
	r = c4sp_run(argc, argv);
	gc_shutdown();
	pr_shutdown();
	atoms_shutdown();
	stdlib_shutdown();
	return r;
}
