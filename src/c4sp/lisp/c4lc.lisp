;; c4lc.lisp -- driver: compile a C file to a .c4r image or .c4o object
;;
;;   c4sp c4lc.lisp [-O] [-c] in.c out
;;
;; -O runs the tree passes and the c4opt peephole passes in-process.
;; -c compiles ONE UNIT to an object: prototypes with no definition
;;    become extern symbols whose call sites carry SYMBOL-typed
;;    patches, main is optional (entry -1 without it), and c4rlink
;;    resolves the rest. Without -c, undefined prototypes become
;;    exit-255 stubs and main is required.
;;
;; file:write uses the C4KE RAM filesystem when present, so this also
;; works inside C4KE.
(begin
	(load "c4lc-lex.lisp")
	(load "c4lc-parse.lisp")
	(load "c4lc-gen.lisp")
	(load "c4r.lisp")
	(define Opt false)
	(define Obj false)
	(define Cisc false)        ;; -mcisc: emit c4mp-only fused opcodes (M12)
	(define Fuse false)
	(define Fpu false)         ;; -mfpu: floats as the FPU opcode, docs/c4-float.md
	(define Inline false)      ;; -minline: T3, docs/inline-small-functions.md
	(define InlRep false)      ;; -minline-why: T3's reasoning, per function
	(define Pp false)          ;; -P: preprocess internally (L9)
	(define Conf false)        ;; -conforming: C's literals (L10, 14.19)
	(define NoBuiltin false)   ;; -fno-builtin: the library table is plain names
	(define Pic false)         ;; -fpic: data through a per-task base (shared libraries)
	(define Lines false)       ;; -g: a source map (docs/c4-explorer.md, track S); -g0 none
	(define MsBf false)        ;; -mms-bitfields: MSVC's bit-field layout, as gcc's flag
	(define UChar false)       ;; -funsigned-char: plain char unsigned, as gcc's flag
	(define ShortEnums false)  ;; -fshort-enums: an enum as small as its values, as gcc's flag
	(define Lp64 false)        ;; -mlp64: int 4 bytes at 64 bits (plan-lp64, c4lc-design 14.45)
	(define Paths nil)
	(define PreDefs nil)
	(define Args argv)
	;; a flag joined to its argument, as cc users write -DNAME and -IDIR
	(define c4lc:joined? (lambda (a p) (if (> (length a) 2) (= (string:substr a 0 2) p) false)))
	(define c4lc:rest (lambda (a) (string:substr a 2 (- (length a) 2))))
	(define flags (lambda ()
		(if (empty? Args) nil
		(if (= (+ "" (head Args)) "-O")
			(begin (set! Opt true) (set! Args (tail Args)) (next flags))
		(if (= (+ "" (head Args)) "-c")
			(begin (set! Obj true) (set! Args (tail Args)) (next flags))
		;; -mcisc: emit LXI/SXI (and any future fused opcodes) for
		;; array-of-8-byte-element indexing instead of the generic
		;; IMM/PSH/SHL/ADD/LI-or-SI sequence. Only c4mp understands
		;; them -- c4m traps them as an illegal opcode (see c4mp.h) --
		;; so code compiled with this flag must be run under c4mp, not
		;; c4m. Off by default: this is why the flag exists at all,
		;; rather than emitting them unconditionally the way c4mp's
		;; own processor opcodes are (those are explicit function
		;; calls a program opts into; LXI/SXI would otherwise silently
		;; change every array access in every c4lc-compiled program).
		(if (= (+ "" (head Args)) "-mcisc")
			(begin (set! Cisc true) (set! Args (tail Args)) (next flags))
		;; -mfuse: run c4opt's fuse pass, which rewrites the two- and
		;; three-instruction sequences a third of the instructions real
		;; workloads execute are made of into single opcodes
		;; (docs/fused-opcodes.md). c4m, c4mp and oisc4 have them;
		;; PLAIN C4 DOES NOT, so an image built with this does not run
		;; under ./c4 or ./c4 c4l.c. Off by default for exactly that
		;; reason, and it implies -O since the pass lives in c4opt.
		(if (= (+ "" (head Args)) "-mfuse")
			(begin (set! Fuse true) (set! Opt true) (set! Args (tail Args)) (next flags))
		;; -mfpu: a float's operations are the FPU opcode where they stand,
		;; not calls to helpers that ask whether there is one
		;; (docs/c4-float.md). Such an image needs the FPU: where there is
		;; none, the opcode is illegal and the program stops there.
		(if (= (+ "" (head Args)) "-mfpu")
			(begin (set! Fpu true) (set! Args (tail Args)) (next flags))
		;; -minline: splice the body of a small leaf function into its
		;; call sites instead of calling it (docs/inline-small-functions.md).
		;; A call costs JSR, ENT, ADJ and LEV whatever is on the other
		;; side of it, and for a one-line accessor that is most of the
		;; cost of using one. Unlike -mfuse this needs no opcode the
		;; target lacks, so a -minline image runs anywhere its -O build
		;; would; it is off by default only because it is the one tree
		;; pass that moves code between functions. Implies -O.
		(if (= (+ "" (head Args)) "-minline")
			(begin (set! Inline true) (set! Opt true) (set! Args (tail Args)) (next flags))
		;; -minline-why: say what T3 decided about every function and
		;; why. The point of a heuristic pass is that its answer can be
		;; read rather than inferred, and "inlined 2" on a kernel is a
		;; question, not a result.
		(if (= (+ "" (head Args)) "-minline-why")
			(begin (set! Inline true) (set! InlRep true) (set! Opt true)
				   (set! Args (tail Args)) (next flags))
		;; -P runs c4lc's own preprocessor instead of expecting a
		;; source that gcc -E has already been through. -I adds an
		;; include directory, -D predefines a macro.
		;; -conforming: C's types for literals (14.19), gcc's value for
		;; 'ab', and a backslash-newline in a string is nothing. Off by
		;; default for the same reason -mcisc is: the c4cc differential
		;; battery compiles the SAME source with both compilers. The
		;; escapes are C's with or without it (14.20).
		(if (= (+ "" (head Args)) "-conforming")
			(begin (set! Conf true) (set! Args (tail Args)) (next flags))
		;; -fno-builtin: open, read, printf, malloc and the rest of
		;; c4cc's library table are ordinary names, called like any
		;; function, so a C library can define them (C4IX's libc). The
		;; __c4_* primitives stay builtins; __c4_opcode reaches the rest.
		(if (= (+ "" (head Args)) "-fno-builtin")
			(begin (set! NoBuiltin true) (set! Args (tail Args)) (next flags))
		;; -fpic: data references relative to a base the loader and the
		;; scheduler keep per task, so one copy of a shared library's
		;; code serves every task (gen:pic). Needs -c.
		(if (= (+ "" (head Args)) "-fpic")
			(begin (set! Pic true) (set! Args (tail Args)) (next flags))
		;; -g: the image carries a source map, rows saying which file and
		;; line each run of code came from, and the code is exactly what
		;; it is without (the map is a trailer after the symbols). -g0 is
		;; the default until every compiler makes maps (S6).
		(if (= (+ "" (head Args)) "-g")
			(begin (set! Lines true) (set! Args (tail Args)) (next flags))
		(if (= (+ "" (head Args)) "-g0")
			(begin (set! Lines false) (set! Args (tail Args)) (next flags))
		;; -mms-bitfields: bit-fields laid out as MSVC (and gcc
		;; -mms-bitfields) lay them out, and a long long or double in a
		;; struct aligned to 8 (c4lc-parse's p:msbf). Blood is built so.
		(if (= (+ "" (head Args)) "-mms-bitfields")
			(begin (set! MsBf true) (set! Args (tail Args)) (next flags))
		;; -funsigned-char: plain char is unsigned char, as Watcom's was
		;; and gcc's flag makes it (c4lc-parse's p:uchar). Blood is built so.
		(if (= (+ "" (head Args)) "-funsigned-char")
			(begin (set! UChar true) (set! Args (tail Args)) (next flags))
		;; -fshort-enums: an enum is the smallest integer type that holds
		;; its values, unsigned when none is negative, as Watcom's and gcc's
		;; flag make it (p:shortenums). Blood is built so.
		(if (= (+ "" (head Args)) "-fshort-enums")
			(begin (set! ShortEnums true) (set! Args (tail Args)) (next flags))
		;; -mlp64: the LP64 data model on a 64-bit target, int, unsigned,
		;; int32_t and float 4 bytes, long and pointers 8; -milp64 today's,
		;; int the word (the default). Either is ignored at 32 bits.
		(if (= (+ "" (head Args)) "-mlp64")
			(begin (set! Lp64 true) (set! Args (tail Args)) (next flags))
		(if (= (+ "" (head Args)) "-milp64")
			(begin (set! Lp64 false) (set! Args (tail Args)) (next flags))
		(if (= (+ "" (head Args)) "-P")
			(begin (set! Pp true) (set! Args (tail Args)) (next flags))
		(if (= (+ "" (head Args)) "-I")
			(begin
				(set! Pp true)
				(set! Paths (+ Paths (list (+ "" (index Args 1)))))
				(set! Args (tail (tail Args)))
				(next flags))
		(if (= (+ "" (head Args)) "-D")
			(begin
				(set! Pp true)
				(set! PreDefs (+ PreDefs (list (+ "" (index Args 1)))))
				(set! Args (tail (tail Args)))
				(next flags))
		;; -U NAME: NAME not defined, though a builtin or a -D before it
		;; defined it ("!NAME" in PreDefs, which keeps the flags' order:
		;; c4lc-pp.lisp pp:predefine)
		(if (= (+ "" (head Args)) "-U")
			(begin
				(set! Pp true)
				(set! PreDefs (+ PreDefs (list (+ "!" (index Args 1)))))
				(set! Args (tail (tail Args)))
				(next flags))
		;; -DNAME, -DNAME=VALUE, -UNAME and -IDIR, joined as cc users
		;; write them: the same as the spaced forms
		(if (c4lc:joined? (+ "" (head Args)) "-D")
			(begin
				(set! Pp true)
				(set! PreDefs (+ PreDefs (list (c4lc:rest (+ "" (head Args))))))
				(set! Args (tail Args))
				(next flags))
		(if (c4lc:joined? (+ "" (head Args)) "-U")
			(begin
				(set! Pp true)
				(set! PreDefs (+ PreDefs (list (+ "!" (c4lc:rest (+ "" (head Args)))))))
				(set! Args (tail Args))
				(next flags))
		(if (c4lc:joined? (+ "" (head Args)) "-I")
			(begin
				(set! Pp true)
				(set! Paths (+ Paths (list (c4lc:rest (+ "" (head Args))))))
				(set! Args (tail Args))
				(next flags))
		nil)))))))))))))))))))))))))))
	(flags)
	(if (< (length Args) 2) (error "usage: c4lc.lisp [-O] [-c] in.c out"))
	(define In (head Args))
	(define OutName (index Args 1))
	(set! lex:conforming Conf)
	;; -mlp64 at 64 bits: C's types for literals too (c4lc-design 14.46)
	(set! lex:cnums (if Conf true (if Lp64 (= (sys:wordsize) 8) false)))
	(set! gen:objmode Obj)
	(set! gen:cisc Cisc)
	(set! gen:fuse Fuse)
	(set! gen:fpu Fpu)
	(set! gen:nobuiltin NoBuiltin)
	(set! gen:pic Pic)
	(set! gen:opt Opt)
	;; files numbered always, so a message names its file (E1, C9); their
	;; sizes and CRCs only for -g's map
	(set! lex:locs true)
	(set! lex:srcmap Lines)
	(set! p:lines Lines)
	(set! p:msbf MsBf)
	(set! p:uchar UChar)
	(set! gen:uchar UChar)
	(set! p:shortenums ShortEnums)
	(set! p:lp64 Lp64)
	(set! gen:lp64 Lp64)
	(set! c4r:lp64 (if Lp64 (= (sys:wordsize) 8) false))
	;; what -mlp64 says to a header, as gcc says it for LP64
	(if (if Lp64 (= (sys:wordsize) 8) false)
		(set! PreDefs (+ PreDefs (list "__LP64__=1" "_LP64=1" "__c4_lp64__=1")))
		nil)
	(define Toks
		(if Pp
			(begin
				(load "c4lc-pp.lisp")
				(set! pp:paths Paths)
				(pp:predefines PreDefs)
				(pp:file In))
		(lex:file In)))
	(define Ast (parse:program Toks))
	(if Opt
		(begin
			;; L6 tree passes first (fold, dead branches, dead
			;; functions), then generate, then the peephole passes
			(load "c4lc-tree.lisp")
			(set! tree:objmode Obj)
			(set! tree:lp64 Lp64)
			(set! tree:inlining Inline)
			(set! tree:inlinereport InlRep)
			(set! Ast (tree:optimize Ast)))
		nil)
	(define M (gen:module Ast))
	;; it wanted a helper the parse left out, as only its headers said
	;; double or long long (c4lc-parse's parse:lean): again as before, the
	;; parser, the tree passes and the generator afresh, their switches
	;; set again (c4sc's body.h does the same)
	(if gen:needhelp
		(begin
			(load "c4lc-parse.lisp")
			(load "c4lc-gen.lisp")
			(set! parse:lean false)
			(set! gen:objmode Obj)
			(set! gen:cisc Cisc)
			(set! gen:fuse Fuse)
			(set! gen:fpu Fpu)
			(set! gen:nobuiltin NoBuiltin)
			(set! gen:pic Pic)
			(set! gen:opt Opt)
			(set! p:lines Lines)
			(set! p:msbf MsBf)
			(set! p:uchar UChar)
			(set! gen:uchar UChar)
			(set! p:shortenums ShortEnums)
			(set! p:lp64 Lp64)
			(set! gen:lp64 Lp64)
			(set! Ast (parse:program Toks))
			(if Opt
				(begin
					(load "c4lc-tree.lisp")
					(set! tree:objmode Obj)
					(set! tree:lp64 Lp64)
					(set! tree:inlining Inline)
					(set! tree:inlinereport InlRep)
					(set! Ast (tree:optimize Ast)))
				nil)
			(set! M (gen:module Ast)))
		nil)
	(if Opt
		(begin
			(load "c4opt.lisp")
			;; after the load, because that is where opt:fuse-on is
			;; defined
			(set! opt:fuse-on Fuse)
			(set! M (c4opt:optimize M)))
		nil)
	;; Format v3 for both objects and whole-program images: uninitialized
	;; globals are segregated to BSS (gen:bssextra), which occupies no
	;; image bytes and is zero-filled at load. c4rlink accumulates each
	;; object's MEMSZ when merging, so objects carry it too.
	(set! c4r:v3 true)
	(set! c4r:bss-extra gen:bssextra)
	(set! c4r:bss-size gen:bsssize)
	(if Lines (set! c4r:srcfiles lex:files) nil)
	(define Out (c4r:encode M))
	(set! c4r:bss-extra 0)
	(set! c4r:bss-size 0)
	(set! c4r:srcfiles (list))
	(set! c4r:svars (list))
	(set! c4r:prio "")
	(if (file:write OutName Out)
		(print ";; c4lc:" In "-" (length Out) "bytes -" OutName)
		(error "c4lc: write failed")))
