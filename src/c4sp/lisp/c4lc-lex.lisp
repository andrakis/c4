;; c4lc-lex.lisp -- C tokenizer for c4lc (docs/c4lc-design.md, L0)
;;
;; (lex:file PATH) / (lex:string SRC) -> list of (KIND VALUE LINE)
;; tokens ending with (Eof 0 LINE). KIND is an atom (design 5); VALUE is
;; 0 except Num (integer), Id (name string), Str (decoded bytes).
;;
;; Mirrors c4cc's next() byte for byte, C's escapes included.
;; Deliberate divergences are listed in design 5.1: block comments count
;; their newlines, '' is Num 0.
;;
;; Falsiness is Lisp-style (false, nil/() and integer 0); predicates
;; here still return real booleans. Token VALUES can be a falsy 0 --
;; always branch on the token KIND, never the value.

(begin

;; ---- small list helpers (same idiom as c4r.lisp) ----

(define lex:reverse (lambda (l) (next lex:reverse/2 l (list))))
(define lex:reverse/2 (lambda (l acc)
	(if (empty? l) acc (next lex:reverse/2 (tail l) (+ (list (head l)) acc)))))

;; (lex:cons x l) shares l, O(1)
(define lex:cons (lambda (x l) (+ (list x) l)))

;; ---- module state ----

(define lex:src "")     ;; source being scanned
(define lex:len 0)
;; Preprocessor mode (L9). Off by default, so a source that has
;; already been through gcc -E lexes exactly as it always did: '#'
;; lines are skipped whole. On, '#' becomes a token, a backslash at
;; end of line splices the next line WITHOUT advancing the line
;; counter (so a multi-line #define stays one logical line, which is
;; how the preprocessor finds where a directive ends) until the logical
;; line ends, when the spliced lines are counted too, and the header
;; name in #include <...> comes back as one token instead of a dozen.
(define lex:pp false)
(define lex:want-header false)
(define lex:val 0)      ;; mailbox: value from the number scanners
(define lex:oplen 1)    ;; mailbox: bytes consumed by lex:op

;; In preprocessor mode a token keeps two things its value loses, both
;; for # and ## (c4lc-pp.lisp's pp:spell), and found by c4cxx's oracle:
;; whether white space came before it, and a literal's spelling. Without
;; them `#e` of `stricmp(kind, "*.MAP")` lost the quotes and the source's
;; spacing, and `c##ULL` of 0xfffffffff (stdint.h's UINT64_C) pasted
;; garbage: at 32 bits that is a wide number, whose value has no spelling.
;; A pp token is (KIND VALUE LINE FLAGS [SPELLING]). FLAGS: 1 = '('
;; touches the identifier, or the Str is a <header>; 2 = white space (or a
;; comment, or a newline) before it. SPELLING is on literals only: numbers
;; of every kind, strings and character constants, quotes and all.
(define lex:white false)
(define lex:emit (lambda (t raw acc)
	(if lex:pp
		(begin
			(define f (+ (if (> (length t) 3) (index t 3) 0) (if lex:white 2 0)))
			(set! lex:white false)
			(lex:cons (+ (list (head t) (head (tail t)) (index t 2) f)
				(if raw (list raw) (list))) acc))
	(lex:cons t acc))))
;; the source from I up to (not including) E
(define lex:text (lambda (i e) (string:substr lex:src i (- e i))))

;; Conforming strings (L10). Off by default. On (-conforming), 'ab' has
;; gcc's value instead of its last byte, and a backslash-newline in a
;; string is nothing at all instead of a newline. Until 2026-12-17 it also
;; chose the escapes: without it \t was 8 and \r 10, as c4cc had them.
;; They are C's either way now, in c4cc too (c4lc-design 14.20).
(define lex:conforming false)

;; ---- character classes (booleans only; see dialect warning) ----

(define lex:identstart? (lambda (c)
	(if (>= c 97) (<= c 122)
	(if (>= c 65) (if (<= c 90) true (= c 95))
	false))))

(define lex:ident? (lambda (c)
	(if (>= c 97) (<= c 122)
	(if (>= c 65) (if (<= c 90) true (= c 95))
	(if (>= c 48) (<= c 57)
	false)))))

(define lex:digit? (lambda (c) (if (>= c 48) (<= c 57) false)))
(define lex:octdigit? (lambda (c) (if (>= c 48) (<= c 55) false)))

;; hex digit value, or -1
(define lex:hexval (lambda (c)
	(if (lex:digit? c) (- c 48)
	(if (if (>= c 97) (<= c 102) false) (- c 87)
	(if (if (>= c 65) (<= c 70) false) (- c 55)
	(- 0 1))))))

;; byte at i, or 0 past the end (c4cc relies on the nul terminator)
(define lex:peek (lambda (i)
	(if (< i lex:len) (string:byte lex:src i) 0)))

;; ---- keywords ----

(define lex:keywords '(
	("char" Char) ("else" Else) ("enum" Enum) ("if" If) ("int" Int)
	("return" Return) ("sizeof" Sizeof) ("while" While)
	("switch" Switch) ("case" Case) ("default" Default) ("break" Break)
	("for" For) ("continue" Continue)
	("static" Static) ("extern" Extern) ("__attribute__" Attribute)
	("constructor" Constructor) ("destructor" Destructor)
	;; __attribute__((weak)) (plan-c4cxx X6): a name elsewhere (p:untag)
	("weak" Weak) ("__weak__" Weak)
	("struct" Struct) ("union" Union) ("typedef" Typedef) ("do" Do)
	("float" Float) ("double" Double)
	;; void IS char in c4, as in c4's own symbol seeding. It has a kind
	;; of its own only so that a parameter list can tell `(void)` from
	;; `(char)`; the parser takes Void wherever it takes Char.
	("void" Void)))

;; The M4 type words (docs/c4lc-design.md, "Integer types"). Kept in a
;; table of their own because without -P they are keywords only when
;; the program asks (lex:file's caller sets it up; see below).
;;
;; In -P mode EVERY word lexes as Id, these and lex:keywords alike, and
;; pp:kwfix turns the survivors back into keywords after expansion --
;; the order C's own phases put it in, and c4fc's (lex.f T-IDENT). A
;; keyword is a macro name like any other word: include/stddef.h says
;; `#ifndef long` / `#define long int`, src/tests/factorial.c says
;; `#define int long long`, and `#x` of a keyword is its spelling.
(define lex:keywords2 '(
	("const" Const) ("volatile" Volatile) ("signed" Signed)
	("unsigned" Unsigned) ("short" Short) ("long" Long)))

;; keyword atom, or false
(define lex:kwlook (lambda (kws name)
	(if (empty? kws) false
	(if (= (head (head kws)) name) (index (head kws) 1)
	(next lex:kwlook (tail kws) name)))))

;; Integer suffixes: u/U makes the literal unsigned, l/L (any number of
;; them) widens it. Only the unsigned bit changes anything -- long is
;; already a word -- so the result is 0 (int), 1 (unsigned int) or 2
;; (unsigned long), left in the lex:sfx mailbox like lex:val.
(define lex:sfx 0)
(define lex:nl 0)       ;; how many l/L: two is long long
(define lex:suffix (lambda (i u l)
	(begin
		(define c (lex:peek i))
		(if (if (= c 117) true (= c 85)) (next lex:suffix (+ i 1) 1 l)
		(if (if (= c 108) true (= c 76)) (next lex:suffix (+ i 1) u (+ l 1))
		(begin
			(set! lex:sfx (if (= u 0) 0 (if (= l 0) 1 2)))
			(set! lex:nl l)
			i))))))

;; A literal on a 32-bit host (M8) is read again in four 16-bit limbs, which
;; a 32-bit word carries without overflow; one that says ll is a NumLL
;; (NumULL with a u) whose value is (LO HI). Without the suffix a literal
;; keeps c4's rule (14.3) however large if it is decimal (a hex or octal
;; one has C's type, lex:chex): c4lc's own helpers, lexed with c4's rule,
;; write their 64-bit constants as halves.
(define lex:wlo 0)
(define lex:whi 0)
(define lex:wide (lambda (i e base l0 l1 l2 l3)
	(if (>= i e)
		(begin
			(set! lex:wlo (bit:or l0 (bit:shl l1 16)))
			(set! lex:whi (bit:or l2 (bit:shl l3 16)))
			(>= lex:nl 2))
	(begin
		(define x0 (+ (* l0 base) (lex:hexval (string:byte lex:src i))))
		(define x1 (+ (* l1 base) (bit:shr x0 16)))
		(define x2 (+ (* l2 base) (bit:shr x1 16)))
		(define x3 (+ (* l3 base) (bit:shr x2 16)))
		(next lex:wide (+ i 1) e base
			(bit:and x0 65535) (bit:and x1 65535) (bit:and x2 65535) (bit:and x3 65535))))))
(define lex:wide? (lambda (i c e)
	(if (!= (sys:wordsize) 4) false
	(if (!= c 48) (lex:wide i e 10 0 0 0 0)
	(if (if (= (lex:peek (+ i 1)) 120) true (= (lex:peek (+ i 1)) 88))
		(lex:wide (+ i 2) e 16 0 0 0 0)
	(lex:wide (+ i 1) e 8 0 0 0 0))))))

;; -conforming literals (C11 6.4.4.1, c4lc-design 14.3): a literal is
;; given the first of C's types that holds its value, int being 32 bits
;; wide as gcc's is, where c4's own rule keeps a hex literal a signed int
;; however large -- so 0x80000000 is unsigned here, and sntrup761's
;; 0x80000000 / m is 467759, not a negative quotient. On a 32-bit host:
;; a hex or octal literal from 2^31 to 2^32-1 is unsigned (unsigned long
;; with an l); a decimal one is a long long; and any literal past 32 bits
;; is a long long, unsigned when its top bit is set or it says u, with or
;; without an l. On a 64-bit host, where int and long are the word: a hex
;; or octal literal without a suffix from 2^31 to 2^32-1 is unsigned (32
;; bits there too), and one past 2^63 unsigned long. Off by default, so a
;; source lexes as it always did; the helpers c4lc writes itself
;; (p:llsrc, p:fpsrc) are lexed without it (c4lc-parse's p:withll).
(define lex:cnums false)
;; ... and without it, hex and octal literals have C's types (14.44): c4's
;; rule kept 0x80000000 a signed int, -2^31 at 32 bits, so 0x80000000 / n,
;; 0xFFFFFFFF + 1, x >> 31 on one and -1 < 0xFFFFFFFF were not C's. A
;; decimal literal is lexed as before unless -conforming. Off while c4lc
;; lexes its own helpers (p:withll, p:withfp), as lex:cnums is.
(define lex:chex true)
;; 10L and 10LL on a 64-bit target: a long, which against a uint32 is not
;; what an int is (c4lc-design 14.23). At 32 bits 10L is the word, as 10 is
(define lex:numk (lambda ()
	(if (if (> lex:nl 0) (= (sys:wordsize) 8) false) 'NumL 'Num)))
(define lex:ctok (lambda (wide dec line)
	(if (= (sys:wordsize) 4)
		(if wide (list (if (= lex:sfx 0) 'NumLL 'NumULL) (list lex:wlo lex:whi) line)
		(if (!= lex:whi 0)
			(list (if (if (!= lex:sfx 0) true (< lex:whi 0)) 'NumULL 'NumLL) (list lex:wlo lex:whi) line)
		(if (if (< lex:wlo 0) (= lex:sfx 0) false)
			(if dec (list 'NumLL (list lex:wlo 0) line)
			(list (if (= lex:nl 0) 'NumU 'NumUL) lex:wlo line))
		(list (if (= lex:sfx 0) 'Num (if (= lex:sfx 1) 'NumU 'NumUL)) lex:val line))))
	(if (if (= lex:sfx 0) (not dec) false)
		(if (< lex:val 0) (list 'NumUL lex:val line)
		(if (if (= lex:nl 0) (if (> lex:val 2147483647) (<= lex:val lex:M32) false) false)
			(list 'NumU lex:val line)
		(list (lex:numk) lex:val line)))
	;; a decimal literal is never unsigned: past 2^31-1 it is a long
	(if (if (= lex:sfx 0) (> lex:val 2147483647) false) (list 'NumL lex:val line)
	(list (if (= lex:sfx 0) (lex:numk) (if (= lex:sfx 1) 'NumU 'NumUL)) lex:val line))))))

;; ---- scanners: each returns the index after the consumed text ----

;; to end of line, leaving the newline for the main loop's counter
(define lex:hash2? (lambda (i)
	(if (>= i lex:len) false
	(= (string:byte lex:src i) 35))))

(define lex:lparen? (lambda (i)
	(if (>= i lex:len) false
	(= (string:byte lex:src i) 40))))

(define lex:eol? (lambda (i)
	(if (>= i lex:len) false
	(= (string:byte lex:src i) 10))))

;; the length of the line end at i, for a backslash before it: 1 for a LF,
;; 2 for a CR LF (a source written on DOS or Windows, as jfaudiolib's,
;; continues its macros so too), 0 for none
(define lex:eolen (lambda (i)
	(if (lex:eol? i) 1
	(if (>= (+ i 1) lex:len) 0
	(if (= (string:byte lex:src i) 13) (if (lex:eol? (+ i 1)) 2 0) 0)))))

;; end of a <...> header name, at the '>'
(define lex:hdrend (lambda (i)
	(if (>= i lex:len) i
	(if (= (string:byte lex:src i) 62) i
	(next lex:hdrend (+ i 1))))))

;; #pragma pack with lex:pp off is not skipped: it becomes a PragmaPack
;; token, and the rest of its line, `(push, 2)` and all, lexes as usual
;; for p:pragmapack. lex:pragmapack is the index after `pragma pack`, or
;; false.
(define lex:blanks (lambda (i)
	(if (>= i lex:len) i
	(if (if (= (string:byte lex:src i) 32) true (= (string:byte lex:src i) 9))
		(next lex:blanks (+ i 1))
	i))))
(define lex:word (lambda (i w)
	(begin
		(define s (lex:blanks i))
		(define e (lex:identend s))
		(if (= (+ "" (string:substr lex:src s (- e s))) w) e false))))
(define lex:pragmapack (lambda (i)
	(begin
		(define a (lex:word i "pragma"))
		(if a (lex:word a "pack") false))))

;; ---- 64-bit integers on any word (w64:) ----
;;
;; #if's values (c4lc-pp.lisp), and at 32 bits the long long values of the
;; parser's constants (c4lc-parse.lisp's p:const, E1): (U L0 L1 L2 L3), U 1
;; for unsigned, then four 16-bit limbs, low first, each 0 to 65535, which
;; a 32-bit word carries and adds without overflow. Moved here from the
;; preprocessor, which not every c4lc loads.

;; -- the values --
(define w64:iv (lambda (u a b c d) (list u a b c d)))
(define w64:iu (lambda (x) (head x)))
(define w64:l0 (lambda (x) (index x 1)))
(define w64:l1 (lambda (x) (index x 2)))
(define w64:l2 (lambda (x) (index x 3)))
(define w64:l3 (lambda (x) (index x 4)))
(define w64:iwith (lambda (u x) (w64:iv u (w64:l0 x) (w64:l1 x) (w64:l2 x) (w64:l3 x))))
(define w64:izero (list 0 0 0 0 0))
(define w64:ione (list 0 1 0 0 0))
(define w64:ibool (lambda (f) (if f w64:ione w64:izero)))
(define w64:inz? (lambda (x)
	(if (= 0 (w64:l0 x)) (if (= 0 (w64:l1 x)) (if (= 0 (w64:l2 x)) (!= 0 (w64:l3 x)) true) true) true)))
;; below 0: signed, and its top bit set
(define w64:ineg? (lambda (x) (if (= 0 (w64:iu x)) (>= (w64:l3 x) 32768) false)))
;; unsigned if either is
(define w64:iu2 (lambda (x y) (if (= 1 (w64:iu x)) 1 (w64:iu y))))
;; a word as a value: sign-extended from the word's width (U 0), or not
(define w64:iword (lambda (w u)
	(begin
		(define a (bit:and w 65535))
		(define b (bit:and (bit:shr w 16) 65535))
		(if (= (sys:wordsize) 4)
			(begin
				(define x (if (= u 0) (if (< w 0) 65535 0) 0))
				(w64:iv u a b x x))
			(w64:iv u a b (bit:and (bit:shr w 32) 65535) (bit:and (bit:shr w 48) 65535))))))
;; limbs of up to 17 bits, their carries passed up, the last one dropped
(define w64:icarry (lambda (u a b c d)
	(begin
		(define b2 (+ b (bit:shr a 16)))
		(define c2 (+ c (bit:shr b2 16)))
		(define d2 (+ d (bit:shr c2 16)))
		(w64:iv u (bit:and a 65535) (bit:and b2 65535) (bit:and c2 65535) (bit:and d2 65535)))))

;; -- arithmetic, mod 2^64 --
(define w64:iadd (lambda (x y)
	(w64:icarry (w64:iu2 x y) (+ (w64:l0 x) (w64:l0 y)) (+ (w64:l1 x) (w64:l1 y))
		(+ (w64:l2 x) (w64:l2 y)) (+ (w64:l3 x) (w64:l3 y)))))
(define w64:inot (lambda (x)
	(w64:iv (w64:iu x) (- 65535 (w64:l0 x)) (- 65535 (w64:l1 x)) (- 65535 (w64:l2 x)) (- 65535 (w64:l3 x)))))
(define w64:ineg (lambda (x) (w64:iadd (w64:inot x) (w64:iwith (w64:iu x) w64:ione))))
(define w64:isub (lambda (x y) (w64:iadd x (w64:ineg y))))
(define w64:iand (lambda (x y)
	(w64:iv (w64:iu2 x y) (bit:and (w64:l0 x) (w64:l0 y)) (bit:and (w64:l1 x) (w64:l1 y))
		(bit:and (w64:l2 x) (w64:l2 y)) (bit:and (w64:l3 x) (w64:l3 y)))))
(define w64:ior (lambda (x y)
	(w64:iv (w64:iu2 x y) (bit:or (w64:l0 x) (w64:l0 y)) (bit:or (w64:l1 x) (w64:l1 y))
		(bit:or (w64:l2 x) (w64:l2 y)) (bit:or (w64:l3 x) (w64:l3 y)))))
(define w64:ixor (lambda (x y)
	(w64:iv (w64:iu2 x y) (bit:xor (w64:l0 x) (w64:l0 y)) (bit:xor (w64:l1 x) (w64:l1 y))
		(bit:xor (w64:l2 x) (w64:l2 y)) (bit:xor (w64:l3 x) (w64:l3 y)))))
;; -1, 0 or 1: x against y as unsigned
(define w64:iucmp (lambda (x y)
	(if (!= (w64:l3 x) (w64:l3 y)) (if (< (w64:l3 x) (w64:l3 y)) -1 1)
	(if (!= (w64:l2 x) (w64:l2 y)) (if (< (w64:l2 x) (w64:l2 y)) -1 1)
	(if (!= (w64:l1 x) (w64:l1 y)) (if (< (w64:l1 x) (w64:l1 y)) -1 1)
	(if (!= (w64:l0 x) (w64:l0 y)) (if (< (w64:l0 x) (w64:l0 y)) -1 1)
	0))))))
;; ... as C compares them: unsigned if either is, else signed -- as
;; unsigned once both top bits are flipped
(define w64:iflip (lambda (x) (w64:iv 1 (w64:l0 x) (w64:l1 x) (w64:l2 x) (bit:xor (w64:l3 x) 32768))))
(define w64:icmp (lambda (x y)
	(if (= 1 (w64:iu2 x y)) (w64:iucmp x y) (w64:iucmp (w64:iflip x) (w64:iflip y)))))
;; << 1, and >> 1 with SIGN (0 or 32768) the bit coming in at the top
(define w64:ishl1 (lambda (x)
	(w64:icarry (w64:iu x) (* 2 (w64:l0 x)) (* 2 (w64:l1 x)) (* 2 (w64:l2 x)) (* 2 (w64:l3 x)))))
(define w64:ishr1 (lambda (x sign)
	(w64:iv (w64:iu x)
		(+ (bit:shr (w64:l0 x) 1) (* 32768 (bit:and (w64:l1 x) 1)))
		(+ (bit:shr (w64:l1 x) 1) (* 32768 (bit:and (w64:l2 x) 1)))
		(+ (bit:shr (w64:l2 x) 1) (* 32768 (bit:and (w64:l3 x) 1)))
		(+ (bit:shr (w64:l3 x) 1) sign))))
(define w64:ishl (lambda (x n) (if (<= n 0) x (next w64:ishl (w64:ishl1 x) (- n 1)))))
(define w64:ishr (lambda (x n sign) (if (<= n 0) x (next w64:ishr (w64:ishr1 x sign) (- n 1) sign))))
;; a shift's count: one past 63, or below 0, is 64, which leaves the sign
(define w64:icount (lambda (r)
	(if (if (= 0 (w64:l3 r)) (if (= 0 (w64:l2 r)) (if (= 0 (w64:l1 r)) (< (w64:l0 r) 64) false) false) false)
		(w64:l0 r) 64)))
;; x * y: y's bits from the bottom, x doubled at each
(define w64:imul (lambda (x y) (w64:iwith (w64:iu2 x y) (w64:imul/2 x y w64:izero 64))))
(define w64:imul/2 (lambda (x y acc n)
	(if (= n 0) acc
	(next w64:imul/2 (w64:ishl1 x) (w64:ishr1 y 0)
		(if (= 1 (bit:and (w64:l0 y) 1)) (w64:iadd acc x) acc) (- n 1)))))
;; x / y and x % y as unsigned, y not 0: (Q R), a bit of x at a time from
;; the top. R is below y, so 2R + 1 can pass 2^64 only when y is past
;; 2^63, and is then y or more.
(define w64:iudiv (lambda (x y) (w64:iudiv/2 x y w64:izero w64:izero 64)))
(define w64:iudiv/2 (lambda (x y q r n)
	(if (= n 0) (list q r)
	(begin
		(define big (>= (w64:l3 r) 32768))
		(define r2 (w64:iadd (w64:ishl1 r) (w64:iv 1 (bit:shr (w64:l3 x) 15) 0 0 0)))
		(define ge (if big true (>= (w64:iucmp r2 y) 0)))
		(next w64:iudiv/2 (w64:ishl1 x) y
			(if ge (w64:iadd (w64:ishl1 q) w64:ione) (w64:ishl1 q))
			(if ge (w64:isub r2 y) r2) (- n 1))))))

;; ---- locations (track S, docs/c4-explorer.md 2.3) ----
;;
;; A token's LINE is a location: its file's number times 2^20, plus its
;; line. File 0 is the file the compiler was given, so where nothing
;; numbers the others, a location is the line it always was. With
;; lex:locs, which c4lc.lisp sets whatever the flags (E1, C9: its
;; messages name the file), every file lexed gets a number, and gcc's
;; `# N "file"` and `#line` markers set the location in a source gcc -E
;; has been through; under -g (lex:srcmap too) each has its size and
;; CRC-32 for the source map.
(define lex:LOCF 1048576)
(define lex:locs false)
(define lex:srcmap false)
(define lex:files (list))    ;; (PATH SIZE CRC) by file number, under lex:locs
;; the numbers of the files that are system headers (c4lc-pp's pp:include:
;; reached by an <...> include, or included from one): c4lc-parse leaves
;; out the helpers when only these say double or long long
(define lex:sysfiles nil)
(define lex:splice 0)        ;; backslash-newlines in the current logical line
(define lex:line-of (lambda (loc) (bit:and loc 1048575)))
(define lex:file-of (lambda (loc) (bit:shr loc 20)))

;; the file's number, given it a new one the first time
(define lex:fileno (lambda (path src) (lex:fileno/2 path src lex:files 0)))
(define lex:fileno/2 (lambda (path src l i)
	(if (empty? l)
		(begin
			(set! lex:files (+ lex:files (list (list path
				(if (if (= src nil) true (not lex:srcmap)) 0 (length src))
				(if (if (= src nil) true (not lex:srcmap)) 0 (lex:crc src))))))
			i)
	(if (= (head (head l)) path) i
	(next lex:fileno/2 path src (tail l) (+ i 1))))))

;; IEEE CRC-32 (gzip's, libarc's) of the bytes the compiler read, so a
;; reader can tell a source that changed since from the one compiled.
;; Masked to 32 bits, so a 64-bit c4sp computes what a 32-bit one does.
(define lex:M32 (bit:or (bit:shl 65535 16) 65535))
;; the C runtime's (string:crc32, c4sp's stdlib.h): this was a Lisp loop
;; over the bytes, a fifth of a compile under -g, and gives the same value
(define lex:crc (lambda (s) (string:crc32 s)))

;; `# N "file"` (gcc -E) or `#line N "file"`, from just after the '#':
;; the location of the line before the next one, which the newline that
;; ends this one then advances. Anything else leaves LINE as it is.
(define lex:digits (lambda (i v)
	(if (if (< i lex:len) (lex:digit? (string:byte lex:src i)) false)
		(next lex:digits (+ i 1) (+ (* v 10) (- (string:byte lex:src i) 48)))
	(list i v))))
(define lex:marker (lambda (j line)
	(begin
		(define a (lex:blanks j))
		(define lw (lex:word a "line"))
		(define b (if lw (lex:blanks lw) a))
		(define d (lex:digits b 0))
		(if (= (head d) b) line
		(begin
			(define q (lex:blanks (head d)))
			(define f (if (if (< q lex:len) (= (string:byte lex:src q) 34) false)
				(lex:markfile (string:substr lex:src (+ q 1) (- (lex:strend (+ q 1) 34) (+ q 1))))
				(lex:file-of line)))
			(+ (* f lex:LOCF) (- (index d 1) 1)))))))
;; a marker's file: its size and CRC when it is there to read (gcc's
;; "<built-in>" is not); lex:src is the file being lexed, so it is kept
(define lex:markfile (lambda (name)
	(begin
		(define s lex:src) (define n lex:len)
		(define r (lex:fileno name
			(if lex:srcmap (if (file:exists (file:path name)) (file:read (file:path name)) nil) nil)))
		(set! lex:src s) (set! lex:len n)
		r)))

(define lex:skipline (lambda (i)
	(if (>= i lex:len) i
	(if (= (string:byte lex:src i) 10) i
	(next lex:skipline (+ i 1))))))

;; /* ... */ body; returns (END LINE) since it counts newlines. In the
;; preprocessor's mode a backslash-newline inside one is a splice, as
;; anywhere else -- C joins the lines before it looks for comments -- so a
;; comment that goes on over one in a #define keeps the directive one
;; logical line (E1, C4: glib's gmacros.h); c4fc's SKIP-BLOCK the same
(define lex:skipblock (lambda (i line)
	(if (>= i lex:len) (list i line)
	(begin
		(define c (string:byte lex:src i))
		(if (if lex:pp (if (= c 92) (> (lex:eolen (+ i 1)) 0) false) false)
			(begin
				(set! lex:splice (+ lex:splice 1))
				(next lex:skipblock (+ (+ i 1) (lex:eolen (+ i 1))) line))
		(if (= c 10) (next lex:skipblock (+ i 1) (+ line 1))
		(if (if (= c 42) (= (lex:peek (+ i 1)) 47) false)
			(list (+ i 2) line)
		(next lex:skipblock (+ i 1) line))))))))

(define lex:identend (lambda (i)
	(if (>= i lex:len) i
	(if (lex:ident? (string:byte lex:src i)) (next lex:identend (+ i 1))
	i))))

(define lex:decimal (lambda (i v)
	(begin
		(define c (lex:peek i))
		(if (lex:digit? c) (next lex:decimal (+ i 1) (+ (* v 10) (- c 48)))
		(begin (set! lex:val v) i)))))

(define lex:hex (lambda (i v)
	(begin
		(define h (lex:hexval (lex:peek i)))
		(if (>= h 0) (next lex:hex (+ i 1) (+ (* v 16) h))
		(begin (set! lex:val v) i)))))

(define lex:octal (lambda (i v)
	(begin
		(define c (lex:peek i))
		(if (lex:octdigit? c) (next lex:octal (+ i 1) (+ (* v 8) (- c 48)))
		(begin (set! lex:val v) i)))))

;; number starting at i whose first digit is c: nonzero -> decimal,
;; 0x/0X -> hex, else octal (0 alone falls out of the octal loop as 0)
(define lex:number (lambda (i c)
	(if (!= c 48) (lex:decimal (+ i 1) (- c 48))
	(if (if (= (lex:peek (+ i 1)) 120) true (= (lex:peek (+ i 1)) 88))
		(lex:hex (+ i 2) 0)
	(lex:octal (+ i 1) 0)))))

;; index of the closing quote q, treating backslash as consuming the
;; next byte (so \" does not close), exactly as c4cc's scan
(define lex:strend (lambda (i q)
	(if (>= i lex:len) i
	(begin
		(define c (string:byte lex:src i))
		(if (= c q) i
		(if (= c 92) (next lex:strend (+ i 2) q)
		(next lex:strend (+ i 1) q)))))))

;; C limits an octal escape to three digits -- "\0012" is \001 then
;; '2' -- unlike lex:octal, which is a number scanner and runs to the
;; first non-digit. A hex escape really is unbounded in C, so \xHH
;; reuses lex:hex as-is.
(define lex:escoctal (lambda (i n v)
	(begin
		(define c (lex:peek i))
		(if (if (< n 3) (lex:octdigit? c) false)
			(next lex:escoctal (+ i 1) (+ n 1) (+ (* v 8) (- c 48)))
		(begin (set! lex:val v) i)))))

;; The escape at i, where i is the byte AFTER the backslash. Returns
;; the index just past the escape and leaves the decoded byte in the
;; lex:val mailbox -- the same contract as lex:hex/lex:octal, because
;; \xHH and \NNN are literally those scanners. The old fixed-width
;; (+ i 2) in lex:strdecode is what made multi-byte escapes impossible.
;; C's table, with or without -conforming (c4lc-design 14.20), as c4cc's
;; and c4fc's; anything else escaped is itself.
(define lex:escape2 (lambda (i)
	(begin
		(define c (lex:peek i))
		(if (if (= c 120) true (= c 88)) (lex:hex (+ i 1) 0)
		(if (lex:octdigit? c) (lex:escoctal i 0 0)
		(begin
			(set! lex:val
				(if (= c 110) 10
				(if (= c 116)  9
				(if (= c 114) 13
				(if (= c  97)  7
				(if (= c  98)  8
				(if (= c 102) 12
				(if (= c 118) 11
				c))))))))
			(+ i 1)))))))

;; a character constant's value from its N decoded bytes in buf: its last
;; byte, 0 to 255, as c4cc's; or -conforming, for 'ab' and longer, gcc's:
;; each byte shifted in from the right, the last four kept ('\x1aMED' is
;; 0x1a4d4544, Blood's demo signature)
(define lex:charval (lambda (buf n)
	(if (= n 0) 0
	(if (if (= n 1) true (not lex:conforming)) (string:byte buf (- n 1))
	(lex:charfold buf (if (> n 4) (- n 4) 0) n 0)))))
(define lex:charfold (lambda (buf i n v)
	(if (>= i n) v
	(next lex:charfold buf (+ i 1) n (+ (* v 256) (string:byte buf i))))))

;; \uXXXX and \UXXXXXXXX in a string (C99's universal character names,
;; -conforming): the character in UTF-8, as gcc writes it. The N hex digits
;; from i, or -1 where one is missing
(define lex:ucn (lambda (i n v)
	(if (= n 0) v
	(begin
		(define d (lex:hexval (lex:peek i)))
		(if (< d 0) -1
		(next lex:ucn (+ i 1) (- n 1) (+ (* v 16) d)))))))
;; character v in UTF-8 into buf at n: the length after
(define lex:utf8 (lambda (v buf n)
	(if (< v 128) (begin (string:byte! buf n v) (+ n 1))
	(if (< v 2048)
		(begin (string:byte! buf n (+ 192 (/ v 64)))
			(string:byte! buf (+ n 1) (+ 128 (bit:and v 63))) (+ n 2))
	(if (< v 65536)
		(begin (string:byte! buf n (+ 224 (/ v 4096)))
			(string:byte! buf (+ n 1) (+ 128 (bit:and (/ v 64) 63)))
			(string:byte! buf (+ n 2) (+ 128 (bit:and v 63))) (+ n 3))
	(begin (string:byte! buf n (+ 240 (/ v 262144)))
		(string:byte! buf (+ n 1) (+ 128 (bit:and (/ v 4096) 63)))
		(string:byte! buf (+ n 2) (+ 128 (bit:and (/ v 64) 63)))
		(string:byte! buf (+ n 3) (+ 128 (bit:and v 63))) (+ n 4)))))))

;; decode [i,end) into buf; returns the decoded length
(define lex:strdecode (lambda (i end buf n)
	(if (>= i end) n
	(begin
		(define c (string:byte lex:src i))
		(if (= c 92)
			;; -conforming: a backslash-newline in a string is nothing at all
			;; (C's phase 2). c4cc keeps the newline.
			(if (if lex:conforming (= (lex:peek (+ i 1)) 10) false)
				(next lex:strdecode (+ i 2) end buf n)
			(begin
				(define ud (if lex:conforming
					(if (= (lex:peek (+ i 1)) 117) 4 (if (= (lex:peek (+ i 1)) 85) 8 0)) 0))
				(define uv (if (> ud 0) (lex:ucn (+ i 2) ud 0) -1))
				(if (>= uv 0)
					(next lex:strdecode (+ (+ i 2) ud) end buf (lex:utf8 uv buf n))
				(begin
				(define j (lex:escape2 (+ i 1)))
				(string:byte! buf n lex:val)
				(next lex:strdecode j end buf (+ n 1))))))
		(begin
			(string:byte! buf n c)
			(next lex:strdecode (+ i 1) end buf (+ n 1))))))))

;; operator/punctuation at i (first byte c): kind atom or false;
;; consumed length in the lex:oplen mailbox. Compound assignments and
;; -> are L7 additions; c4cc's lexer never had them.
(define lex:op (lambda (i c)
	(begin
		(define d (lex:peek (+ i 1)))
		(define d2 (lex:peek (+ i 2)))
		(set! lex:oplen 1)
		(if (= c 61) (if (= d 61) (begin (set! lex:oplen 2) 'Eq) 'Assign)
		(if (= c 43) (if (= d 43) (begin (set! lex:oplen 2) 'Inc)
		             (if (= d 61) (begin (set! lex:oplen 2) 'AddA) 'Add))
		(if (= c 45) (if (= d 45) (begin (set! lex:oplen 2) 'Dec)
		             (if (= d 62) (begin (set! lex:oplen 2) 'Arrow)
		             (if (= d 61) (begin (set! lex:oplen 2) 'SubA) 'Sub)))
		(if (= c 33) (if (= d 61) (begin (set! lex:oplen 2) 'Ne) 'Not)
		(if (= c 60) (if (= d 61) (begin (set! lex:oplen 2) 'Le)
		             (if (= d 60)
		                 (if (= d2 61) (begin (set! lex:oplen 3) 'ShlA)
		                     (begin (set! lex:oplen 2) 'Shl))
		             'Lt))
		(if (= c 62) (if (= d 61) (begin (set! lex:oplen 2) 'Ge)
		             (if (= d 62)
		                 (if (= d2 61) (begin (set! lex:oplen 3) 'ShrA)
		                     (begin (set! lex:oplen 2) 'Shr))
		             'Gt))
		(if (= c 124) (if (= d 124) (begin (set! lex:oplen 2) 'Lor)
		              (if (= d 61) (begin (set! lex:oplen 2) 'OrA) 'Or))
		(if (= c 38) (if (= d 38) (begin (set! lex:oplen 2) 'Lan)
		             (if (= d 61) (begin (set! lex:oplen 2) 'AndA) 'And))
		(if (= c 94) (if (= d 61) (begin (set! lex:oplen 2) 'XorA) 'Xor)
		(if (= c 37) (if (= d 61) (begin (set! lex:oplen 2) 'ModA) 'Mod)
		(if (= c 42) (if (= d 61) (begin (set! lex:oplen 2) 'MulA) 'Mul)
		(if (= c 91) 'Brak
		(if (= c 63) 'Cond
		(if (= c 126) 'Tilde
		(if (= c 59) 'Semi
		(if (= c 58) 'Colon
		(if (= c 44) 'Comma
		(if (= c 40) 'Lparen
		(if (= c 41) 'Rparen
		(if (= c 123) 'Lbrace
		(if (= c 125) 'Rbrace
		(if (= c 93) 'Rbrak
		(if (= c 46) 'Dot
		false))))))))))))))))))))))))))

;; ---- floating-point literals (docs/c4-float.md) ----
;;
;; 1.5, .5, 1., 1e-3, 2.5f: a decimal literal with a point or an
;; exponent. It is a double unless it says f (float); l says double too.
;; The lexer turns it into its IEEE bits here, correctly rounded (to
;; nearest, ties to even, subnormals and all), so the parser and the
;; generator only ever see bit patterns: FNumF is a float's word, FNumD
;; a double's two 32-bit halves (LO HI). Hex floats are not read.
;;
;; The arithmetic is exact, on big integers held as lists of 16-bit
;; limbs, lowest first -- a 32-bit c4sp has no wider number than its
;; word, and this must give the same bits on both. The value is
;; DIGITS * 10^E10 = A / B; scaled by 2^s until the quotient has P+2
;; bits, it is divided one bit at a time, and the remainder is the
;; sticky bit.

(define lex:brev (lambda (l acc) (if (empty? l) acc (next lex:brev (tail l) (lex:cons (head l) acc)))))
(define lex:blimb (lambda (a i)
	(if (empty? a) 0 (if (= i 0) (head a) (next lex:blimb (tail a) (- i 1))))))
;; a * m + c, with m and c small
(define lex:bmul (lambda (a m c acc)
	(if (empty? a) (lex:brev (if (= c 0) acc (lex:cons c acc)) (list))
	(begin
		(define x (+ (* (head a) m) c))
		(next lex:bmul (tail a) m (bit:shr x 16) (lex:cons (bit:and x 65535) acc))))))
(define lex:bpow10 (lambda (a n) (if (<= n 0) a (next lex:bpow10 (lex:bmul a 10 0 (list)) (- n 1)))))
(define lex:bzeros (lambda (w a) (if (<= w 0) a (next lex:bzeros (- w 1) (lex:cons 0 a)))))
(define lex:bshlb (lambda (a s c acc)
	(if (empty? a) (lex:brev (if (= c 0) acc (lex:cons c acc)) (list))
	(begin
		(define x (bit:or (bit:shl (head a) s) c))
		(next lex:bshlb (tail a) s (bit:shr x 16) (lex:cons (bit:and x 65535) acc))))))
(define lex:bshl (lambda (a n)
	(begin
		(define w (/ n 16))
		(lex:bzeros w (lex:bshlb a (- n (* w 16)) 0 (list))))))
(define lex:bdrop (lambda (a w) (if (<= w 0) a (if (empty? a) a (next lex:bdrop (tail a) (- w 1))))))
(define lex:bshrb (lambda (a s acc)
	(if (empty? a) (lex:brev acc (list))
	(begin
		(define nx (if (empty? (tail a)) 0 (head (tail a))))
		(next lex:bshrb (tail a) s
			(lex:cons (bit:and (bit:or (bit:shr (head a) s) (bit:shl nx (- 16 s))) 65535) acc))))))
(define lex:bshr (lambda (a n)
	(begin
		(define w (/ n 16))
		(lex:bshrb (lex:bdrop a w) (- n (* w 16)) (list)))))
(define lex:bits16 (lambda (x n) (if (= x 0) n (next lex:bits16 (bit:shr x 1) (+ n 1)))))
(define lex:bbitlen (lambda (a) (lex:bbitlen/2 a 0 0)))
(define lex:bbitlen/2 (lambda (a i best)
	(if (empty? a) best
	(next lex:bbitlen/2 (tail a) (+ i 1)
		(if (= (head a) 0) best (+ (* i 16) (lex:bits16 (head a) 0)))))))
(define lex:btake (lambda (a n acc)
	(if (<= n 0) acc
	(next lex:btake (if (empty? a) a (tail a)) (- n 1) (lex:cons (if (empty? a) 0 (head a)) acc)))))
;; highest limb first, the same length
(define lex:bcmpr (lambda (a b)
	(if (empty? a) 0
	(if (< (head a) (head b)) -1
	(if (> (head a) (head b)) 1
	(next lex:bcmpr (tail a) (tail b)))))))
(define lex:bcmp (lambda (a b)
	(begin
		(define la (lex:bbitlen a))
		(define lb (lex:bbitlen b))
		(if (< la lb) -1
		(if (> la lb) 1
		(begin
			(define n (/ (+ la 15) 16))
			;; lex:btake leaves the limbs highest first
			(lex:bcmpr (lex:btake a n (list)) (lex:btake b n (list)))))))))
;; a - b, a >= b
(define lex:bsub (lambda (a b brw acc)
	(if (empty? a) (lex:brev acc (list))
	(begin
		(define x (- (- (head a) (if (empty? b) 0 (head b))) brw))
		(next lex:bsub (tail a) (if (empty? b) b (tail b)) (if (< x 0) 1 0)
			(lex:cons (if (< x 0) (+ x 65536) x) acc))))))
(define lex:bbit (lambda (a k)
	(bit:and (bit:shr (lex:blimb a (/ k 16)) (- k (* 16 (/ k 16)))) 1)))
;; any bit set below bit k?
(define lex:blow? (lambda (a k)
	(if (<= k 0) false (!= (lex:bcmp (lex:bshl (lex:bshr a k) k) a) 0))))
(define lex:bword (lambda (a i)
	(bit:or (lex:blimb a (* 2 i)) (bit:shl (lex:blimb a (+ (* 2 i) 1)) 16))))
(define lex:bdigits (lambda (s i acc)
	(if (>= i (length s)) acc
	(next lex:bdigits s (+ i 1) (lex:bmul acc 10 (- (string:byte s i) 48) (list))))))

;; DIGITS * 10^E10 in a format of P significant bits, exponents EMIN..EMAX:
;; (BIASEDEXP FRACTION), the fraction a big integer below 2^(P-1)
(define lex:fpconv (lambda (ds e10 p emin emax)
	(begin
		(define m (lex:bdigits ds 0 (list 0)))
		(define nd (length ds))
		(if (= (lex:bbitlen m) 0) (list 0 (list 0))
		;; far out of range either way: skip the huge powers of ten
		(if (> (+ e10 nd) 400) (list (+ (* 2 emax) 1) (list 0))
		(if (< (+ e10 nd) -400) (list 0 (list 0))
		(begin
			(define a (if (>= e10 0) (lex:bpow10 m e10) m))
			(define b (if (>= e10 0) (list 1) (lex:bpow10 (list 1) (- 0 e10))))
			(lex:fpscale a b (- (+ p 1) (- (lex:bbitlen a) (lex:bbitlen b))) p emin emax))))))))
(define lex:fpscale (lambda (a b s p emin emax)
	(begin
		(define a2 (if (>= s 0) (lex:bshl a s) a))
		(define b2 (if (>= s 0) b (lex:bshl b (- 0 s))))
		(if (>= (lex:bcmp a2 (lex:bshl b2 (+ p 2))) 0) (next lex:fpscale a b (- s 1) p emin emax)
		(if (< (lex:bcmp a2 (lex:bshl b2 (+ p 1))) 0) (next lex:fpscale a b (+ s 1) p emin emax)
		(lex:fpdiv a2 b2 (+ p 1) (list 0) s p emin emax))))))
;; the quotient, a bit at a time from bit I down
(define lex:fpdiv (lambda (a b i q s p emin emax)
	(if (< i 0) (lex:fpround q (> (lex:bbitlen a) 0) (- (+ p 1) s) p emin emax)
	(begin
		(define bi (lex:bshl b i))
		(if (>= (lex:bcmp a bi) 0)
			(next lex:fpdiv (lex:bsub a bi 0 (list)) b (- i 1) (lex:bmul q 2 1 (list)) s p emin emax)
		(next lex:fpdiv a b (- i 1) (lex:bmul q 2 0 (list)) s p emin emax))))))
;; Q has P+2 bits and the value is Q * 2^(E-P-1): round it into the format
(define lex:fpround (lambda (q sticky e p emin emax)
	(if (> e emax) (list (+ (* 2 emax) 1) (list 0))
	(if (>= e emin)
		(begin
			(define keep (lex:bshr q 2))
			(define up (if (= (lex:bbit q 1) 1)
				(if (= (lex:bbit q 0) 1) true (if sticky true (= (lex:bbit keep 0) 1))) false))
			(define k2 (if up (lex:bmul keep 1 1 (list)) keep))
			(if (> (lex:bbitlen k2) p)
				(if (>= e emax) (list (+ (* 2 emax) 1) (list 0))
				(list (+ (+ e 1) emax) (list 0)))
			(list (+ e emax) (lex:bsub k2 (lex:bshl (list 1) (- p 1)) 0 (list)))))
	(begin
		;; subnormal: the units are 2^(EMIN-P+1)
		(define drop (+ 2 (- emin e)))
		(define keep (lex:bshr q drop))
		(define up (if (= (lex:bbit q (- drop 1)) 1)
			(if (lex:blow? q (- drop 1)) true (if sticky true (= (lex:bbit keep 0) 1))) false))
		(define k2 (if up (lex:bmul keep 1 1 (list)) keep))
		(if (>= (lex:bbitlen k2) p) (list 1 (list 0))
		(list 0 k2)))))))

(define lex:fpbits32 (lambda (ds e10)
	(begin
		(define r (lex:fpconv ds e10 24 -126 127))
		(bit:or (bit:shl (head r) 23) (lex:bword (index r 1) 0)))))
;; (LO HI)
(define lex:fpbits64 (lambda (ds e10)
	(begin
		(define r (lex:fpconv ds e10 53 -1022 1023))
		(list (lex:bword (index r 1) 0)
			(bit:or (bit:shl (head r) 20) (lex:bword (index r 1) 1))))))

;; the scan: does a float literal start at i (a digit, or a point and a
;; digit)? Its digits, power of ten and suffix go to the mailboxes below
(define lex:fds "")
(define lex:fe10 0)
(define lex:ff false)
(define lex:digend (lambda (i) (if (lex:digit? (lex:peek i)) (next lex:digend (+ i 1)) i)))
(define lex:expat? (lambda (k)
	(if (if (= (lex:peek k) 101) true (= (lex:peek k) 69))
		(if (lex:digit? (lex:peek (+ k 1))) true
		(if (if (= (lex:peek (+ k 1)) 43) true (= (lex:peek (+ k 1)) 45))
			(lex:digit? (lex:peek (+ k 2))) false))
	false)))
(define lex:fpstart? (lambda (i c)
	(if (= c 46) (lex:digit? (lex:peek (+ i 1)))
	(if (if (= c 48) (if (= (lex:peek (+ i 1)) 120) true (= (lex:peek (+ i 1)) 88)) false) false
	(begin
		(define k (lex:digend i))
		(if (= (lex:peek k) 46) true (lex:expat? k)))))))
(define lex:fpscan (lambda (i)
	(begin
		(define k (lex:digend i))
		(define ip (string:substr lex:src i (- k i)))
		(define fs (if (= (lex:peek k) 46) (+ k 1) k))
		(define fe (lex:digend fs))
		(define fp (string:substr lex:src fs (- fe fs)))
		(define x0 (if (lex:expat? fe) (+ fe 1) fe))
		(define neg (= (lex:peek x0) 45))
		;; (no exponent, no sign: in 1.0-x the - is the expression's)
		(define x1 (if (= x0 fe) x0 (if (if (= (lex:peek x0) 43) true neg) (+ x0 1) x0)))
		(define x2 (if (= x0 fe) x1 (lex:decimal x1 0)))
		(define ev (if (= x0 fe) 0 (if neg (- 0 lex:val) lex:val)))
		(define sc (lex:peek x2))
		(set! lex:ff (if (= sc 102) true (= sc 70)))
		(set! lex:fds (lex:fpstrip (+ ip fp) 0))
		(set! lex:fe10 (- ev (length fp)))
		(if (if lex:ff true (if (= sc 108) true (= sc 76))) (+ x2 1) x2))))
;; the digits less their leading zeros ("0" stays a zero)
(define lex:fpstrip (lambda (s i)
	(if (>= i (length s)) "0"
	(if (= (string:byte s i) 48) (next lex:fpstrip s (+ i 1))
	(string:substr s i (- (length s) i))))))
(define lex:fptoken (lambda (line)
	(if lex:ff (list 'FNumF (lex:fpbits32 lex:fds lex:fe10) line)
	(list 'FNumD (lex:fpbits64 lex:fds lex:fe10) line))))

;; Preprocessing numbers (C 6.4.8, c4lc-design 14.22), in preprocessor
;; mode. A digit (or . and a digit) takes every letter, digit, _ and .
;; after it, and a sign after e E p P, into ONE token, number or not:
;; 3des_tab is one, so ## pastes it whole and no macro is looked for in
;; it. Only a spelling that goes on past the number the scanners read
;; becomes a PpNum, its value that spelling; every real number keeps its
;; own kind and value. 0xe+1 is such a spelling by C's rule, and an error
;; in gcc; here it stays 0xe + 1, as it always was. c4fc's T-NUM is the
;; same.
;; the end of the token that starts at I, its number ending at E
(define lex:ppnum (lambda (i e)
	(if (if lex:pp (lex:ppnumc? (lex:peek e)) false) (lex:ppend (+ i 1)) e)))
(define lex:ppnumc? (lambda (c) (if (= c 46) true (lex:ident? c))))
(define lex:ppexp? (lambda (c)
	(if (if (= c 101) true (= c 69)) true (if (= c 112) true (= c 80)))))
(define lex:ppend (lambda (k)
	(begin
		(define c (lex:peek k))
		(if (lex:ppnumc? c) (next lex:ppend (+ k 1))
		(if (if (if (= c 43) true (= c 45)) (lex:ppexp? (lex:peek (- k 1))) false)
			(next lex:ppend (+ k 1))
		k)))))
;; is what comes before k, on its line, a '#'? Then the word at k + 1 is a
;; directive's name
(define lex:afterhash? (lambda (k)
	(if (< k 0) false
	(if (if (= (string:byte lex:src k) 32) true (= (string:byte lex:src k) 9)) (next lex:afterhash? (- k 1))
	(= (string:byte lex:src k) 35)))))

;; ---- main loop ----

(define lex:go (lambda (i line acc)
	(if (>= i lex:len)
		(lex:reverse (lex:cons (list 'Eof 0 line) acc))
	(begin
		(define c (string:byte lex:src i))
		(define j (+ i 1))
		(if (if (= c 92) (> (lex:eolen j) 0) false)
			;; backslash-newline: splice, same logical line -- which is how
			;; the preprocessor finds where a directive ends -- and counted,
			;; so the line after it is the line it is (and __LINE__ too)
			(begin
				(set! lex:splice (+ lex:splice 1))
				(next lex:go (+ j (lex:eolen j)) line acc))
		(if (= c 10)
			(begin
				(set! lex:want-header false)
				(define sp lex:splice)
				(set! lex:splice 0)
				(set! lex:white true)
				(next lex:go j (+ line (+ 1 sp)) acc))
		(if (<= c 32) (begin (set! lex:white true) (next lex:go j line acc))
		(if (= c 35)
			(if lex:pp
				;; '##' is one token: the paste operator. A lone '#'
				;; is either a directive introducer or stringize --
				;; the preprocessor tells them apart by position.
				(if (lex:hash2? j)
					(next lex:go (+ j 1) line (lex:emit (list 'HashHash 0 line) false acc))
				(next lex:go j line (lex:emit (list 'Hash 0 line) false acc)))
			(begin
				(define pk (lex:pragmapack j))
				(if pk (next lex:go pk line (lex:cons (list 'PragmaPack 0 line) acc))
				(next lex:go (lex:skipline j) (if lex:locs (lex:marker j line) line) acc))))
		(if (if lex:want-header (= c 60) false)
			;; #include <name>: one token, not a stream of operators. Its
			;; fourth field, 1, tells the preprocessor it was <...>, which
			;; is searched along -I only, never beside the including file.
			(begin
				(define e (lex:hdrend j))
				(set! lex:want-header false)
				(next lex:go (+ e 1) line (lex:emit
					(list 'Str (string:substr lex:src j (- e j)) line 1) false acc)))
		;; L'x', a wide character constant: the character's value, as
		;; 'x' (libc's wchar_t is the C locale's byte: wchar.c), and
		;; spelled with its L. c4fc's lex.f T-WCHAR the same.
		(if (if (= c 76) (= (lex:peek j) 39) false)
			(begin
				(define e (lex:strend (+ j 1) 39))
				(define buf (string:alloc (- e (+ j 1))))
				(define n (lex:strdecode (+ j 1) e buf 0))
				(next lex:go (+ e 1) line (lex:emit
					(list 'Num (lex:charval buf n) line)
					(lex:text i (+ e 1)) acc)))
		;; L"...", a wide string: WStr, its bytes as a Str's are (one
		;; wchar_t a byte, c4lc-parse's p:strlit), spelled with its L
		;; (c4lc-design 14.28). c4fc's lex.f T-WSTR the same.
		(if (if (= c 76) (= (lex:peek j) 34) false)
			(begin
				(define e (lex:strend (+ j 1) 34))
				(define buf (string:alloc (- e (+ j 1))))
				(define n (lex:strdecode (+ j 1) e buf 0))
				(next lex:go (+ e 1) line (lex:emit
					(list 'WStr (string:substr buf 0 n) line)
					(lex:text i (+ e 1)) acc)))
		(if (lex:identstart? c)
			(begin
				(define e (lex:identend j))
				(define name (string:substr lex:src i (- e i)))
				(define kw (if lex:pp false
					(if (lex:kwlook lex:keywords name) (lex:kwlook lex:keywords name)
						(lex:kwlook lex:keywords2 name))))
				;; arm the <...> header scan; cleared at end of line.
				;; Only after a '#': "include" is a name like any
				;; other, and `include && count < 2` (vim's
				;; textobject.c) is no header. #include_next's too
				;; (c4lc-design 14.33)
				(if lex:pp
					(if (if (= name "include") true (= name "include_next"))
						(set! lex:want-header (lex:afterhash? (- i 1))) nil) nil)
				;; In pp mode an identifier carries a fourth field: 1
				;; when '(' TOUCHES it. That single bit is what
				;; separates "#define ADD(a,b) ..." (function-like)
				;; from "#define TWO (x + y)" (object-like whose body
				;; happens to start with a paren) -- the standard
				;; draws the line at the space, so the lexer must be
				;; the one to notice it.
				(next lex:go e line (lex:emit
					(if kw (list kw 0 line)
						(if lex:pp
							(list 'Id name line (if (lex:lparen? e) 1 0))
						(list 'Id name line))) false acc)))
		(if (lex:fpstart? i c)
			(begin
				(define fend (lex:fpscan i))
				(define fpe (lex:ppnum i fend))
				(next lex:go fpe line (lex:emit
					(if (> fpe fend) (list 'PpNum (lex:text i fpe) line) (lex:fptoken line))
					(lex:text i fpe) acc)))
		(if (lex:digit? c)
			(begin
				(define e0 (lex:number i c))
				(define e (lex:suffix e0 0 0))
				(define wide (lex:wide? i c e0))
				(define pe (lex:ppnum i e))
				(next lex:go pe line
					(lex:emit
						(if (> pe e) (list 'PpNum (lex:text i pe) line)
						(if (if lex:cnums true (if lex:chex (= c 48) false)) (lex:ctok wide (!= c 48) line)
						(if wide
							(list (if (= lex:sfx 0) 'NumLL 'NumULL) (list lex:wlo lex:whi) line)
						(list (if (= lex:sfx 0) (lex:numk) (if (= lex:sfx 1) 'NumU 'NumUL))
							lex:val line)))) (lex:text i pe) acc)))
		(if (= c 47)
			(if (= (lex:peek j) 47)
				(begin (set! lex:white true) (next lex:go (lex:skipline (+ j 1)) line acc))
			(if (= (lex:peek j) 42)
				(begin
					(define r (lex:skipblock (+ j 1) line))
					(set! lex:white true)
					(next lex:go (head r) (index r 1) acc))
			(if (= (lex:peek j) 61)
				(next lex:go (+ j 1) line (lex:emit (list 'DivA 0 line) false acc))
			(next lex:go j line (lex:emit (list 'Div 0 line) false acc)))))
		(if (= c 34)
			(begin
				(define e (lex:strend j 34))
				(define buf (string:alloc (- e j)))
				(define n (lex:strdecode j e buf 0))
				(next lex:go (+ e 1) line (lex:emit
					(list 'Str (string:substr buf 0 n) line) (lex:text i (+ e 1)) acc)))
		(if (= c 39)
			(begin
				(define e (lex:strend j 39))
				(define buf (string:alloc (- e j)))
				(define n (lex:strdecode j e buf 0))
				(next lex:go (+ e 1) line (lex:emit
					(list 'Num (lex:charval buf n) line)
					(lex:text i (+ e 1)) acc)))
		(begin
			(define k (lex:op i c))
			(if k
				(next lex:go (+ i lex:oplen) line
					(lex:emit (list k 0 line) false acc))
			(next lex:go j line acc))))))))))))))))))))  ;; unknown byte: skip, as c4cc

;; ---- entry points ----

(define lex:string (lambda (src) (lex:string-at src 0)))
;; BASE: the location of the line before the first (file * 2^20)
(define lex:string-at (lambda (src base)
	(begin
		(set! lex:src src)
		(set! lex:len (length src))
		(set! lex:splice 0)
		(set! lex:white false)
		(lex:go 0 (+ base 1) (list)))))

;; under -g a file's locations carry its number
(define lex:file (lambda (path)
	(begin
		(define src (file:read (file:path path)))
		(lex:string-at src (if lex:locs (* lex:LOCF (lex:fileno (+ "" path) src)) 0)))))

)
