;; c4lc-pp.lisp -- the preprocessor (L9)
;;
;; Removes the last host-toolchain dependency from the pipeline. Until
;; now every source went through `gcc -E` before c4lc saw it, which
;; meant c4lc could not compile anything inside the OS it targets --
;; C4KE has no gcc. This module does the job in c4sp instead.
;;
;; It works on TOKENS, not text, which is the only way macro
;; expansion is correct: the lexer (in lex:pp mode) hands back '#' as
;; a Hash token, splices backslash-newlines, and returns a <header>
;; name as one Str token. A directive runs from a Hash to the end of
;; its LINE, which is why the splicing matters.
;;
;; Supported: #include ("..." beside the including file, then along -I;
;; <...> along -I only),
;; #define (object-like and function-like), #undef, #ifdef, #ifndef,
;; #if / #elif / #else / #endif with constant expressions, and the
;; `# 123 "file"` line markers gcc -E emits (skipped, so this can
;; consume already-preprocessed sources too).
;;
;; Stringize (#param) and paste (##) are supported too (since
;; 2026-08-04), including the two-level STR/XSTR idiom: an argument is
;; macro-expanded before substitution except as an operand of # or ##.
;; Paste splices the two spellings and re-lexes the result (pp:paste).
;;
;; Variadic macros (M7b, 2026-10-20): `...` is the parameter
;; __VA_ARGS__, GNU `name...` names it, and GNU `, ## __VA_ARGS__` drops
;; the comma when the variable part is empty. A macro is painted blue
;; while its own expansion is rescanned (an EndMac marker closes it), so
;; a self-referential #define stands for itself instead of looping, and a
;; function-like name with no '(' after it is just that name. Both are
;; c4fc's rules (src/c4fc/pp.f), which c4lc now shares.

(begin

(define pp:macros (table:new)) ;; NAME -> (NAME PARAMS BODY VARIADIC), PARAMS false = object-like
(define pp:busy nil)        ;; names of macros whose expansion is being rescanned
(define pp:vaname false)    ;; the variadic parameter of the macro pp:subst is filling
(define pp:paths nil)       ;; -I directories, searched in order
(define pp:depth 0)         ;; include nesting, guards runaway recursion
(define pp:curdir "")       ;; directory of the file being read, with its '/'
(define pp:curfile "")      ;; ... and its name, for __FILE__
;; ... and whether it is a system header (reached by an <...> include, or
;; from one): their file numbers go in the lexer's lex:sysfiles
(define pp:cursys false)
;; ... and the -I directories after the one it was found in, where an
;; #include_next in it looks: (list DIRS), DIRS maybe nil; false when it
;; was not found through the -I list (the file compiled, a "..." beside
;; its includer, an absolute name). pp:resolve leaves a found file's in
;; pp:lastnext.
(define pp:curnext false)
(define pp:lastnext false)
(define pp:MAXDEPTH 24)
(define pp:MAXEXPAND 64)    ;; rescan limit per token position

;; with the place of the directive or the macro being read (E1, C9), as
;; c4lc-parse's p:die gives a token's
(define pp:at 0)
(define pp:die (lambda (m)
	(begin
		(define f (lex:file-of pp:at))
		(error (+ "c4lc: preprocessor: "
			(if (if (> pp:at 0) (< f (length lex:files)) false)
				(+ (head (index lex:files f)) ":" (lex:line-of pp:at) ": ") "")
			m)))))

;; ---- small list helpers (same style as the rest of c4lc) ----

(define pp:cons (lambda (x l) (+ (list x) l)))
;; Is any level of the conditional stack skipping? Used by #else and
;; #elif to ask about their ENCLOSING levels, which is the difference
;; between "this branch was not taken" and "none of this is being read
;; at all". A level is false (reading), true (skipping, and no arm of
;; this #if has been taken yet) or 'Done (skipping for good: an arm was
;; taken, or an enclosing level is dead).
(define pp:any-skip? (lambda (l)
	(if (empty? l) false (if (head l) true (next pp:any-skip? (tail l))))))
(define pp:rev (lambda (l acc)
	(if (empty? l) acc (next pp:rev (tail l) (pp:cons (head l) acc)))))
(define pp:reverse (lambda (l) (pp:rev l nil)))
(define pp:append (lambda (a b)
	(if (empty? a) b (pp:append/2 (pp:reverse a) b))))
(define pp:append/2 (lambda (ra b)
	(if (empty? ra) b (next pp:append/2 (tail ra) (pp:cons (head ra) b)))))

(define pp:kind (lambda (t) (head t)))
(define pp:val (lambda (t) (head (tail t))))
(define pp:line (lambda (t) (head (tail (tail t)))))
;; The lexer's FLAGS (c4lc-lex.lisp, lex:emit): 1 = '(' touches the
;; identifier, or the Str is a <header>; 2 = white space before it. A
;; token the preprocessor makes itself has none.
(define pp:flag? (lambda (t b)
	(if (> (length t) 3) (= (bit:and (index t 3) b) b) false)))

;; ---- the macro table ----

;; The macros are a table: (pp:find NAME pp:macros) is NAME's
;; (NAME PARAMS BODY VARIADIC), or false
(define pp:find (lambda (n l) (table:get l n)))

(define pp:defined? (lambda (n) (if (pp:find n pp:macros) true false)))

(define pp:define! (lambda (n params body var)
	(begin
		(table:set! pp:macros n (list n params body var)))))

;; ---- blue paint ----
;;
;; pp:apply sets a macro busy and puts an EndMac marker after its
;; expansion; while busy, its name is not expanded again. The marker
;; surfacing in the walk means the expansion has been rescanned.
(define pp:busy? (lambda (n) (pp:busy?/2 n pp:busy)))
(define pp:busy?/2 (lambda (n l)
	(if (empty? l) false (if (= (head l) n) true (next pp:busy?/2 n (tail l))))))
(define pp:unbusy! (lambda (n) (set! pp:busy (pp:unbusy/2 n pp:busy nil))))
(define pp:unbusy/2 (lambda (n l acc)
	(if (empty? l) (pp:reverse acc)
	(if (= (head l) n) (pp:append (pp:reverse acc) (tail l))
	(next pp:unbusy/2 n (tail l) (pp:cons (head l) acc))))))
(define pp:endmac? (lambda (t) (= (pp:kind t) 'EndMac)))
;; retire the markers at the front of a stream, as c4fc's PP-SETTLE does
(define pp:settle (lambda (toks)
	(if (empty? toks) toks
	(if (pp:endmac? (head toks))
		(begin (pp:unbusy! (pp:val (head toks))) (next pp:settle (tail toks)))
	toks))))
;; EXPANSION of macro NAME, painted: NAME is busy until the marker
(define pp:painted (lambda (name expansion rest)
	(begin
		(set! pp:busy (pp:cons name pp:busy))
		(list (pp:append expansion (list (list 'EndMac name -1))) rest))))
;; A name met while its macro is busy is painted for good (C99 6.10.3.4p2,
;; gcc's NO_EXPAND): flag 4 on the token. Without it, a name that went
;; through an argument came out plain once the argument's own markers
;; had surfaced, and the rescan of the macro it was an argument of
;; expanded it again -- ping.c's `#define hostname (G.hostname)`, G a
;; macro too, in xhost2sockaddr(hostname, 0). c4fc's ADJ-BLUE.
(define pp:blue? (lambda (t) (pp:flag? t 4)))
;; A function-like macro's name with no argument list after it stands for
;; itself (pp:apply): it goes out once as it is, flag 8, neither busy nor
;; painted, so a rescan that later finds a ( after it -- AP(F1, a) with
;; #define AP(f,v) f(v), Doom's sha1.c R(...,F1,...) -- expands it. It
;; used to be made busy and met again, which the paint above made
;; permanent. c4fc's (APPLY) emits the name the same way.
(define pp:once? (lambda (t) (pp:flag? t 8)))
(define pp:plain (lambda (t) (list (pp:kind t) (pp:val t) (pp:line t))))
(define pp:blue (lambda (t)
	(if (> (length t) 3)
		(+ (list (pp:kind t) (pp:val t) (pp:line t) (bit:or (index t 3) 4))
			(tail (tail (tail (tail t)))))
		(list (pp:kind t) (pp:val t) (pp:line t) 4))))

(define pp:undef! (lambda (n) (table:del! pp:macros n)))

;; ---- splitting a directive off the front of the stream ----
;;
;; A directive is every token sharing the Hash's line. Returns
;; (DIRECTIVE-TOKENS REST).
;;
;; With Stop true it ALSO stops at the next Hash, and that is not a
;; nicety. #include splices the included file's tokens in front of the
;; rest, and those carry THEIR file's line numbers, so after a splice the
;; numbers in the stream stop increasing -- they restart. A header whose
;; last line is a directive (`#endif`: every guarded header there is),
;; included from line N of a file whose line N is itself a directive,
;; shares a line number that means nothing. Without the stop the `#endif`
;; swallowed the next `#include` as part of its own line and THE HEADER
;; WAS SILENTLY NEVER INCLUDED -- no error, just missing declarations and
;; an "undefined identifier" from codegen a long way away.
;;
;; Stop is false for #define alone, whose body is the one place a '#' can
;; legitimately appear (stringize, `#define STR(x) #x`, and `##` paste).
;; So a header whose last line is a #define can still swallow what
;; follows it; a header whose last line is #endif -- which is all of
;; them -- cannot. Pinned by c4lc_ppinc.c in test-c4lc.
(define pp:takeline (lambda (toks ln acc stop)
	(if (empty? toks) (list (pp:reverse acc) toks)
	(if (= (pp:kind (head toks)) 'Eof) (list (pp:reverse acc) toks)
	(if (if stop (= (pp:kind (head toks)) 'Hash) false) (list (pp:reverse acc) toks)
	(if (= (pp:line (head toks)) ln)
		(next pp:takeline (tail toks) ln (pp:cons (head toks) acc) stop)
	(list (pp:reverse acc) toks)))))))

;; ---- #define ----
;;
;; Function-like only when the '(' touches the name -- "#define A (x)"
;; defines A as the token sequence "(x)", which is why the lexer's
;; line numbers alone are not enough and c4cc gets this wrong. We
;; approximate the standard rule by requiring the paren to be the very
;; next token, which is true whenever there is no space.
(define pp:dodefine (lambda (d)
	(begin
		(if (empty? d) (pp:die "#define needs a name") nil)
		(define nt (head d))
		(if (= (pp:kind nt) 'Id) nil (pp:die "#define needs a name"))
		(define n (pp:val nt))
		(define rest (tail d))
		;; function-like only when the paren touched the name (the
		;; lexer's fourth field), never merely followed it
		(if (pp:flag? nt 1)
			(begin
				(define pr (pp:params (tail rest) nil))
				(pp:define! n (head pr) (head (tail pr)) (head (tail (tail pr)))))
			(pp:define! n false rest false)))))

;; parameter list after '('; returns (PARAMS BODY VARIADIC). `...` lexes
;; as three Dots. On its own it is the parameter __VA_ARGS__; after a
;; name (GNU `args...`) it makes that name the variable part. Either way
;; it must be last.
(define pp:params (lambda (toks acc)
	(if (empty? toks) (pp:die "unterminated macro parameter list")
	(begin
		(define k (pp:kind (head toks)))
		(if (= k 'Rparen)
			(list (pp:reverse acc) (tail toks) false)
		(if (= k 'Comma)
			(next pp:params (tail toks) acc)
		(if (pp:ellipsis? toks)
			(pp:params/va (tail (tail (tail toks))) (pp:cons "__VA_ARGS__" acc))
		(if (= k 'Id)
			(if (pp:ellipsis? (tail toks))
				(pp:params/va (tail (tail (tail (tail toks)))) (pp:cons (pp:val (head toks)) acc))
			(next pp:params (tail toks) (pp:cons (pp:val (head toks)) acc)))
		(pp:die "bad macro parameter")))))))))
(define pp:ellipsis? (lambda (toks)
	(if (empty? toks) false
	(if (= (pp:kind (head toks)) 'Dot)
		(if (empty? (tail toks)) false
		(if (= (pp:kind (head (tail toks))) 'Dot)
			(if (empty? (tail (tail toks))) false
				(= (pp:kind (head (tail (tail toks)))) 'Dot))
		false))
	false))))
(define pp:params/va (lambda (toks acc)
	(if (if (empty? toks) false (= (pp:kind (head toks)) 'Rparen))
		(list (pp:reverse acc) (tail toks) true)
	(pp:die "... must end the macro parameter list"))))

;; ---- #include ----

;; "src/c4ix/sys.c" -> "src/c4ix/"; "x.c" -> ""
(define pp:dirname (lambda (p) (pp:dirname/2 p (- (length p) 1))))
(define pp:dirname/2 (lambda (p i)
	(if (< i 0) ""
	(if (= (string:byte p i) 47) (string:substr p 0 (+ i 1))
	(next pp:dirname/2 p (- i 1))))))

(define pp:trypaths (lambda (name paths)
	(if (empty? paths) false
	(begin
		(define full (+ (+ (head paths) "/") name))
		(if (file:exists (file:path full)) full
		(next pp:trypaths name (tail paths)))))))
;; ... and where it was found: (FULL (list REST)), REST the directories
;; after its own; false when no directory has it
(define pp:findpath (lambda (name paths)
	(if (empty? paths) false
	(begin
		(define full (+ (+ (head paths) "/") name))
		(if (file:exists (file:path full)) (list full (list (tail paths)))
		(next pp:findpath name (tail paths)))))))

;; Where an #include finds its file, in c4fc's order (PP-RESOLVE):
;; an absolute name as it is; a "..." name beside the including file
;; first; then the -I list. ANGLE is the <...> form, which skips the
;; including file's directory.
;;
;; Last, the working directory. c4fc never looks there, but c4lc always
;; did, and FIRST: so "x.h" from src/c4ix/sys.c found ./x.h before
;; src/c4ix/x.h. Last it can only rescue a name nothing else finds.
;;
;; ANGLE 'Next is #include_next (gcc's): the -I directories after the one
;; the file it is in was found in, so a header can wrap the one of the
;; same name it hides (bsd-games' include/stdio.h, gnulib's). In a file
;; not found through the -I list, the whole list, as <...>, as gcc's.
(define pp:resolve (lambda (name angle)
	(if (= angle 'Next)
		(if pp:curnext
			(begin
				(define n (pp:findpath name (head pp:curnext)))
				(if n (begin (set! pp:lastnext (head (tail n))) (head n))
					(pp:die (+ "cannot find include_next: " name))))
			(pp:resolve name true))
	(begin
		(set! pp:lastnext false)
		(define local (if angle false (+ pp:curdir name)))
		(if (if (> (length name) 0) (= (string:byte name 0) 47) false)
			(if (file:exists (file:path name)) name
				(pp:die (+ "cannot find include: " name)))
		(if (if local (file:exists (file:path local)) false) local
		(begin
			(define p (pp:findpath name pp:paths))
			(if p (begin (set! pp:lastnext (head (tail p))) (head p))
			(if (file:exists (file:path name)) name
			(pp:die (+ "cannot find include: " name)))))))))))

;; Lex a file and splice its tokens (minus the trailing Eof) in front
;; of what is left, so the result is preprocessed by the same walk.
;;
;; Two PPDir markers bracket them: the included file's directory before
;; and the includer's after, so pp:go knows which file it is reading when
;; it reaches a nested "..." include. Their line, -1, is no real line, so
;; a directive's pp:takeline always stops at one -- which also ends a
;; header's last directive at the end of the header.
;;
;; A header read once is not lexed again while its guard is defined:
;; GCC's multiple-include optimisation. When a file's tokens are all one
;; #ifndef G ... #endif, its text and G go in pp:guards; a later #include
;; of the same text, with G defined then, would give nothing, and is
;; skipped. Keyed by the text, not the path, so sys/../libc.h is libc.h
;; and no link can fool it. The file is still read (file:read) and
;; numbered (lex:fileno) as lex:file does, so messages and -g's source map
;; are as they were. C4IX's headers are stubs that include libc.h, 36 KB:
;; a check of configure's read it ten times
;; (compiler-speed-investigation.md).
(define pp:guards nil)       ;; (SRC G): a header read, its tokens one #ifndef G
(define pp:guardof (lambda (src l)
	(if (empty? l) false
	(if (= (head (head l)) src) (head (tail (head l)))
	(next pp:guardof src (tail l))))))
;; G where TOKS, a file's to its Eof, are one #ifndef G ... #endif with
;; nothing after; false otherwise. A directive's # is the first token on
;; its line: one on the line before it is a stringizing # in a #define.
(define pp:guard (lambda (toks)
	(if (if (empty? toks) true (empty? (tail toks))) false
	(if (not (= (pp:kind (head toks)) 'Hash)) false
	(if (not (= (pp:val (head (tail toks))) "ifndef")) false
	(if (empty? (tail (tail toks))) false
	(if (not (= (pp:kind (head (tail (tail toks)))) 'Id)) false
	(pp:guardwalk toks -2 0 (pp:val (head (tail (tail toks))))))))))))
(define pp:guardwalk (lambda (toks prev d g)
	(if (empty? toks) false
	(if (= (pp:kind (head toks)) 'Eof) false
	(begin
		(define t (head toks))
		(if (if (= (pp:kind t) 'Hash) (if (= (pp:line t) prev) false (not (empty? (tail toks)))) false)
			(begin
				(define v (pp:val (head (tail toks))))
				(if (if (= v "if") true (if (= v "ifdef") true (= v "ifndef")))
					(next pp:guardwalk (tail toks) (pp:line t) (+ d 1) g)
				;; an #else or #elif of the guard's own would be kept
				(if (if (= d 1) (if (= v "else") true (= v "elif")) false) false
				(if (= v "endif")
					(if (= d 1) (pp:guardend (tail (tail toks)) (pp:line t) g)
					(next pp:guardwalk (tail toks) (pp:line t) (- d 1) g))
				;; any other directive at the top, outside the #ifndef
				(if (= d 0) false
				(next pp:guardwalk (tail toks) (pp:line t) d g))))))
		(next pp:guardwalk (tail toks) (pp:line t) d g)))))))
;; after the #endif that closes the guard: nothing more, but the rest of
;; its own line
(define pp:guardend (lambda (toks line g)
	(if (empty? toks) g
	(if (= (pp:kind (head toks)) 'Eof) g
	(if (= (pp:line (head toks)) line) (next pp:guardend (tail toks) line g)
	false)))))
(define pp:include (lambda (name angle rest)
	(begin
		(if (> pp:depth pp:MAXDEPTH) (pp:die "#include nested too deeply") nil)
		(define path (pp:resolve name angle))
		(define nxt pp:lastnext)
		(define src (file:read (file:path path)))
		(define g (pp:guardof src pp:guards))
		(define sys (if angle true pp:cursys))
		(define fno (if lex:locs (lex:fileno (+ "" path) src) -1))
		(if (if sys (>= fno 0) false) (set! lex:sysfiles (pp:cons fno lex:sysfiles)) nil)
		(if (if g (pp:defined? g) false)
			rest
		(begin
			(set! pp:depth (+ pp:depth 1))
			(define toks (lex:string-at src (if lex:locs (* lex:LOCF fno) 0)))
			(set! pp:depth (- pp:depth 1))
			(if g nil
				(begin
					(define gg (pp:guard toks))
					(if gg (set! pp:guards (pp:cons (list src gg) pp:guards)) nil)))
			(pp:cons (list 'PPDir (pp:dirname path) -1 path sys nxt)
				(pp:append (pp:dropeof toks nil)
					(pp:cons (list 'PPDir pp:curdir -1 pp:curfile pp:cursys pp:curnext) rest))))))))

;; __LINE__ and __FILE__ (M7b), unless a #define has taken the names: the
;; token's line, and the name the file was opened by -- c4fc's PP-BUILTIN
(define pp:builtin (lambda (t)
	(if (= (pp:val t) "__LINE__") (list 'Num (lex:line-of (pp:line t)) (pp:line t))
	(if (= (pp:val t) "__FILE__") (list 'Str pp:curfile (pp:line t))
	t))))

(define pp:dropeof (lambda (toks acc)
	(if (empty? toks) (pp:reverse acc)
	(if (= (pp:kind (head toks)) 'Eof) (pp:reverse acc)
	(next pp:dropeof (tail toks) (pp:cons (head toks) acc))))))

;; ---- constant expressions for #if ----
;;
;; C's grammar for #if (6.10.1): defined(X) and defined X, integer and
;; character constants, macros (expanded first), the unary operators
;; ! ~ - +, the binary ones with C's precedence, and ?:. An identifier
;; that is not a macro is 0, as the standard says.
;;
;; Every value is an intmax_t or a uintmax_t -- 64 bits, whatever the
;; word -- as the list (U L0 L1 L2 L3): U 1 for unsigned, then its four
;; 16-bit limbs, low first, each 0 to 65535, which a 32-bit word carries
;; and adds without overflow. An operator with an unsigned operand works
;; unsigned (C's usual conversions); a literal is unsigned with a u, or
;; when its value is past INTMAX_MAX. A literal is read again from its
;; spelling, so its value is all of its 64 bits, ll or not. c4fc's #if
;; is the same (pp.f). (docs/busybox-port.md section 9)

;; The values and their arithmetic are c4lc-lex.lisp's (w64:), which the
;; parser's constants use too at 32 bits (E1).

(define pp:etoks nil)
;; above 0 in an arm that && || or ?: has decided is not evaluated,
;; where a division by zero is no error
(define pp:eskip 0)

(define pp:epeek (lambda ()
	(if (empty? pp:etoks) 'Eof (pp:kind (head pp:etoks)))))
(define pp:enext (lambda ()
	(begin
		(define t (head pp:etoks))
		(set! pp:etoks (tail pp:etoks))
		t)))

;; x / y, or x % y with M: C's, which truncate toward 0 and give the
;; remainder the sign of x
(define pp:idiv (lambda (x y m)
	(if (w64:inz? y)
		(if (= 1 (w64:iu2 x y))
			(w64:iwith 1 (index (w64:iudiv x y) (if m 1 0)))
		(begin
			(define xn (w64:ineg? x))
			(define yn (w64:ineg? y))
			(define qr (w64:iudiv (if xn (w64:ineg x) x) (if yn (w64:ineg y) y)))
			(if m
				(w64:iwith 0 (if xn (w64:ineg (index qr 1)) (index qr 1)))
				(w64:iwith 0 (if (if xn (not yn) yn) (w64:ineg (head qr)) (head qr))))))
	(if (> pp:eskip 0) w64:izero (pp:die "#if: division by zero")))))

;; -- literals --
;; a digit's value in BASE, or -1
(define pp:idig (lambda (c base)
	(begin
		(define v (lex:hexval c))
		(if (if (>= v 0) (< v base) false) v -1))))
;; is there a u or U in S from I on
(define pp:iusfx? (lambda (s i)
	(if (>= i (length s)) false
	(if (if (= 117 (string:byte s i)) true (= 85 (string:byte s i))) true
	(next pp:iusfx? s (+ i 1))))))
;; a number spelled S: its digits in its base, mod 2^64, then its suffix
(define pp:inum (lambda (s)
	(begin
		(define hex (if (> (length s) 1)
			(if (= 48 (string:byte s 0))
				(if (= 120 (string:byte s 1)) true (= 88 (string:byte s 1)))
				false)
			false))
		(pp:inum/2 s (if hex 2 0) (if hex 16 (if (= 48 (string:byte s 0)) 8 10)) 0 0 0 0))))
(define pp:inum/2 (lambda (s i base a b c d)
	(begin
		(define v (if (< i (length s)) (pp:idig (string:byte s i) base) -1))
		(if (< v 0)
			(w64:iv (if (pp:iusfx? s i) 1 (if (>= d 32768) 1 0)) a b c d)
		(begin
			(define x0 (+ (* a base) v))
			(define x1 (+ (* b base) (bit:shr x0 16)))
			(define x2 (+ (* c base) (bit:shr x1 16)))
			(define x3 (+ (* d base) (bit:shr x2 16)))
			(next pp:inum/2 s (+ i 1) base
				(bit:and x0 65535) (bit:and x1 65535) (bit:and x2 65535) (bit:and x3 65535)))))))
(define pp:numk? (lambda (k)
	(if (= k 'Num) true (if (= k 'NumL) true (if (= k 'NumU) true (if (= k 'NumUL) true
		(if (= k 'NumLL) true (= k 'NumULL))))))))
;; a number token: read again from its spelling; a character constant
;; (spelled with its quotes) is its value, an int
(define pp:enum (lambda (t)
	(begin
		(define s (pp:spell t))
		(if (if (> (length s) 0) (lex:digit? (string:byte s 0)) false)
			(pp:inum s)
			(w64:iword (pp:val t) 0)))))

;; -- the grammar --
;; defined(X) or defined X
(define pp:edefined (lambda ()
	(begin
		(define paren (= (pp:epeek) 'Lparen))
		(if paren (pp:enext) nil)
		(define t (pp:enext))
		(if paren (if (= (pp:epeek) 'Rparen) (pp:enext) nil) nil)
		(w64:ibool (pp:defined? (pp:val t))))))

(define pp:eprimary (lambda ()
	(begin
		(define k (pp:epeek))
		(if (pp:numk? k) (pp:enum (pp:enext))
		(if (= k 'PpNum) (pp:die (+ "#if: not a number: " (pp:val (pp:enext))))
		(if (= k 'Lparen)
			(begin
				(pp:enext)
				(define v (pp:econd))
				(if (= (pp:epeek) 'Rparen) (pp:enext) nil)
				v)
		(if (= k 'Id)
			(begin
				(define t (pp:enext))
				;; any surviving identifier is an undefined macro: 0
				(if (= (pp:val t) "defined") (pp:edefined) w64:izero))
		w64:izero)))))))

(define pp:eunary (lambda ()
	(begin
		(define k (pp:epeek))
		(if (= k 'Not) (begin (pp:enext) (w64:ibool (not (w64:inz? (pp:eunary)))))
		(if (= k 'Tilde) (begin (pp:enext) (w64:inot (pp:eunary)))
		(if (= k 'Sub) (begin (pp:enext) (w64:ineg (pp:eunary)))
		(if (= k 'Add) (begin (pp:enext) (pp:eunary))
		(pp:eprimary))))))))

;; a binary operator's precedence, || the loosest at 1; 0 for none
(define pp:eprec (lambda (k)
	(if (= k 'Lor) 1
	(if (= k 'Lan) 2
	(if (= k 'Or) 3
	(if (= k 'Xor) 4
	(if (= k 'And) 5
	(if (if (= k 'Eq) true (= k 'Ne)) 6
	(if (if (= k 'Lt) true (if (= k 'Gt) true (if (= k 'Le) true (= k 'Ge)))) 7
	(if (if (= k 'Shl) true (= k 'Shr)) 8
	(if (if (= k 'Add) true (= k 'Sub)) 9
	(if (if (= k 'Mul) true (if (= k 'Div) true (= k 'Mod))) 10
	0))))))))))))
(define pp:eop (lambda (k l r)
	(if (= k 'Lor) (w64:ibool (if (w64:inz? l) true (w64:inz? r)))
	(if (= k 'Lan) (w64:ibool (if (w64:inz? l) (w64:inz? r) false))
	(if (= k 'Or) (w64:ior l r)
	(if (= k 'Xor) (w64:ixor l r)
	(if (= k 'And) (w64:iand l r)
	(if (= k 'Eq) (w64:ibool (= 0 (w64:icmp l r)))
	(if (= k 'Ne) (w64:ibool (!= 0 (w64:icmp l r)))
	(if (= k 'Lt) (w64:ibool (< (w64:icmp l r) 0))
	(if (= k 'Gt) (w64:ibool (> (w64:icmp l r) 0))
	(if (= k 'Le) (w64:ibool (<= (w64:icmp l r) 0))
	(if (= k 'Ge) (w64:ibool (>= (w64:icmp l r) 0))
	;; a shift has its left operand's type
	(if (= k 'Shl) (w64:ishl l (w64:icount r))
	(if (= k 'Shr) (w64:ishr l (w64:icount r) (if (w64:ineg? l) 32768 0))
	(if (= k 'Add) (w64:iadd l r)
	(if (= k 'Sub) (w64:isub l r)
	(if (= k 'Mul) (w64:imul l r)
	(if (= k 'Div) (pp:idiv l r false)
	(pp:idiv l r true))))))))))))))))))))
;; operators of precedence MP or tighter, left to right; the right of
;; && and || not evaluated where the left has decided
(define pp:ebin (lambda (mp) (pp:ebin/2 mp (pp:eunary))))
(define pp:ebin/2 (lambda (mp l)
	(begin
		(define k (pp:epeek))
		(define p (pp:eprec k))
		(if (if (> p 0) (>= p mp) false)
			(begin
				(pp:enext)
				(define skip (if (= k 'Lan) (not (w64:inz? l)) (if (= k 'Lor) (w64:inz? l) false)))
				(if skip (set! pp:eskip (+ pp:eskip 1)) nil)
				(define r (pp:ebin (+ p 1)))
				(if skip (set! pp:eskip (- pp:eskip 1)) nil)
				(next pp:ebin/2 mp (pp:eop k l r)))
		l))))
;; c ? a : b, unsigned if either arm is
(define pp:econd (lambda ()
	(begin
		(define c (pp:ebin 1))
		(if (= (pp:epeek) 'Cond)
			(begin
				(pp:enext)
				(define t (w64:inz? c))
				(if t nil (set! pp:eskip (+ pp:eskip 1)))
				(define a (pp:econd))
				(if t nil (set! pp:eskip (- pp:eskip 1)))
				(if (= (pp:epeek) 'Colon) (pp:enext) nil)
				(if t (set! pp:eskip (+ pp:eskip 1)) nil)
				(define b (pp:econd))
				(if t (set! pp:eskip (- pp:eskip 1)) nil)
				(w64:iwith (w64:iu2 a b) (if t a b)))
		c))))

;; Evaluate a directive's tokens: expand macros first (so `#if FOO`
;; sees FOO's body), then parse. Returns true/false.
(define pp:evalif (lambda (toks)
	(begin
		(set! pp:etoks (pp:expandall toks nil))
		(set! pp:eskip 0)
		(w64:inz? (pp:econd)))))


;; ---- macro expansion ----

;; Is the token being expanded the operand of `defined`? ACC holds what
;; came before it, nearest first: `defined X` or `defined ( X`. Only the
;; first was checked, so `#if defined(X)` expanded X before asking, and
;; with `#define X 1` it asked whether `1` was defined: always false.
(define pp:after-defined? (lambda (acc)
	(if (empty? acc) false
	(if (= (pp:val (head acc)) "defined") true
	(if (= (pp:kind (head acc)) 'Lparen)
		(if (empty? (tail acc)) false (= (pp:val (head (tail acc))) "defined"))
	false)))))

;; Expand every macro in a token list (used for #if lines, where
;; there is no surrounding stream to push back onto).
(define pp:expandall (lambda (toks acc)
	(if (empty? toks) (pp:reverse acc)
	(begin
		(define t (head toks))
		(if (pp:endmac? t)
			(begin (pp:unbusy! (pp:val t)) (next pp:expandall (tail toks) acc))
		(if (= (pp:kind t) 'Id)
			(begin
				(define m (pp:find (pp:val t) pp:macros))
				;; `defined X` must not expand X
				(if (if m (= (pp:val t) "defined") false) (set! m false) nil)
				(if (pp:after-defined? acc) (set! m false) nil)
				(if (pp:blue? t) (set! m false) nil)
				(define once (pp:once? t))
				(if once (set! m false) nil)
				(define bz (if m (pp:busy? (pp:val t)) false))
				(if bz (set! m false) nil)
				(if m
					(begin
						(define r (pp:apply m (tail toks) (pp:line t)))
						(next pp:expandall (pp:append (head r) (head (tail r))) acc))
				(next pp:expandall (tail toks) (pp:cons (if once (pp:plain t) (if bz (pp:blue t) (pp:builtin t))) acc))))
		(next pp:expandall (tail toks) (pp:cons t acc))))))))

;; Apply macro M at the head of REST. Returns (EXPANSION REMAINDER),
;; the expansion painted (pp:painted) so its rescan cannot expand M.
(define pp:apply (lambda (m rest ln)
	(begin
		(define params (head (tail m)))
		(define body (head (tail (tail m))))
		(define var (index m 3))
		;; false = object-like. An empty LIST is a function-like macro
		;; with no parameters -- "#define f() 0" is legal C, and
		;; treating it as object-like expanded f() to the body with a
		;; stray "()" left behind after it.
		(if (= params false)
			(pp:painted (head m) (pp:reline body ln) rest)
		(begin
			;; function-like: only expands when an argument list
			;; follows, otherwise the name stands for itself (painted,
			;; so the rescan leaves it alone). This used to be an error.
			(define rest2 (pp:settle rest))
			(if (if (empty? rest2) true (if (= (pp:kind (head rest2)) 'Lparen) false true))
				(list (list (list 'Id (head m) ln 8)) rest2)
			(begin
				;; a variadic macro's arguments stop splitting at commas
				;; once the named parameters are filled
				(define lim (if var (- (length params) 1) -1))
				(define ar (pp:args (tail rest2) nil nil 0 lim))
				(define args (head ar))
				(define after (head (tail ar)))
				;; Arguments are macro-expanded BEFORE substitution --
				;; except as operands of # or ##, which see them raw.
				;; That distinction is the whole reason XSTR(V) gives
				;; the value of V while STR(V) gives "V".
				(define eargs (pp:expandargs args nil))
				(set! pp:vaname (if var (pp:lastof/2 params) false))
				(define ex (pp:subst body params args eargs nil))
				(set! pp:vaname false)
				(pp:painted (head m) (pp:reline ex ln) after))))))))

(define pp:expandargs (lambda (args acc)
	(if (empty? args) (pp:reverse acc)
	(next pp:expandargs (tail args)
		(pp:cons (pp:expandall (head args) nil) acc)))))

;; Collect comma-separated arguments up to the matching ')'.
;; Returns (ARGS REST); each arg is a token list. LIM, when not -1, is
;; how many arguments split off at commas before the rest is one (the
;; variable part). A marker met on the way is retired, not collected.
(define pp:args (lambda (toks cur acc d lim)
	(if (empty? toks) (pp:die "unterminated macro arguments")
	(begin
		(define t (head toks))
		(define k (pp:kind t))
		(if (pp:endmac? t)
			(begin (pp:unbusy! (pp:val t)) (next pp:args (tail toks) cur acc d lim))
		(if (if (= k 'Rparen) (= d 0) false)
			(list (pp:reverse (pp:cons (pp:reverse cur) acc)) (tail toks))
		(if (if (= k 'Comma) (if (= d 0) (if (= lim -1) true (< (length acc) lim)) false) false)
			(next pp:args (tail toks) nil (pp:cons (pp:reverse cur) acc) d lim)
		(next pp:args (tail toks) (pp:cons t cur) acc
			(if (= k 'Lparen) (+ d 1) (if (= k 'Rparen) (- d 1) d)) lim))))))))

;; ---- spelling tokens back into text ----
;;
;; Needed by stringize and paste, and by nothing else. Identifiers
;; and numbers are what those operators are actually used on; the
;; punctuation table covers the rest of what can plausibly appear
;; inside a macro argument. Every kind lex:op makes, by the lexer's names
;; (c4fc's SPELL rows): `[` is Brak, and was Lbrak here, so #x of a[i]
;; spelled "ai]" -- in 38 of the games' units' assert messages -- and the compound
;; assignments, # and ## spelled nothing.
(define pp:optext '(
	(Lparen "(") (Rparen ")") (Lbrace "{") (Rbrace "}")
	(Brak "[") (Rbrak "]") (Semi ";") (Comma ",") (Dot ".")
	(Arrow "->") (Assign "=") (Eq "==") (Ne "!=") (Lt "<") (Gt ">")
	(Le "<=") (Ge ">=") (Add "+") (Sub "-") (Mul "*") (Div "/")
	(Mod "%") (And "&") (Or "|") (Xor "^") (Not "!") (Tilde "~")
	(Lan "&&") (Lor "||") (Shl "<<") (Shr ">>") (Inc "++")
	(Dec "--") (Cond "?") (Colon ":") (Hash "#") (HashHash "##")
	(AddA "+=") (SubA "-=") (MulA "*=") (DivA "/=") (ModA "%=")
	(ShlA "<<=") (ShrA ">>=") (AndA "&=") (OrA "|=") (XorA "^=")
	(Int "int") (Char "char") (Void "void") (If "if") (Else "else")
	(While "while") (For "for") (Return "return") (Sizeof "sizeof")
	(Struct "struct") (Union "union") (Enum "enum") (Static "static")
	(Extern "extern") (Typedef "typedef") (Break "break")
	(Continue "continue") (Switch "switch") (Case "case")
	(Default "default") (Do "do")))

(define pp:oplook (lambda (k l)
	(if (empty? l) false
	(if (= (head (head l)) k) (head (tail (head l)))
	(next pp:oplook k (tail l))))))

;; A literal is spelled as the source spelled it (the lexer's fifth
;; field): a string or character constant with its quotes, a number in
;; its own base with its suffix -- `c##ULL` of 0xfffffffff must lex as
;; 0xfffffffffULL, and at 32 bits that number's value is a pair of words.
;; Only a literal the preprocessor made itself (# and __LINE__,
;; __FILE__) is spelled from its value.
(define pp:spell (lambda (t)
	(if (> (length t) 4) (index t 4)
	(begin
		(define k (pp:kind t))
		(if (= k 'Id) (pp:val t)
		(if (if (= k 'Num) true (if (= k 'NumU) true (= k 'NumUL))) (+ "" (pp:val t))
		(if (= k 'Str) (pp:quote (pp:val t))
		(begin
			(define o (pp:oplook k pp:optext))
			(if o o "")))))))))

;; a string's value as a literal: in quotes, its " and \ escaped
(define pp:quote (lambda (s)
	(begin
		(define buf (string:alloc (+ 2 (* 2 (length s)))))
		(string:byte! buf 0 34)
		(define n (pp:quote/2 s 0 buf 1))
		(string:byte! buf n 34)
		(string:substr buf 0 (+ n 1)))))
(define pp:quote/2 (lambda (s i buf n)
	(if (>= i (length s)) n
	(begin
		(define c (string:byte s i))
		(if (if (= c 34) true (= c 92))
			(begin
				(string:byte! buf n 92)
				(string:byte! buf (+ n 1) c)
				(next pp:quote/2 s (+ i 1) buf (+ n 2)))
		(begin
			(string:byte! buf n c)
			(next pp:quote/2 s (+ i 1) buf (+ n 1))))))))

;; #x: the argument's spellings, with one space wherever the source had
;; white space between two of its tokens and none elsewhere (C 6.10.3.2,
;; and gcc). A literal's spelling goes in as it is, quotes and
;; backslashes too: the string's VALUE is that text, so the escaping a
;; written-out "...\"...\"..." would need is undone before it gets here.
(define pp:spelllist (lambda (toks acc first)
	(if (empty? toks) acc
	(begin
		(define t (head toks))
		(define txt (pp:spell t))
		(next pp:spelllist (tail toks)
			(if first txt (if (pp:flag? t 2) (+ (+ acc " ") txt) (+ acc txt)))
			false)))))

;; token ## token: splice the spellings and lex the result, which is
;; how a paste can produce an identifier, a number, or an operator
;; without the preprocessor having to know which.
(define pp:paste (lambda (a b)
	(begin
		(define txt (+ (pp:spell a) (pp:spell b)))
		(pp:dropeof (lex:string txt) nil))))

;; Replace parameters in BODY with the matching argument token lists.
(define pp:subst (lambda (body params args eargs acc)
	(if (empty? body) (pp:reverse acc)
	(begin
		(define t (head body))
		(define k (pp:kind t))
		;; stringize: '#' before a parameter becomes a string literal
		;; holding that argument's text
		(if (if (= k 'Hash) (if (empty? (tail body)) false true) false)
			(begin
				(define nx (head (tail body)))
				(define sa (if (= (pp:kind nx) 'Id)
					(pp:argfor (pp:val nx) params args) false))
				;; an empty argument is an empty list, which `if` takes
				;; for false: only false says "not a parameter"
				(if (if (= sa false) false true)
					(next pp:subst (tail (tail body)) params args eargs
						(pp:cons (list 'Str (pp:spelllist sa "" true)
							(pp:line t)) acc))
				(next pp:subst (tail body) params args eargs (pp:cons t acc))))
		;; paste: A ## B ## ..., with any operand possibly a parameter
		(if (if (empty? (tail body)) false
				(= (pp:kind (head (tail body))) 'HashHash))
			(begin
				(define rhs (tail (tail body)))
				(if (empty? rhs)
					(next pp:subst (tail body) params args eargs (pp:cons t acc))
				;; GNU `, ## __VA_ARGS__`: no paste. An empty variable part takes
				;; the comma with it; otherwise the comma stays and the raw
				;; argument follows, as in gcc.
				(if (if pp:vaname (if (= k 'Comma)
						(if (= (pp:kind (head rhs)) 'Id) (= (pp:val (head rhs)) pp:vaname) false)
						false) false)
					(begin
						(define va (pp:argfor pp:vaname params args))
						(if (empty? va)
							(next pp:subst (tail rhs) params args eargs acc)
						(next pp:subst (tail rhs) params args eargs
							(pp:revonto va (pp:cons t acc)))))
				(begin
					(define st (pp:pasteonto acc true (pp:opnd t params args)))
					(next pp:pastechain rhs params args eargs (head st) (head (tail st)))))))
		(begin
			;; ordinary parameter: the EXPANDED argument
			(define a (if (= k 'Id) (pp:argfor (pp:val t) params eargs) false))
			(if (if (= a false) false true) (next pp:subst (tail body) params args eargs (pp:revonto a acc))
			(next pp:subst (tail body) params args eargs (pp:cons t acc)))))))))) 

;; A chain of pastes, A ## B ## C (C99 6.10.3.3; Busybox's xatonum.h
;; writes xstrto##UT##_range_sfx). Each operand is the raw argument when
;; it is a parameter, or the token itself. The first goes out whole; each
;; next one's first token is pasted onto the last token out, and the rest
;; of it follows. An empty argument is a placemarker: it pastes to
;; nothing, and an operand after it is not pasted onto what went out
;; before the chain. c4fc's PASTE-ONTO is the same.
(define pp:opnd (lambda (t params args)
	(begin
		(define a (pp:one t params args))
		(if (= a false) (list t) a))))
;; operand V onto ACC (reversed); PE says the left side is a placemarker.
;; (list PE' ACC')
(define pp:pasteonto (lambda (acc pe v)
	(if (empty? v) (list pe acc)
	(if pe (list false (pp:revonto v acc))
	(list false (pp:revonto (tail v)
		(pp:revonto (pp:paste (head acc) (head v)) (tail acc))))))))
;; after a ##: RHS starts with its right operand
(define pp:pastechain (lambda (rhs params args eargs pe acc)
	(begin
		(define st (pp:pasteonto acc pe (pp:opnd (head rhs) params args)))
		(define more (tail rhs))
		(if (if (empty? more) false
				(if (= (pp:kind (head more)) 'HashHash) (if (empty? (tail more)) false true) false))
			(next pp:pastechain (tail more) params args eargs (head st) (head (tail st)))
			(next pp:subst more params args eargs (head (tail st)))))))

;; the argument list for a parameter token, or false
(define pp:one (lambda (t params args)
	(if (= (pp:kind t) 'Id) (pp:argfor (pp:val t) params args) false)))
(define pp:lastof (lambda (l dflt)
	(if l (if (empty? l) dflt (pp:lastof/2 l)) dflt)))
(define pp:lastof/2 (lambda (l)
	(if (empty? (tail l)) (head l) (next pp:lastof/2 (tail l)))))
(define pp:firstof (lambda (l dflt)
	(if l (if (empty? l) dflt (head l)) dflt)))

(define pp:argfor (lambda (n params args)
	(if (empty? params) false
	(if (= (head params) n)
		(if (empty? args) (list) (head args))
	(next pp:argfor n (tail params)
		(if (empty? args) args (tail args)))))))

(define pp:revonto (lambda (l acc)
	(if (empty? l) acc (next pp:revonto (tail l) (pp:cons (head l) acc)))))

;; Expanded tokens carry the invocation's line so later directive
;; splitting (and any diagnostics) stay sane. They keep their flags and
;; spelling: an expansion can be an argument that # or ## spells again.
(define pp:reline (lambda (toks ln)
	(pp:reline/2 toks ln nil)))
(define pp:reline/2 (lambda (toks ln acc)
	(if (empty? toks) (pp:reverse acc)
	(begin
		(define t (head toks))
		(next pp:reline/2 (tail toks) ln
			(pp:cons (+ (list (pp:kind t) (pp:val t) ln) (tail (tail (tail t)))) acc))))))

;; ---- the main walk ----
;;
;; SKIP is the conditional stack: a list whose head is true or 'Done
;; when the branch being read should be dropped (pp:any-skip?).
;; Directives are still parsed while skipping, so nesting stays correct.

(define pp:directive (lambda (d rest skip)
	(begin
		(if (empty? d) (list rest skip)     ;; a bare '#' is a null directive
		(begin
			(define t (head d))
			;; "if" and "else" are C keywords, so the lexer hands them
			;; back as keyword tokens rather than identifiers -- map
			;; them home or #if/#else would silently do nothing.
			(define name (if (= (pp:kind t) 'Id) (pp:val t)
				(if (= (pp:kind t) 'If) "if"
				(if (= (pp:kind t) 'Else) "else" ""))))
			(define body (tail d))
			(define skipping (if (empty? skip) false (head skip)))
			;; conditionals are handled even inside a skipped branch
			(if (= name "ifdef")
				(list rest (pp:cons (if skipping 'Done
					(if (pp:defined? (pp:val (head body))) false true)) skip))
			(if (= name "ifndef")
				(list rest (pp:cons (if skipping 'Done
					(if (pp:defined? (pp:val (head body))) true false)) skip))
			(if (= name "if")
				(list rest (pp:cons (if skipping 'Done
					(if (pp:evalif body) false true)) skip))
			(if (= name "elif")
				(begin
					(if (empty? skip) (pp:die "#elif without #if") nil)
					;; Reconsider only if no arm of this #if has been taken
					;; yet (true), and NEVER if an enclosing level is
					;; skipping, or this would start reading a branch nested
					;; inside dropped text. An arm that was being read
					;; (false) ends here, and nothing after it may run:
					;; that is 'Done. It used to go back to plain true, so
					;; `#if 1 / #elif 1 / #else` read the #else arm too.
					(list rest (pp:cons
						(if (pp:any-skip? (tail skip)) 'Done
						(if (= (head skip) true) (if (pp:evalif body) false true) 'Done))
						(tail skip))))
			(if (= name "else")
				(begin
					(if (empty? skip) (pp:die "#else without #if") nil)
					;; #else INHERITS. It used to simply flip the top of
					;; the stack, which is right at the outermost level and
					;; wrong everywhere else: an #else nested inside a
					;; branch that is being dropped flipped "skipping" off
					;; and started reading text no build should ever see.
					;;
					;; #ifdef already got this right (it consults
					;; `skipping` above); #else and #elif did not. What it
					;; cost: raycast.c has
					;;     #ifdef RC_DOS ... #else #ifdef RC_C4 ... #else
					;;     int plat_emit (char *b) ...
					;; and the DOS arm #defines plat_emit(b). Built with
					;; -D RC_DOS=1 the inner #else woke up, the skipped
					;; declaration was read WITH the macro expanded over
					;; its own name, and c4lc reported "bad parameter
					;; declaration" on a line that build never uses.
					;; raycast-dos32.c4r could not be built at all, which
					;; took c4dos-c4ix32 with it, and with that the climb
					;; disk the browser boots.
					;; And it runs only if no arm before it did ('Done).
					(list rest (pp:cons
						(if (pp:any-skip? (tail skip)) 'Done
						(if (= (head skip) true) false 'Done)) (tail skip))))
			(if (= name "endif")
				(begin
					(if (empty? skip) (pp:die "#endif without #if") nil)
					(list rest (tail skip)))
			(if skipping (list rest skip)
			(if (= name "define") (begin (pp:dodefine body) (list rest skip))
			(if (= name "undef") (begin (pp:undef! (pp:val (head body))) (list rest skip))
			(if (= name "include")
				(begin
					(define ex (pp:expandall body nil))
					(if (empty? ex) (pp:die "#include needs a file") nil)
					(if (= (pp:kind (head ex)) 'Str) nil
						(pp:die "#include needs \"file\" or <file>"))
					(define hn (head ex))
					(define angle (pp:flag? hn 1))
					(list (pp:include (pp:val hn) angle rest) skip))
			;; #include_next (gcc's): <...>'s search, from the -I directory
			;; after the one this file was found in (pp:resolve)
			(if (= name "include_next")
				(begin
					(define ex (pp:expandall body nil))
					(if (empty? ex) (pp:die "#include_next needs a file") nil)
					(if (= (pp:kind (head ex)) 'Str) nil
						(pp:die "#include_next needs \"file\" or <file>"))
					(list (pp:include (pp:val (head ex)) 'Next rest) skip))
			;; gcc's `# 12 "f"` markers, and #line: honoured where files are
			;; numbered -- in c4lc always (E1), for its messages and -g's map
			(if (= name "")
				(list (if (if lex:locs (= (pp:kind t) 'Num) false)
					(pp:remark (pp:line t) (pp:val t) body rest) rest) skip)
			(if (= name "pragma") (list (pp:pragma body rest) skip)
			;; with its text, which says which #error of a header it was
			(if (= name "error") (pp:die (+ "#error " (pp:spelllist body "" true)))
			;; #warning (gcc's, and C23's): nothing, as c4fc's D-NOP (E1:
			;; glib's gmain.c)
			(if (= name "warning") (list rest skip)
			(if (= name "line")
				(list (if (if lex:locs (if (empty? body) false (= (pp:kind (head body)) 'Num)) false)
					(pp:remark (pp:line t) (pp:val (head body)) (tail body) rest) rest) skip)
			(pp:die (+ "unknown directive: #" name)))))))))))))))))))))))

;; A marker at location D says the next line is line N of FILE (a Str
;; token, or the same file): this file's tokens that follow, up to the
;; PPDir that ends it or the next marker, move by that much. The next
;; marker's own delta is measured from its own line, so the lines after it
;; come out the same whether this one moved them first or not; stopping
;; there keeps a file of markers (c4cxx's output: one before most
;; declarations) linear instead of quadratic: 8000 markers took 75 s.
(define pp:remark (lambda (d n ftoks rest)
	(begin
		(define f (if (if (empty? ftoks) false (= (pp:kind (head ftoks)) 'Str))
			(lex:markfile (+ "" (pp:val (head ftoks))))
			(lex:file-of d)))
		(pp:relines rest (- (+ (* f lex:LOCF) n) (+ (lex:line-of d) 1)) nil))))
;; Do TOKS start a line marker, `# 12 "f"` or `#line 12`? (Every Hash
;; pp:go meets starts a directive.)
(define pp:marker? (lambda (toks)
	(if (= (pp:kind (head toks)) 'Hash)
		(if (empty? (tail toks)) false
			(if (= (pp:kind (head (tail toks))) 'Num) true
				(= (+ "" (pp:val (head (tail toks)))) "line")))
		false)))
(define pp:relines (lambda (toks delta acc)
	(if (if (empty? toks) true (if (= (pp:kind (head toks)) 'PPDir) true (pp:marker? toks)))
		(pp:append (pp:reverse acc) toks)
	(begin
		(define t (head toks))
		(next pp:relines (tail toks) delta
			(pp:cons (+ (list (pp:kind t) (pp:val t) (+ delta (lex:line-of (pp:line t))))
				(tail (tail (tail t)))) acc))))))

;; #pragma pack(...) goes on to the parser as a PragmaPack token and the
;; rest of its line, as the lexer leaves it in a source gcc -E has been
;; through (p:pragmapack, M9). Every other pragma is dropped.
(define pp:pragma (lambda (body rest)
	(if (empty? body) rest
	(if (= (+ "" (pp:val (head body))) "pack")
		(pp:cons (list 'PragmaPack 0 (pp:line (head body))) (pp:append (tail body) rest))
	rest))))

(define pp:go (lambda (toks skip acc)
	(if (empty? toks) (pp:reverse acc)
	(begin
		(define t (head toks))
		;; the file boundary markers pp:include puts in, live or dead
		(if (= (pp:kind t) 'PPDir)
			(begin
				(set! pp:curdir (pp:val t))
				(set! pp:curfile (index t 3))
				(set! pp:cursys (if (= (index t 4) true) true false))
				(set! pp:curnext (index t 5))
				(next pp:go (tail toks) skip acc))
		;; the end of a macro's expansion: it may expand again
		(if (pp:endmac? t)
			(begin
				(pp:unbusy! (pp:val t))
				(next pp:go (tail toks) skip acc))
		(if (= (pp:kind t) 'Eof)
			(begin
				(if (empty? skip) nil (pp:die "unterminated #if"))
				(pp:reverse (pp:cons t acc)))
		(if (= (pp:kind t) 'Hash)
			(begin
				;; #define is the only directive whose body may contain a '#'
				(define dnm (if (empty? (tail toks)) "" (+ "" (pp:val (head (tail toks))))))
				(set! pp:at (pp:line t))
				(define dl (pp:takeline (tail toks) (pp:line t) nil (if (= dnm "define") false true)))
				(define r (pp:directive (head dl) (head (tail dl)) skip))
				(next pp:go (head r) (head (tail r)) acc))
		(if (if (empty? skip) false (head skip))
			(next pp:go (tail toks) skip acc)     ;; inside a dead branch
		(if (= (pp:kind t) 'Id)
			(begin
				(define m (if (pp:blue? t) false (if (pp:once? t) false
					(if (pp:busy? (pp:val t)) false (pp:find (pp:val t) pp:macros)))))
				(if m
					(begin
						(set! pp:at (pp:line t))
						(define r (pp:apply m (tail toks) (pp:line t)))
						;; push the expansion back so it is rescanned
						(next pp:go (pp:append (head r) (head (tail r))) skip acc))
				(next pp:go (tail toks) skip (pp:cons (if (pp:once? t) (pp:plain t) (pp:builtin t)) acc))))
		(next pp:go (tail toks) skip (pp:cons t acc))))))))))))

;; ---- entry points ----

(define pp:reset (lambda ()
	(begin
		(set! pp:macros (table:new))
		(set! pp:guards nil)
		(set! pp:busy nil)
		(set! pp:depth 0)
		(pp:builtins))))

;; What is defined before any -D. __c4_inttypes__: signed, unsigned,
;; short and long are real types here (M4), so stddef.h must not
;; #define them away the way it does for c4cc. __c4_word__: the word's
;; bytes, 4 or 8 -- an int's, a long's and a pointer's (libc.h's
;; LONG_MAX). __STDC__ 1 and __STDC_VERSION__ 199901L. c4fc's PP-RESET
;; predefines the same; a gcc -E that stands
;; in for this preprocessor passes __c4_inttypes__ as -D (PREPROC_LC in
;; the Makefile).
(define pp:builtins (lambda ()
	(begin
		(pp:predefine "__c4_inttypes__=1")
		;; __c4_int32, the exact 32-bit signed type (c4lc-design 14.19),
		;; which C4IX's stdint.h makes int32_t; c4fc has none
		(pp:predefine "__c4_int32__=1")
		;; __STDC__ and __STDC_VERSION__: a C compiler of C99 (c4lc-design
		;; 14.32), as C4IX's cc said by -D before; without them a port such
		;; as zlib takes c4lc for a pre-ANSI compiler and #defines const away
		(pp:predefine "__STDC__=1")
		(pp:predefine "__STDC_VERSION__=199901L")
		(pp:predefine (if (= (sys:wordsize) 8) "__c4_word__=8" "__c4_word__=4")))))

;; -D NAME or -D NAME=VALUE; "!NAME" is -U NAME: the drivers keep -D and
;; -U in one list, in the order given, and apply them so, as cc does
(define pp:predefine (lambda (spec)
	(if (if (> (length spec) 0) (= (string:byte spec 0) 33) false)
		(pp:undef! (string:substr spec 1 (- (length spec) 1)))
	(begin
		(define eq (pp:eqpos spec 0))
		(if (< eq 0)
			(pp:define! spec false (list (list 'Num 1 0)) false)
		(begin
			(define n (string:substr spec 0 eq))
			(define v (string:substr spec (+ eq 1) (- (length spec) (+ eq 1))))
			;; without the lexer's Eof, which would otherwise sit inside
			;; every expansion: `#if N == 1` read as `3 <Eof>` and stopped
			;; (c4fc's PP-DEFINE always dropped it)
			;; lexed as the preprocessor lexes, so a value keeps its
			;; spelling for # and ## (c4fc's PP-DEFINE does the same)
			(define was lex:pp)
			(set! lex:pp true)
			(define vt (lex:string v))
			(set! lex:pp was)
			(pp:define! n false (pp:dropeof vt nil) false)))))))
(define pp:predefines (lambda (l)
	(if (empty? l) nil
	(begin
		(pp:predefine (head l))
		(next pp:predefines (tail l))))))

(define pp:eqpos (lambda (s i)
	(if (>= i (length s)) -1
	(if (= (string:byte s i) 61) i
	(next pp:eqpos s (+ i 1))))))

;; Every word lexes as an identifier in -P mode, keywords too, so that a
;; program can #define one (stddef.h does `long`, factorial.c `int`).
;; Whatever survives expansion becomes the keyword here, after the last
;; macro has had its chance.
;; A PpNum still here was never pasted into anything that is a token of C's
(define pp:kwfix (lambda (toks acc)
	(if (empty? toks) (pp:reverse acc)
	(begin
		(define t (head toks))
		(if (= (pp:kind t) 'PpNum)
			(begin (set! pp:at (pp:line t)) (pp:die (+ "not a number: " (pp:val t)))) nil)
		(define kw (if (= (pp:kind t) 'Id)
			(if (lex:kwlook lex:keywords (pp:val t)) (lex:kwlook lex:keywords (pp:val t))
				(lex:kwlook lex:keywords2 (pp:val t)))
			false))
		(next pp:kwfix (tail toks)
			(pp:cons (if kw (list kw 0 (pp:line t)) t) acc))))))

;; Loading the module is the reset: both drivers (c4lc.lisp and
;; c4lc-ppdump.lisp) load it once, then apply their -D flags.
(pp:builtins)

;; Preprocess a file: returns a token list ready for parse:program.
(define pp:file (lambda (path)
	(begin
		(set! lex:pp true)
		;; (+ "" ...): a path from argv is not yet a string string:byte can read
		(set! pp:curdir (pp:dirname (+ "" path)))
		(set! pp:curfile (+ "" path))
		(set! pp:cursys false)
		(set! pp:curnext false)
		(set! lex:sysfiles nil)
		(define toks (lex:file path))
		(pp:kwfix (pp:go toks nil nil) nil))))

)
