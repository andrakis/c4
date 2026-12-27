\ c4fc pp.f -- the C preprocessor (c4lc L9).
\
\ It works on TOKENS, not text, which is the only way macro expansion is
\ correct: lex.f in PPMODE hands back '#' and '##' as tokens, splices
\ backslash-newlines, and returns a <header> name as one Str token. A
\ directive runs from a Hash to the end of its LINE, which is why the
\ splicing matters -- and why every token carries the serial of the
\ buffer it came from as well as its line, since after an #include two
\ files' line numbers sit next to each other on one stream.
\
\ THE STREAM IS A STACK. c4lc splices an expansion onto the front of a
\ cons list and walks the result; here the pending tokens live in a
\ vector used as a stack, top first, and "push back so it is rescanned"
\ is one V,. #include is the same operation with a whole file's tokens.
\
\ Three tables and a walk, as everywhere else in c4fc: DIRECTIVE rows,
\ BINOP rows for the #if grammar, and SPELL rows for the one job that
\ needs a token's text back (# and ##). Adding #warning is one row.
\
\ Deliberate divergences from c4lc's preprocessor, all in the direction
\ of what C says, all documented in docs/c4fc-design.md. In M7b c4lc
\ caught up on all of them: TAKEN, defined(X), the including file's
\ directory, the blue paint below, and a function-like macro name with
\ no '(' after it standing for itself. Variadic macros (`...`,
\ __VA_ARGS__, GNU `name...` and `, ## __VA_ARGS__`) came in together.

\ -- small helpers ------------------------------------------------------

: PP-STR ( a u -- a' u )  {: a u | d -- a' u :}
   u 1+ ALLOT: TO d  a d u MOVE  d u ;
: V-CLEAR ( v -- )  0 SWAP v.len ! ;
: V-TAIL ( v i -- v' ) {: v i | r -- r :}     \ a fresh vector of v[i..]
   16 NEW-VEC TO r
   v V# i ?DO I v V@ r V, LOOP
   r ;
: V-NOEOF ( v -- v )                          \ drop a trailing Eof
   DUP V# 0> IF
      DUP DUP V# 1- SWAP V@ t.kind @ Eof = IF DUP DUP V# 1- SWAP v.len ! THEN
   THEN ;
: TOK-COPY ( t -- t' ) {: t | n -- n :}
   TOK ALLOT: TO n  t n TOK MOVE  n ;

\ Where an error is (E1, C10): .AT prints " at FILE:LINE" of the token
\ being read, after a message and before its .AT CR ABORT. The preprocessor's
\ walk keeps its token in WHERE-T; parse.f's (.AT) reads the parser's
\ cursor while PARSING. A token of no line (a marker, a token c4fc made
\ itself) or the Eof says nothing.
VARIABLE WHERE-T   0 WHERE-T !
DEFER .AT
CREATE NB2 24 ALLOT   VARIABLE NB2P
: N>TEXT ( n -- a u )
   DUP 0< >R  R@ IF NEGATE THEN
   NB2 24 + NB2P !
   BEGIN -1 NB2P +!  DUP 10 MOD 48 + NB2P @ C!  10 /  DUP 0= UNTIL DROP
   R> IF -1 NB2P +! 45 NB2P @ C! THEN
   NB2P @  NB2 24 + OVER - ;

\ -- include search paths -----------------------------------------------

32 CONSTANT PATH-MAX
CREATE PPATHA PATH-MAX CELLS ALLOT
CREATE PPATHU PATH-MAX CELLS ALLOT
VARIABLE #PATHS   0 #PATHS !
: PP-PATH ( a u -- )  {: a u -- :}          \ one -I directory
   #PATHS @ PATH-MAX >= IF ." c4fc: too many -I paths" .AT CR ABORT THEN
   a u PP-STR  #PATHS @ CELLS PPATHU + !  #PATHS @ CELLS PPATHA + !
   1 #PATHS +! ;

\ -- the macro table ----------------------------------------------------
\ m.params is 0 for an object-like macro and a vector of parameter name
\ tokens otherwise -- an EMPTY vector is `#define f() ...`, which is not
\ the same thing and expanded f() to the body with a stray "()" behind
\ it the day the two were conflated.

\ m.var is true for a variadic macro, whose last parameter is the
\ variable part: __VA_ARGS__ for `...`, or the name of GNU `name...`.
BEGIN-STRUCTURE MAC
   FIELD: m.name  FIELD: m.nlen  FIELD: m.hash
   FIELD: m.params  FIELD: m.body  FIELD: m.busy  FIELD: m.var
END-STRUCTURE

CREATE MACROS VEC ALLOT
: M-HASH ( a u -- h )  DUP 8 LSHIFT SWAP 0> IF SWAP C@ + ELSE SWAP DROP THEN ;
: MAC-FIND ( a u -- mac|0 ) {: a u | h m -- r :}
   a u M-HASH TO h
   MACROS V# 0 ?DO
      I MACROS V@ TO m
      m m.hash @ h = IF
         a u  m m.name @ m m.nlen @ BYTES2= IF m UNLOOP EXIT THEN
      THEN
   LOOP 0 ;
: MAC-UNDEF ( a u -- ) {: a u | m j -- :}
   0 TO j
   MACROS V# 0 ?DO
      I MACROS V@ TO m
      a u m m.name @ m m.nlen @ BYTES2= 0= IF m j MACROS V!  j 1+ TO j THEN
   LOOP
   j MACROS v.len ! ;
: MAC-DEF ( a u params body -- ) {: a u p b | m -- :}
   a u MAC-UNDEF
   MAC ALLOT: TO m
   a u PP-STR m m.nlen ! m m.name !
   a u M-HASH m m.hash !
   p m m.params !  b m m.body !  0 m m.busy !  0 m m.var !
   m MACROS V, ;
: MAC-DEFINED? ( a u -- f )  MAC-FIND 0<> ;

\ -- the token stream ---------------------------------------------------

VARIABLE PPIN                            \ pending tokens; top = next
VARIABLE PPOUT                           \ where survivors go
: PP#     ( -- n )  PPIN @ V# ;
: PP-TOP  ( -- t )  PPIN @ DUP V# 1- SWAP V@ ;
: PP-DROP ( -- )    PPIN @ DUP V# 1- SWAP v.len ! ;
: PP-POP  ( -- t )  PP-TOP PP-DROP ;
: PP-PUSH ( t -- )  PPIN @ V, ;
: PP-EMIT ( t -- )  PPOUT @ V, ;
: PP-PUSHV ( v -- ) {: v -- :}           \ reversed, so v[0] pops first
   v V# 0 ?DO  v V# 1- I -  v V@ PP-PUSH  LOOP ;

\ An EndMac marker carries the macro it closes: when it surfaces, that
\ macro's own expansion has been fully rescanned and it may expand again.
: MARK ( m -- t ) {: m | t -- t :}
   TOK ALLOT: TO t  EndMac t t.kind !  m t t.val !
   0 t t.len !  0 t t.line !  0 t t.adj !  0 t t.file !  0 t t.su !  t ;
: PP-UNMARK ( t -- )  t.val @ ?DUP IF 0 SWAP m.busy ! THEN ;
\ A name met while its macro is busy is painted for good (C99 6.10.3.4p2,
\ gcc's NO_EXPAND): ADJ-BLUE in its t.adj, beside the lexer's bits.
\ Without it, a name that went through an argument came out plain once
\ the argument's own markers had surfaced, and the rescan expanded it
\ again -- ping.c's `#define hostname (G.hostname)`, G a macro too, in
\ xhost2sockaddr(hostname, 0). Tokens are copied (RELINE) before they
\ enter the stream, so painting one in place touches no macro's body.
\ c4lc-pp's pp:blue.
4 CONSTANT ADJ-BLUE
: BLUE? ( t -- f )  t.adj @ ADJ-BLUE AND ;
\ the macro an Id names, or 0 if none may expand: a busy one paints it
: EXPANDABLE ( t -- m|0 ) {: t | m -- m :}
   t BLUE? IF 0 EXIT THEN
   t t.val @ t t.len @ MAC-FIND TO m
   m IF m m.busy @ IF t t.adj @ ADJ-BLUE OR t t.adj !  0 TO m THEN THEN
   m ;
: PP-SETTLE ( -- )                       \ retire any markers on top
   BEGIN PP# 0> IF PP-TOP t.kind @ EndMac = ELSE 0 THEN WHILE
      PP-POP PP-UNMARK
   REPEAT ;

\ -- spelling a token back into text ------------------------------------
\ Needed by # and ## and by nothing else.  SPELL <kind> <text>.

CREATE SPBUF 1024 ALLOT   VARIABLE SPB   0 SPB !
CREATE SPOFF KIND-MAX CELLS ALLOT
CREATE SPLEN KIND-MAX CELLS ALLOT
: SPELL-ZERO KIND-MAX 0 ?DO 0 I CELLS SPLEN + ! LOOP ; SPELL-ZERO
: SPELL ( "kind" "text" -- ) {: | k a u -- :}
   BL WORD FIND 0= IF ." pp: SPELL: unknown kind" .AT CR ABORT THEN
   EXECUTE TO k
   BL WORD COUNT TO u TO a
   SPB @ k CELLS SPOFF + !   u k CELLS SPLEN + !
   a SPBUF SPB @ + u MOVE   u SPB +! ;

SPELL Lparen (   SPELL Rparen )   SPELL Lbrace {   SPELL Rbrace }
SPELL Brak [     SPELL Rbrak ]    SPELL Semi ;     SPELL Comma ,
SPELL Dot .      SPELL Arrow ->   SPELL Assign =   SPELL Eq ==
SPELL Ne !=      SPELL Lt <       SPELL Gt >       SPELL Le <=
SPELL Ge >=      SPELL Add +      SPELL Sub -      SPELL Mul *
SPELL Div /      SPELL Mod %      SPELL And &      SPELL Or |
SPELL Xor ^      SPELL Not !      SPELL Tilde ~    SPELL Lan &&
SPELL Lor ||     SPELL Shl <<     SPELL Shr >>     SPELL Inc ++
SPELL Dec --     SPELL Cond ?     SPELL Colon :    SPELL Hash #
SPELL HashHash ##
SPELL AddA +=    SPELL SubA -=    SPELL MulA *=    SPELL DivA /=
SPELL ModA %=    SPELL ShlA <<=   SPELL ShrA >>=   SPELL AndA &=
SPELL OrA |=     SPELL XorA ^=
SPELL Int int    SPELL Char char  SPELL Void void  SPELL If if      SPELL Else else
SPELL While while SPELL For for   SPELL Return return
SPELL Sizeof sizeof   SPELL Struct struct   SPELL Union union
SPELL Enum enum  SPELL Static static  SPELL Extern extern
SPELL Typedef typedef SPELL Break break    SPELL Continue continue
SPELL Switch switch   SPELL Case case      SPELL Default default
SPELL Do do      SPELL Attribute __attribute__
SPELL Constructor constructor  SPELL Destructor destructor

\ a string's value as a literal: in quotes, its " and \ escaped
: PP-QUOTE ( a u -- a' u' ) {: a u | d n c -- a' u' :}
   u 2* 2 + ALLOT: TO d   34 d C!  1 TO n
   u 0 ?DO
      a I + C@ TO c
      c 34 = c 92 = OR IF 92 d n + C!  n 1+ TO n THEN
      c d n + C!  n 1+ TO n
   LOOP
   34 d n + C!  d n 1+ ;
\ A literal is spelled as the source spelled it (t.sa/t.su, lex.f): a
\ string or character constant with its quotes, a number in its own base
\ with its suffix. Only one pp made itself (# and __LINE__, __FILE__)
\ is spelled from its value -- c4lc-pp.lisp's pp:spell.
: PP-SPELL ( t -- a u ) {: t | k -- a u :}
   t t.su @ IF t t.sa @ t t.su @ EXIT THEN
   t t.kind @ TO k
   k Id  = IF t t.val @ t t.len @ EXIT THEN
   k Str = IF t t.val @ t t.len @ PP-QUOTE EXIT THEN
   k NUMK? IF t t.val @ N>TEXT EXIT THEN
   k CELLS SPOFF + @ SPBUF +  k CELLS SPLEN + @ ;

CREATE SPL 8192 ALLOT   VARIABLE SPLN
: SPL-RESET ( -- )  0 SPLN ! ;
: SPL+ ( a u -- )
   DUP SPLN @ + 8192 > IF ." c4fc: stringize buffer full" .AT CR ABORT THEN
   DUP >R  SPL SPLN @ +  SWAP MOVE  R> SPLN +! ;
\ #x: one space wherever the source had white space between two of the
\ argument's tokens, none elsewhere (C 6.10.3.2, and gcc). A literal's
\ spelling goes in as it is, quotes and backslashes too: the string's
\ VALUE is that text.
: PP-SPELL-LIST ( v -- a u ) {: v -- a u :}
   SPL-RESET
   v V# 0 ?DO
      I 0> IF I v V@ t.adj @ ADJ-WHITE AND IF S"  " SPL+ THEN THEN
      I v V@ PP-SPELL SPL+
   LOOP
   SPL SPLN @ PP-STR ;
: STR-TOK ( a u t -- t' ) {: a u t | n -- n :}   \ a Str token at t's place
   TOK ALLOT: TO n
   Str n t.kind !  a n t.val !  u n t.len !
   t t.line @ n t.line !  0 n t.adj !  t t.file @ n t.file !  0 n t.su !  n ;
\ a ## b: splice the spellings and lex the result, which is how a paste
\ can make an identifier, a number or an operator without pp knowing
\ which it made.
: PP-PASTE ( ta tb -- v )
   SPL-RESET  SWAP PP-SPELL SPL+  PP-SPELL SPL+
   SPL SPLN @ LEX-STR>V V-NOEOF ;

\ -- the #if values -----------------------------------------------------
\ C's #if (6.10.1) works in intmax_t, or in uintmax_t where an operand
\ is unsigned: 64 bits, whatever the cell. A value is a record of five
\ cells: its unsigned flag, then its four 16-bit limbs, low first, each
\ 0 to 65535, which a 32-bit cell (c4th in C4DOS) carries and adds
\ without overflow. The records come from a pool each #if starts again.
\ A literal is read again from its spelling, so it has all of its 64
\ bits; it is unsigned with a u, or when it is past INTMAX_MAX. The
\ same as c4lc-pp.lisp's pp:i words (docs/busybox-port.md section 9).

5 CELLS CONSTANT IV
2048 CONSTANT IV-MAX
CREATE IVS IV-MAX IV * ALLOT   VARIABLE #IV   0 #IV !
\ above 0 in an arm that && || or ?: has decided is not evaluated, where
\ a division by zero is no error
VARIABLE ESKIP   0 ESKIP !
: IV-NEW ( -- x )
   #IV @ IV-MAX < 0= IF ." c4fc: #if: the expression is too long" .AT CR ABORT THEN
   #IV @ IV * IVS +  1 #IV +! ;
: IV@ ( x k -- n )  1+ CELLS + @ ;
: IV! ( n x k -- )  1+ CELLS + ! ;
: IV-SMALL ( n -- x ) {: n | x -- x :}     \ 0 <= n < 65536, signed
   IV-NEW TO x  0 x !  n x 0 IV!  0 x 1 IV!  0 x 2 IV!  0 x 3 IV!  x ;
: IV-BOOL ( f -- x )  0<> 1 AND IV-SMALL ;
: IV-DUP ( x -- y )  IV-NEW DUP >R IV MOVE R> ;
: IV-NZ? ( x -- f ) {: x -- f :}  x 0 IV@ x 1 IV@ OR x 2 IV@ OR x 3 IV@ OR 0<> ;
: IV-NEG? ( x -- f ) {: x -- f :}  x @ 0=  x 3 IV@ 32768 < 0=  AND ;
\ a cell as a value: sign-extended from the cell's width (u 0), or not
: IV-CELL ( n u -- x ) {: n u | x -- x :}
   IV-NEW TO x  u x !
   n 65535 AND x 0 IV!  n 16 RSHIFT 65535 AND x 1 IV!
   1 CELLS 4 = IF
      u 0= n 0< AND IF 65535 ELSE 0 THEN  DUP x 2 IV!  x 3 IV!
   ELSE
      n 32 RSHIFT 65535 AND x 2 IV!  n 48 RSHIFT 65535 AND x 3 IV!
   THEN x ;
\ limbs of up to 17 bits, their carries passed up, the last one dropped
: IV-CARRY ( x -- ) {: x | c -- :}
   0 TO c  4 0 DO  x I IV@ c +  DUP 16 RSHIFT TO c  65535 AND x I IV!  LOOP ;

\ -- arithmetic, mod 2^64: the ! words change x in place
: IV-ADD! ( y x -- ) {: y x -- :}
   4 0 DO  x I IV@ y I IV@ +  x I IV!  LOOP  x IV-CARRY ;
: IV-NOT! ( x -- ) {: x -- :}  4 0 DO  65535 x I IV@ -  x I IV!  LOOP ;
: IV-NEG! ( x -- ) {: x -- :}  x IV-NOT!  x 0 IV@ 1+ x 0 IV!  x IV-CARRY ;
: IV-SHL1! ( x -- ) {: x -- :}  4 0 DO  x I IV@ DUP +  x I IV!  LOOP  x IV-CARRY ;
\ >> 1, s (0 or 32768) the bit coming in at the top
: IV-SHR1! ( s x -- ) {: s x -- :}
   x 0 IV@ 1 RSHIFT  x 1 IV@ 1 AND 15 LSHIFT +  x 0 IV!
   x 1 IV@ 1 RSHIFT  x 2 IV@ 1 AND 15 LSHIFT +  x 1 IV!
   x 2 IV@ 1 RSHIFT  x 3 IV@ 1 AND 15 LSHIFT +  x 2 IV!
   x 3 IV@ 1 RSHIFT  s +  x 3 IV! ;
: IV-U ( x y z -- z )  >R  @ SWAP @ OR  R@ !  R> ;  \ z unsigned if x or y is
: IV-ADD ( x y -- z ) {: x y | z -- z :}  x IV-DUP TO z  y z IV-ADD!  x y z IV-U ;
: IV-SUB ( x y -- z ) {: x y | n -- z :}  y IV-DUP TO n  n IV-NEG!  x n IV-ADD ;
: IV-AND ( x y -- z ) {: x y | z -- z :}
   IV-NEW TO z  4 0 DO  x I IV@ y I IV@ AND  z I IV!  LOOP  x y z IV-U ;
: IV-OR ( x y -- z ) {: x y | z -- z :}
   IV-NEW TO z  4 0 DO  x I IV@ y I IV@ OR  z I IV!  LOOP  x y z IV-U ;
: IV-XOR ( x y -- z ) {: x y | z -- z :}
   IV-NEW TO z  4 0 DO  x I IV@ y I IV@ XOR  z I IV!  LOOP  x y z IV-U ;
\ -1, 0 or 1: x against y as unsigned, f (0 or 32768) flipping both top
\ bits first -- which compares them as signed
: IV-UCMP ( x y f -- n ) {: x y f | a b -- n :}
   x 3 IV@ f XOR TO a  y 3 IV@ f XOR TO b
   a b <> IF a b < IF -1 ELSE 1 THEN EXIT THEN
   3 0 DO
      x 2 I - IV@ TO a  y 2 I - IV@ TO b
      a b <> IF a b < IF -1 ELSE 1 THEN UNLOOP EXIT THEN
   LOOP 0 ;
\ ... as C compares them: unsigned if either is, else signed
: IV-CMP ( x y -- n )  2DUP @ SWAP @ OR IF 0 ELSE 32768 THEN IV-UCMP ;
: IV-EQ  IV-CMP 0=  IV-BOOL ;   : IV-NE  IV-CMP 0<> IV-BOOL ;
: IV-LT  IV-CMP 0<  IV-BOOL ;   : IV-GT  IV-CMP 0>  IV-BOOL ;
: IV-LE  IV-CMP 1 < IV-BOOL ;   : IV-GE  IV-CMP -1 > IV-BOOL ;
: IV-LAND ( x y -- z )  IV-NZ? SWAP IV-NZ? AND IV-BOOL ;
: IV-LOR  ( x y -- z )  IV-NZ? SWAP IV-NZ? OR  IV-BOOL ;
\ a shift's count: one past 63, or below 0, is 64, which leaves the sign;
\ the result has the left operand's type
: IV-COUNT ( x -- n ) {: x -- n :}
   x 1 IV@ x 2 IV@ OR x 3 IV@ OR IF 64 EXIT THEN
   x 0 IV@ 64 > IF 64 ELSE x 0 IV@ THEN ;
: IV-SHL ( x y -- z )  IV-COUNT {: x n | z -- z :}
   x IV-DUP TO z  n 0 ?DO z IV-SHL1! LOOP  z ;
: IV-SHR ( x y -- z )  IV-COUNT {: x n | z s -- z :}
   x IV-DUP TO z  x IV-NEG? IF 32768 ELSE 0 THEN TO s
   n 0 ?DO s z IV-SHR1! LOOP  z ;
\ x * y: y's bits from the bottom, x doubled at each
: IV-MUL ( x y -- z ) {: x y | a b z -- z :}
   x IV-DUP TO a  y IV-DUP TO b  0 IV-SMALL TO z
   64 0 DO  b 0 IV@ 1 AND IF a z IV-ADD! THEN  a IV-SHL1!  0 b IV-SHR1!  LOOP
   x y z IV-U ;
\ x / y and x % y as unsigned, y not 0, a bit of x at a time from the
\ top. r is below y, so 2r + 1 can pass 2^64 only when y is past 2^63,
\ and is then y or more.
: IV-UDIV ( x y -- q r ) {: x y | a q r ny big -- q r :}
   x IV-DUP TO a  0 IV-SMALL TO q  0 IV-SMALL TO r  y IV-DUP TO ny  ny IV-NEG!
   64 0 DO
      r 3 IV@ 32768 < 0= TO big
      r IV-SHL1!  r 0 IV@  a 3 IV@ 15 RSHIFT +  r 0 IV!
      a IV-SHL1!  q IV-SHL1!
      big IF -1 ELSE r y 0 IV-UCMP 0< 0= THEN IF
         q 0 IV@ 1+ q 0 IV!  ny r IV-ADD!
      THEN
   LOOP q r ;
\ x / y, or x % y with m: C's, which truncate toward 0 and give the
\ remainder the sign of x
: IV-DIV ( x y m -- z ) {: x y m | xn yn q r -- z :}
   y IV-NZ? 0= IF
      ESKIP @ IF 0 IV-SMALL EXIT THEN
      ." c4fc: #if: division by zero" .AT CR ABORT THEN
   x @ y @ OR IF
      x y IV-UDIV TO r TO q  m IF r ELSE q THEN  1 OVER !  EXIT THEN
   x IV-NEG? TO xn  y IV-NEG? TO yn
   xn IF x IV-DUP DUP IV-NEG! ELSE x THEN
   yn IF y IV-DUP DUP IV-NEG! ELSE y THEN
   IV-UDIV TO r TO q
   m IF xn IF r IV-NEG! THEN r ELSE xn yn XOR IF q IV-NEG! THEN q THEN
   0 OVER ! ;
: IV-/  0 IV-DIV ;   : IV-%  -1 IV-DIV ;

\ a digit's value in base b, or -1
: E-DIG ( c b -- v ) {: c b | v -- v :}
   c 48 < 0= c 57 > 0= AND IF c 48 - ELSE
   c 97 < 0= c 102 > 0= AND IF c 87 - ELSE
   c 65 < 0= c 70 > 0= AND IF c 55 - ELSE -1 THEN THEN THEN TO v
   v 0< 0= v b < AND IF v ELSE -1 THEN ;
\ a number spelled a u: its digits in its base, mod 2^64, then its suffix
: IV-NUM ( a u -- x ) {: a u | x ix b v c hx -- x :}
   0 IV-SMALL TO x
   u 1 > IF a C@ 48 =  a 1+ C@ 32 OR 120 =  AND ELSE 0 THEN TO hx
   hx IF 16 TO b  2 TO ix ELSE  a C@ 48 = IF 8 ELSE 10 THEN TO b  0 TO ix THEN
   BEGIN
      ix u < IF a ix + C@ b E-DIG ELSE -1 THEN TO v
      v 0< 0=
   WHILE
      v TO c
      4 0 DO  x I IV@ b * c +  DUP 16 RSHIFT TO c  65535 AND x I IV!  LOOP
      ix 1+ TO ix
   REPEAT
   u ix ?DO  a I + C@ 32 OR 117 = IF 1 x ! THEN  LOOP
   x 3 IV@ 32768 < 0= IF 1 x ! THEN
   x ;
\ a number token: read again from its spelling; a character constant
\ (spelled with its quotes) is its value, an int
: E-NUM ( t -- x ) {: t | a u -- x :}
   t PP-SPELL TO u TO a
   u 0> IF a C@ 48 < 0=  a C@ 57 > 0=  AND IF a u IV-NUM EXIT THEN THEN
   t t.val @ 0 IV-CELL ;

\ -- the #if grammar ----------------------------------------------------
\   <prec> BINOP <kind> <word>       one row per binary operator

64 CONSTANT BOP-MAX
CREATE BOPK BOP-MAX CELLS ALLOT
CREATE BOPP BOP-MAX CELLS ALLOT
CREATE BOPX BOP-MAX CELLS ALLOT
VARIABLE #BOP   0 #BOP !
: BINOP ( prec "kind" "word" -- ) {: p | k x -- :}
   BL WORD FIND 0= IF ." pp: BINOP: unknown kind" .AT CR ABORT THEN
   EXECUTE TO k
   BL WORD FIND 0= IF ." pp: BINOP: unknown word" .AT CR ABORT THEN
   TO x
   k #BOP @ CELLS BOPK + !  p #BOP @ CELLS BOPP + !
   x #BOP @ CELLS BOPX + !  1 #BOP +! ;

 1 BINOP Lor IV-LOR
 2 BINOP Lan IV-LAND
 3 BINOP Or  IV-OR
 4 BINOP Xor IV-XOR
 5 BINOP And IV-AND
 6 BINOP Eq  IV-EQ     6 BINOP Ne IV-NE
 7 BINOP Lt  IV-LT     7 BINOP Gt IV-GT   7 BINOP Le IV-LE   7 BINOP Ge IV-GE
 8 BINOP Shl IV-SHL    8 BINOP Shr IV-SHR
 9 BINOP Add IV-ADD    9 BINOP Sub IV-SUB
10 BINOP Mul IV-MUL   10 BINOP Div IV-/   10 BINOP Mod IV-%

: BOP-PREC ( kind -- prec|0 ) {: k -- p :}
   #BOP @ 0 ?DO k I CELLS BOPK + @ = IF I CELLS BOPP + @ UNLOOP EXIT THEN LOOP 0 ;
: BOP-XT ( kind -- xt ) {: k -- x :}
   #BOP @ 0 ?DO k I CELLS BOPK + @ = IF I CELLS BOPX + @ UNLOOP EXIT THEN LOOP
   ." pp: no such operator" .AT CR ABORT ;

VARIABLE ETOKS   VARIABLE EPOS
: E-KIND ( -- k )  EPOS @ ETOKS @ V# < IF EPOS @ ETOKS @ V@ t.kind @ ELSE Eof THEN ;
: E-TOK  ( -- t )  EPOS @ ETOKS @ V@  1 EPOS +! ;
: E-EAT  ( k -- )  E-KIND = IF 1 EPOS +! THEN ;

DEFER E-EXPR
: E-DEFINED ( -- v ) {: | paren t -- v :}   \ defined X / defined(X)
   E-KIND Lparen = TO paren
   paren IF 1 EPOS +! THEN
   E-TOK TO t
   paren IF Rparen E-EAT THEN
   t t.kind @ Id = IF t t.val @ t t.len @ MAC-DEFINED? IV-BOOL EXIT THEN
   0 IV-SMALL ;
: E-PRIMARY ( -- v ) {: | k t v -- v :}
   E-KIND TO k
   k NUMK? IF E-TOK E-NUM EXIT THEN
   k PpNum = IF
      E-TOK TO t
      ." c4fc: #if: not a number: " t t.val @ t t.len @ TYPE .AT CR ABORT THEN
   k Lparen = IF 1 EPOS +! E-EXPR TO v  Rparen E-EAT  v EXIT THEN
   k Id = IF
      E-TOK TO t
      t t.val @ t t.len @ S" defined" BYTES2= IF E-DEFINED EXIT THEN
      0 IV-SMALL EXIT THEN                 \ a surviving name is 0, as C says
   k Eof <> IF 1 EPOS +! THEN
   0 IV-SMALL ;
: E-UNARY ( -- v ) {: | k -- v :}
   E-KIND TO k
   k Not   = IF 1 EPOS +! RECURSE IV-NZ? 0= IV-BOOL EXIT THEN
   k Tilde = IF 1 EPOS +! RECURSE IV-DUP DUP IV-NOT! EXIT THEN
   k Sub   = IF 1 EPOS +! RECURSE IV-DUP DUP IV-NEG! EXIT THEN
   k Add   = IF 1 EPOS +! RECURSE EXIT THEN
   E-PRIMARY ;
\ the right of && and || not evaluated where the left has decided
: E-BIN ( minprec -- v ) {: mp | v k p r s -- v :}
   E-UNARY TO v
   BEGIN
      E-KIND TO k   k BOP-PREC TO p
      p 0<> p mp >= AND
   WHILE
      1 EPOS +!
      k Lan = v IV-NZ? 0= AND  k Lor = v IV-NZ? AND  OR TO s
      s IF 1 ESKIP +! THEN
      p 1+ RECURSE TO r
      s IF -1 ESKIP +! THEN
      v r  k BOP-XT EXECUTE TO v
   REPEAT
   v ;
\ c ? a : b, unsigned if either arm is
: E-COND ( -- v ) {: | c a b t -- v :}
   1 E-BIN TO c
   E-KIND Cond = IF
      1 EPOS +!  c IV-NZ? TO t
      t 0= IF 1 ESKIP +! THEN  RECURSE TO a  t 0= IF -1 ESKIP +! THEN
      Colon E-EAT
      t IF 1 ESKIP +! THEN  RECURSE TO b  t IF -1 ESKIP +! THEN
      a b  t IF a ELSE b THEN IV-DUP  IV-U EXIT THEN
   c ;
' E-COND IS E-EXPR

\ -- macro expansion ----------------------------------------------------

DEFER PP-APPLY   ( t mac -- )

: PP-ARGFOR ( a u params args -- v|0 ) {: a u ps as | p -- r :}
   ps 0= IF 0 EXIT THEN
   ps V# 0 ?DO
      I ps V@ TO p
      a u  p t.val @ p t.len @ BYTES2= IF
         I as V# < IF I as V@ ELSE 16 NEW-VEC THEN UNLOOP EXIT
      THEN
   LOOP 0 ;

\ __LINE__ and __FILE__ (M7b), unless a #define has taken the names: a
\ name the walk is about to emit as itself goes through PP-BUILTIN, which
\ makes those two a number and a string -- c4lc-pp's pp:builtin.
DEFER PP-BUILTIN ( t -- t' )

\ Expand every macro in a token list. Used for #if lines and for macro
\ arguments, neither of which has a surrounding stream to push back onto,
\ so it runs the same walk over a stream of its own.
: EXPANDV ( v -- v' ) {: v | si so t k m r -- r :}
   PPIN @ TO si   PPOUT @ TO so
   1024 NEW-VEC PPIN !   16 NEW-VEC DUP TO r PPOUT !
   v PP-PUSHV
   BEGIN PP# 0> WHILE
      PP-POP TO t   t t.kind @ TO k
      k EndMac = IF t PP-UNMARK ELSE
      k Id = IF
         t t.val @ t t.len @ S" defined" BYTES2= IF
            \ `defined X` and `defined(X)`: the operand is NOT expanded
            t PP-EMIT
            PP-SETTLE
            PP# 0> IF
               PP-TOP t.kind @ Lparen = IF
                  PP-POP PP-EMIT  PP-SETTLE
                  PP# 0> IF PP-POP PP-EMIT THEN  PP-SETTLE
                  PP# 0> IF PP-TOP t.kind @ Rparen = IF PP-POP PP-EMIT THEN THEN
               ELSE PP-POP PP-EMIT THEN
            THEN
         ELSE
            t EXPANDABLE TO m
            m IF t m PP-APPLY ELSE t PP-BUILTIN PP-EMIT THEN
         THEN
      ELSE t PP-EMIT THEN THEN
   REPEAT
   si PPIN !   so PPOUT !
   r ;

: EXPAND-ARGS ( args -- args' ) {: as | r -- r :}
   16 NEW-VEC TO r
   as V# 0 ?DO I as V@ EXPANDV r V, LOOP
   r ;

\ Collect comma-separated arguments up to the matching ')'. The '(' has
\ already been taken off the stream. ARG-LIM, when not -1, is how many
\ arguments split off at commas before the rest is one: a variadic
\ macro's variable part, commas and all.
VARIABLE ARG-LIM   -1 ARG-LIM !
: PP-ARGS ( -- args ) {: | args cur d t k -- args :}
   16 NEW-VEC TO args   16 NEW-VEC TO cur   0 TO d
   BEGIN
      PP-SETTLE
      PP# 0= IF ." c4fc: unterminated macro arguments" .AT CR ABORT THEN
      PP-POP TO t   t t.kind @ TO k
      k Eof = IF ." c4fc: unterminated macro arguments" .AT CR ABORT THEN
      k Rparen = d 0= AND IF cur args V,  args EXIT THEN
      k Comma = d 0= AND  ARG-LIM @ -1 = args V# ARG-LIM @ < OR  AND
      IF cur args V,  16 NEW-VEC TO cur
      ELSE
         k Lparen = IF d 1+ TO d THEN
         k Rparen = IF d 1- TO d THEN
         t cur V,
      THEN
   AGAIN ;

: FIRST-OF ( v t -- t' )  OVER 0= IF NIP EXIT THEN  OVER V# 0= IF NIP EXIT THEN
   DROP 0 SWAP V@ ;
: LAST-OF  ( v t -- t' )  OVER 0= IF NIP EXIT THEN  OVER V# 0= IF NIP EXIT THEN
   DROP DUP V# 1- SWAP V@ ;
: PARAM-OF ( t params args -- v|0 ) {: t ps as -- r :}
   t t.kind @ Id <> IF 0 EXIT THEN
   t t.val @ t t.len @ ps as PP-ARGFOR ;

\ A chain of pastes, A ## B ## C (C99 6.10.3.3; Busybox's xatonum.h
\ writes xstrto##UT##_range_sfx). Each operand is the raw argument when
\ it is a parameter, or the token itself. The first goes out whole; each
\ next one's first token is pasted onto the last token out, and the rest
\ of it follows. An empty argument is a placemarker: it pastes to
\ nothing, and an operand after it is not pasted onto what went out
\ before the chain. c4lc-pp's pp:pasteonto is the same.
: PASTE-OPND ( t params args -- v ) {: t ps as | v -- v :}
   t ps as PARAM-OF TO v
   v 0= IF 1 NEW-VEC TO v  t v V, THEN  v ;
\ operand V onto R; PE says the left side is a placemarker
: PASTE-ONTO ( r pe v -- pe' ) {: r pe v | lt pv -- pe' :}
   v V# 0= IF pe EXIT THEN
   pe IF v V# 0 ?DO I v V@ r V, LOOP 0 EXIT THEN
   r V# 1- r V@ TO lt   r V# 1- r v.len !
   lt 0 v V@ PP-PASTE TO pv  pv V# 0 ?DO I pv V@ r V, LOOP
   v V# 1 ?DO I v V@ r V, LOOP  0 ;

\ The variadic parameter of the macro PP-SUBST is filling, or 0.
VARIABLE PP-VA   0 PP-VA !
\ Is token T the name of that parameter?
: VA-PARAM? ( t -- f ) {: t | p -- f :}
   PP-VA @ 0= IF 0 EXIT THEN
   t t.kind @ Id <> IF 0 EXIT THEN
   PP-VA @ TO p
   t t.val @ t t.len @  p t.val @ p t.len @ BYTES2= ;

\ Replace parameters in BODY. An ordinary parameter takes the EXPANDED
\ argument; an operand of # or ## takes the raw one, which is the whole
\ reason STR(V) gives "V" while XSTR(V) gives V's value.
\
\ GNU `, ## __VA_ARGS__` is no paste: an empty variable part takes the
\ comma with it, and otherwise the comma stays and the raw argument
\ follows, as in gcc.
: PP-SUBST ( body params args eargs -- v )
   {: body ps as eas | r i t nx sa pe pv -- r :}
   16 NEW-VEC TO r   0 TO i
   BEGIN i body V# < WHILE
      i body V@ TO t
      t t.kind @ Hash = i 1+ body V# < AND IF
         i 1+ body V@ TO nx
         nx ps as PARAM-OF TO sa
         sa IF
            sa PP-SPELL-LIST t STR-TOK r V,   i 2 + TO i
         ELSE t r V,  i 1+ TO i THEN
      ELSE
         i 1+ body V# < IF i 1+ body V@ t.kind @ HashHash = ELSE 0 THEN
         IF
            t t.kind @ Comma =  i 2 + body V# < AND
            IF i 2 + body V@ VA-PARAM? ELSE 0 THEN
            IF
               i 2 + body V@ ps as PARAM-OF TO pv
               pv V# IF t r V,  pv V# 0 ?DO I pv V@ r V, LOOP THEN
               i 3 + TO i
            ELSE
            i 2 + body V# < IF
               r -1 t ps as PASTE-OPND PASTE-ONTO TO pe
               i 2 + TO i
               BEGIN
                  r pe  i body V@ ps as PASTE-OPND  PASTE-ONTO TO pe
                  i 1+ TO i
                  i 1+ body V# < IF i body V@ t.kind @ HashHash = ELSE 0 THEN
               WHILE i 1+ TO i REPEAT
            ELSE t r V,  i 1+ TO i THEN
            THEN
         ELSE
            t ps eas PARAM-OF TO pv
            pv IF pv V# 0 ?DO I pv V@ r V, LOOP ELSE t r V, THEN
            i 1+ TO i
         THEN
      THEN
   REPEAT
   r ;

\ Expanded tokens carry the invocation's line and file, so the directive
\ splitting that runs on line numbers stays sane.
: RELINE ( v t -- v' ) {: v t | r c -- r :}
   16 NEW-VEC TO r
   v V# 0 ?DO
      I v V@ TOK-COPY TO c
      t t.line @ c t.line !   t t.file @ c t.file !
      c r V,
   LOOP r ;

: (APPLY) ( t mac -- ) {: t m | args eargs ex ps -- :}
   m m.params @ 0= IF
      m m.body @ t RELINE TO ex
      m MARK PP-PUSH   ex PP-PUSHV   1 m m.busy !  EXIT THEN
   PP-SETTLE
   PP# 0= IF t PP-EMIT EXIT THEN
   PP-TOP t.kind @ Lparen <> IF t PP-EMIT EXIT THEN
   PP-DROP
   m m.params @ TO ps
   m m.var @ IF ps V# 1- ELSE -1 THEN ARG-LIM !
   PP-ARGS TO args
   -1 ARG-LIM !
   args EXPAND-ARGS TO eargs
   m m.var @ IF ps V# 1- ps V@ ELSE 0 THEN PP-VA !
   m m.body @ ps args eargs PP-SUBST  t RELINE TO ex
   0 PP-VA !
   m MARK PP-PUSH   ex PP-PUSHV   1 m m.busy ! ;
' (APPLY) IS PP-APPLY

\ -- the conditional stack ----------------------------------------------
\ Three cells a level: DEAD (an enclosing branch is already dead), TAKEN
\ (some arm of this #if has run) and ACTIVE (this arm is the one).

128 CONSTANT COND-MAX
CREATE CSTK COND-MAX 3 * CELLS ALLOT
VARIABLE CDEPTH   0 CDEPTH !
: C-TOP ( -- a )  CDEPTH @ 1- 3 * CELLS CSTK + ;
: C-PUSH ( dead taken active -- )
   CDEPTH @ COND-MAX >= IF ." c4fc: #if nested too deeply" .AT CR ABORT THEN
   1 CDEPTH +!
   C-TOP 2 CELLS + !   C-TOP CELL+ !   C-TOP ! ;
: C-DEAD?   ( -- f )  C-TOP @ ;
: C-TAKEN?  ( -- f )  C-TOP CELL+ @ ;
: C-ACTIVE! ( f -- )  C-TOP 2 CELLS + ! ;
: C-TAKEN!  ( f -- )  C-TOP CELL+ ! ;
: PP-SKIPPING? ( -- f )
   CDEPTH @ 0= IF 0 EXIT THEN
   C-DEAD? IF -1 EXIT THEN
   C-TOP 2 CELLS + @ 0= ;

\ -- directives ---------------------------------------------------------
\   DIRECTIVE  <name> <word>     runs only in live text
\   CDIRECTIVE <name> <word>     runs even inside a dead branch
\ Each handler takes the directive's body -- the tokens after its name.

32 CONSTANT DIR-MAX
CREATE DNBUF 512 ALLOT   VARIABLE DNB   0 DNB !
CREATE DOFF DIR-MAX CELLS ALLOT
CREATE DLEN DIR-MAX CELLS ALLOT
CREATE DXT  DIR-MAX CELLS ALLOT
CREATE DCND DIR-MAX CELLS ALLOT
VARIABLE #DIR   0 #DIR !
: (DIR) ( cond "name" "word" -- ) {: c | a u x -- :}
   #DIR @ DIR-MAX >= IF ." pp: too many directives" .AT CR ABORT THEN
   BL WORD COUNT TO u TO a
   DNB @ #DIR @ CELLS DOFF + !   u #DIR @ CELLS DLEN + !
   a DNBUF DNB @ + u MOVE  u DNB +!
   BL WORD FIND 0= IF ." pp: DIRECTIVE: unknown word" .AT CR ABORT THEN
   TO x
   x #DIR @ CELLS DXT + !   c #DIR @ CELLS DCND + !
   1 #DIR +! ;
: DIRECTIVE   ( "name" "word" -- )  0 (DIR) ;
: CDIRECTIVE  ( "name" "word" -- ) -1 (DIR) ;
: DIR-FIND ( a u -- i|-1 ) {: a u -- i :}
   #DIR @ 0 ?DO
      a u  I CELLS DOFF + @ DNBUF +  I CELLS DLEN + @  BYTES2=
      IF I UNLOOP EXIT THEN
   LOOP -1 ;

: PP-EVALIF ( v -- f )
   EXPANDV ETOKS !  0 EPOS !  0 #IV !  0 ESKIP !  E-EXPR IV-NZ? ;
: D-NOP ( v -- )  DROP ;

\ #pragma pack(n), pack(), pack(push[, n]) and pack(pop), as gcc takes
\ them (M9). The parser lays structs out, so the value in force goes to
\ it as a Pack token where the line was; push and pop are settled here,
\ as c4lc-pp's pp:pragma does. Every other pragma is dropped.
VARIABLE PP-PACK   0 PP-PACK !
64 CONSTANT PACKS-MAX
CREATE PACKS PACKS-MAX CELLS ALLOT   VARIABLE #PACKS   0 #PACKS !
: PACK-ARG? ( t -- f )  t.kind @ DUP Id = SWAP NUMK? OR ;
: D-PRAGMA ( v -- ) {: v | t n a0 a1 q -- :}
   0 TO n
   v V# 0= IF EXIT THEN
   0 v V@ TO t
   t t.kind @ Id <> IF EXIT THEN
   t PP-SPELL S" pack" BYTES2= 0= IF EXIT THEN
   v V# 1 ?DO
      I v V@ DUP PACK-ARG? IF
         n 0= IF TO a0 ELSE n 1 = IF TO a1 ELSE DROP THEN THEN  n 1+ TO n
      ELSE DROP THEN
   LOOP
   n 0= IF 0 PP-PACK ! ELSE
   a0 PP-SPELL S" push" BYTES2= IF
      #PACKS @ PACKS-MAX >= IF ." c4fc: #pragma pack nested too deep" .AT CR ABORT THEN
      PP-PACK @ #PACKS @ CELLS PACKS + !  1 #PACKS +!
      n 1 > IF a1 t.val @ PP-PACK ! THEN
   ELSE a0 PP-SPELL S" pop" BYTES2= IF
      #PACKS @ IF -1 #PACKS +!  #PACKS @ CELLS PACKS + @ ELSE 0 THEN PP-PACK !
   ELSE a0 t.val @ PP-PACK ! THEN THEN THEN
   t TOK-COPY TO q   Pack q t.kind !  PP-PACK @ q t.val !  0 q t.len !
   q PP-EMIT ;
: D-ERROR ( v -- )  DROP ." c4fc: #error" .AT CR ABORT ;

: D-IFDEF ( v -- ) {: v | c -- :}
   PP-SKIPPING? IF -1 -1 0 C-PUSH v DROP EXIT THEN
   v V# 0= IF ." c4fc: #ifdef needs a name" .AT CR ABORT THEN
   0 v V@ DUP t.val @ SWAP t.len @ MAC-DEFINED? TO c
   0 c c C-PUSH ;
: D-IFNDEF ( v -- ) {: v | c -- :}
   PP-SKIPPING? IF -1 -1 0 C-PUSH v DROP EXIT THEN
   v V# 0= IF ." c4fc: #ifndef needs a name" .AT CR ABORT THEN
   0 v V@ DUP t.val @ SWAP t.len @ MAC-DEFINED? 0= TO c
   0 c c C-PUSH ;
: D-IF ( v -- ) {: v | c -- :}
   PP-SKIPPING? IF -1 -1 0 C-PUSH v DROP EXIT THEN
   v PP-EVALIF TO c
   0 c c C-PUSH ;
: D-ELIF ( v -- ) {: v | c -- :}
   CDEPTH @ 0= IF ." c4fc: #elif without #if" .AT CR ABORT THEN
   C-DEAD? IF v DROP EXIT THEN
   C-TAKEN? IF 0 C-ACTIVE! v DROP EXIT THEN
   v PP-EVALIF TO c
   c C-ACTIVE!  c C-TAKEN! ;
: D-ELSE ( v -- )
   DROP
   CDEPTH @ 0= IF ." c4fc: #else without #if" .AT CR ABORT THEN
   C-DEAD? IF EXIT THEN
   C-TAKEN? 0= C-ACTIVE!  -1 C-TAKEN! ;
: D-ENDIF ( v -- )
   DROP
   CDEPTH @ 0= IF ." c4fc: #endif without #if" .AT CR ABORT THEN
   -1 CDEPTH +! ;

\ Function-like only when the '(' TOUCHED the name: "#define A (x)"
\ defines A as the token sequence "(x)".
\
\ `...` lexes as three Dots. On its own it is the parameter __VA_ARGS__;
\ after a name (GNU `args...`) it makes that name the variable part.
\ Either way it must be last, and PP-PVAR says the macro is variadic.
VARIABLE PP-PVAR
: DOTS? ( v i -- f ) {: v i -- f :}           \ three Dots at v[i]?
   i 2 + v V# < 0= IF 0 EXIT THEN
   i v V@ t.kind @ Dot =  i 1+ v V@ t.kind @ Dot = AND  i 2 + v V@ t.kind @ Dot = AND ;
: VA-TOK ( t -- t' ) {: t | n -- n :}         \ an Id __VA_ARGS__ at t's place
   t TOK-COPY TO n
   Id n t.kind !  S" __VA_ARGS__" PP-STR n t.len ! n t.val !  0 n t.adj !  0 n t.su !  n ;
: PP-PARAMS ( v i -- params i' ) {: v i | ps t k -- ps i :}
   16 NEW-VEC TO ps   0 PP-PVAR !
   BEGIN i v V# < WHILE
      v i DOTS? IF
         \ after a name: GNU `name...`; otherwise the parameter __VA_ARGS__
         i 0> IF i 1- v V@ t.kind @ Id = ELSE 0 THEN 0=
         IF i v V@ VA-TOK ps V, THEN
         -1 PP-PVAR !   i 3 + TO i
         i v V# < IF i v V@ t.kind @ Rparen = ELSE 0 THEN
         0= IF ." c4fc: ... must end the macro parameter list" .AT CR ABORT THEN
         ps i 1+ EXIT
      THEN
      i v V@ TO t   t t.kind @ TO k   i 1+ TO i
      k Rparen = IF ps i EXIT THEN
      k Comma = 0= IF
         k Id <> IF ." c4fc: bad macro parameter" .AT CR ABORT THEN
         t ps V, THEN
   REPEAT
   ." c4fc: unterminated macro parameter list" .AT CR ABORT ;
: D-DEFINE ( v -- ) {: v | n ps i -- :}
   v V# 0= IF ." c4fc: #define needs a name" .AT CR ABORT THEN
   0 v V@ TO n
   n t.kind @ Id <> IF ." c4fc: #define needs a name" .AT CR ABORT THEN
   n t.adj @ ADJ-PAREN AND IF
      v 2 PP-PARAMS TO i TO ps
      n t.val @ n t.len @ ps  v i V-TAIL MAC-DEF
      PP-PVAR @  MACROS DUP V# 1- SWAP V@  m.var !
   ELSE
      n t.val @ n t.len @ 0  v 1 V-TAIL MAC-DEF
   THEN ;
: D-UNDEF ( v -- ) {: v | n -- :}
   v V# 0= IF EXIT THEN
   0 v V@ TO n  n t.val @ n t.len @ MAC-UNDEF ;

\ Where a file's own directory is remembered, so that "quoted" includes
\ resolve against it -- which is what C says and what gcc does, and is
\ not what a search of the CURRENT directory does. The two agree for
\ every module in this tree that is compiled from the root, and disagree
\ the moment two directories both hold a c4.h, which this one does.
1024 CONSTANT FDIR-MAX
CREATE FDIRA FDIR-MAX CELLS ALLOT
CREATE FDIRU FDIR-MAX CELLS ALLOT
CREATE FNAMEA FDIR-MAX CELLS ALLOT
CREATE FNAMEU FDIR-MAX CELLS ALLOT
\ ... and, for #include_next, the -I path after the one each file was found
\ in, -1 when it was not found through the -I list (c4lc's pp:curnext)
CREATE FNEXT FDIR-MAX CELLS ALLOT
VARIABLE LAST-NEXT   -1 LAST-NEXT !
VARIABLE CURFILE   0 CURFILE !
: FDIR! ( a u serial -- ) {: a u s -- :}
   s FDIR-MAX < IF a s CELLS FDIRA + !  u s CELLS FDIRU + ! THEN ;
: FDIR@ ( serial -- a u ) {: s -- a u :}
   s FDIR-MAX < IF s CELLS FDIRA + @  s CELLS FDIRU + @ ELSE 0 0 THEN ;
: FNAME! ( a u serial -- ) {: a u s -- :}
   s FDIR-MAX < IF a s CELLS FNAMEA + !  u s CELLS FNAMEU + ! THEN ;
\ Which file a token came from, so a diagnostic can say so: a parse
\ error thirty thousand tokens into an #include chain that names only a
\ line number names almost nothing.
: FNAME@ ( serial -- a u ) {: s -- a u :}
   s FDIR-MAX < IF s CELLS FNAMEA + @  s CELLS FNAMEU + @ ELSE 0 0 THEN ;
: FNEXT! ( i serial -- ) {: i s -- :}
   s FDIR-MAX < IF i s CELLS FNEXT + ! THEN ;
: FNEXT@ ( serial -- i ) {: s -- i :}
   s FDIR-MAX < IF s CELLS FNEXT + @ ELSE -1 THEN ;
: (PP-BUILTIN) ( t -- t' ) {: t | n -- n :}
   t t.val @ t t.len @ S" __LINE__" BYTES2= IF
      t TOK-COPY TO n  Num n t.kind !  t t.line @ n t.val !  0 n t.len !  n EXIT THEN
   t t.val @ t t.len @ S" __FILE__" BYTES2= IF
      t t.file @ FNAME@ t STR-TOK EXIT THEN
   t ;
' (PP-BUILTIN) IS PP-BUILTIN
: .WHERE ( t -- ) {: t | a u -- :}
   t t.file @ FNAME@ TO u TO a
   u IF a u TYPE ELSE ." (source)" THEN
   [CHAR] : EMIT  t t.line @ .N ;
: .AT-TOK ( t -- )
   ?DUP IF DUP t.line @ OVER t.kind @ Eof <> AND IF ."  at " .WHERE ELSE DROP THEN THEN ;
: (.AT-PP) ( -- )  WHERE-T @ .AT-TOK ;
' (.AT-PP) IS .AT

VARIABLE #INCL   0 #INCL !
CREATE IPATH 1024 ALLOT
: JOIN-PATH ( dir du name nu -- len ) {: d du n nu -- len :}
   du nu + 1+ 1024 > IF ." c4fc: include path too long" .AT CR ABORT THEN
   d IPATH du MOVE  n IPATH du + nu MOVE  0 IPATH du + nu + C!
   du nu + ;
: TRY-PATH ( dir du name nu -- len ) {: d du n nu -- len :}
   d IPATH du MOVE  47 IPATH du + C!
   n IPATH du + 1+ nu MOVE  0 IPATH du + 1+ nu + C!
   du 1+ nu + ;
: FILE-THERE? ( a u -- f ) {: a u | fd -- f :}
   a u ZPATH OPENF TO fd
   fd 0< IF 0 EXIT THEN  fd CLOSEF  -1 ;
\ ANGLE is the <...> form: the -I list only, never the including file's
\ own directory. The lexer marks it in t.adj, which a Str token has
\ spare.
\ A file found in the -I list leaves in LAST-NEXT the index after its path's.
: PP-RESOLVE ( a u angle -- a' u' ) {: a u ang | r -- a u :}
   -1 LAST-NEXT !
   u 0> IF a C@ 47 = IF a u FILE-THERE? IF a u EXIT THEN THEN THEN  \ absolute
   ang 0= IF
      CURFILE @ FDIR@ a u JOIN-PATH TO r
      IPATH r FILE-THERE? IF IPATH r EXIT THEN
   THEN
   #PATHS @ 0 ?DO
      I CELLS PPATHA + @  I CELLS PPATHU + @  a u TRY-PATH TO r
      IPATH r FILE-THERE? IF I 1+ LAST-NEXT !  IPATH r UNLOOP EXIT THEN
   LOOP
   ." c4fc: cannot find include: " a u TYPE .AT CR ABORT ;
\ #include_next (gcc's): the -I paths after the one the file it is in was
\ found in, so a header can wrap the one of the same name it hides; in a
\ file not found through the list, the whole list, as <...>.
: PP-RESOLVE-NEXT ( a u -- a' u' ) {: a u | st r -- a u :}
   CURFILE @ FNEXT@ TO st
   st 0< IF a u -1 PP-RESOLVE EXIT THEN
   -1 LAST-NEXT !
   #PATHS @ st ?DO
      I CELLS PPATHA + @  I CELLS PPATHU + @  a u TRY-PATH TO r
      IPATH r FILE-THERE? IF I 1+ LAST-NEXT !  IPATH r UNLOOP EXIT THEN
   LOOP
   ." c4fc: cannot find include_next: " a u TYPE .AT CR ABORT ;
: PP-LEX-INCLUDE ( a u -- v ) {: a u | v -- v :}
   a u PP-STR TO u TO a                       \ the path must outlive the read
   a u LEX-FILE>V TO v
   a u DIRNAME LEXF @ FDIR!
   a u LEXF @ FNAME!
   LAST-NEXT @ LEXF @ FNEXT!  -1 LAST-NEXT !
   v ;
: D-INCLUDE ( v -- ) {: v | ex n -- :}
   1 #INCL +!
   #INCL @ 4096 > IF ." c4fc: #include runaway" .AT CR ABORT THEN
   v EXPANDV TO ex
   ex V# 0= IF ." c4fc: #include needs a file" .AT CR ABORT THEN
   0 ex V@ TO n
   n t.kind @ Str <> IF ." c4fc: #include needs a quoted name or a bracketed one" .AT CR ABORT THEN
   n t.val @ n t.len @ n t.adj @ ADJ-PAREN AND PP-RESOLVE PP-LEX-INCLUDE V-NOEOF PP-PUSHV ;
: D-INCLUDE-NEXT ( v -- ) {: v | ex n -- :}
   1 #INCL +!
   #INCL @ 4096 > IF ." c4fc: #include runaway" .AT CR ABORT THEN
   v EXPANDV TO ex
   ex V# 0= IF ." c4fc: #include_next needs a file" .AT CR ABORT THEN
   0 ex V@ TO n
   n t.kind @ Str <> IF ." c4fc: #include_next needs a quoted name or a bracketed one" .AT CR ABORT THEN
   n t.val @ n t.len @ PP-RESOLVE-NEXT PP-LEX-INCLUDE V-NOEOF PP-PUSHV ;

CDIRECTIVE ifdef   D-IFDEF
CDIRECTIVE ifndef  D-IFNDEF
CDIRECTIVE if      D-IF
CDIRECTIVE elif    D-ELIF
CDIRECTIVE else    D-ELSE
CDIRECTIVE endif   D-ENDIF
DIRECTIVE  define  D-DEFINE
DIRECTIVE  undef   D-UNDEF
DIRECTIVE  include D-INCLUDE
DIRECTIVE  include_next D-INCLUDE-NEXT
DIRECTIVE  pragma  D-PRAGMA
DIRECTIVE  line    D-NOP
DIRECTIVE  warning D-NOP
DIRECTIVE  error   D-ERROR

\ -- the walk -----------------------------------------------------------

: TAKE-LINE ( line file -- v ) {: ln fl | v t -- v :}
   16 NEW-VEC TO v
   BEGIN
      PP-SETTLE
      PP# 0= IF v EXIT THEN
      PP-TOP TO t
      t t.kind @ Eof = IF v EXIT THEN
      t t.line @ ln <> IF v EXIT THEN
      t t.file @ fl <> IF v EXIT THEN
      PP-DROP  t v V,
   AGAIN ;

: PP-DIRECTIVE ( t -- ) {: t | v n a u i -- :}
   t t.line @ t t.file @ TAKE-LINE TO v
   v V# 0= IF EXIT THEN                   \ a bare '#' is a null directive
   0 v V@ TO n
   n t.kind @ Num = IF EXIT THEN          \ gcc's `# 12 "file"` line marker
   t t.file @ CURFILE !
   n PP-SPELL TO u TO a
   a u DIR-FIND TO i
   i 0< IF
      PP-SKIPPING? IF EXIT THEN
      ." c4fc: unknown directive: #" a u TYPE .AT CR ABORT THEN
   i CELLS DCND + @ 0= PP-SKIPPING? AND IF EXIT THEN
   v 1 V-TAIL  i CELLS DXT + @ EXECUTE ;

: PP-GO ( -- ) {: | t k m -- :}
   BEGIN PP# 0> WHILE
      PP-POP TO t   t t.kind @ TO k
      t t.line @ IF t WHERE-T ! THEN
      k EndMac = IF t PP-UNMARK ELSE
      k Eof = IF
         CDEPTH @ IF ." c4fc: unterminated #if" .AT CR ABORT THEN
         t PP-EMIT  EXIT
      ELSE
      k Hash = IF t PP-DIRECTIVE
      ELSE
      PP-SKIPPING? IF                     \ inside a dead branch
      ELSE
      k Id = IF
         t EXPANDABLE TO m
         m IF t m PP-APPLY ELSE t PP-BUILTIN PP-EMIT THEN
      ELSE t PP-EMIT THEN
      THEN THEN THEN THEN
   REPEAT ;

\ Keywords, at last. Every word came out of the lexer as an Id because
\ that is the order C puts the phases in; now that no more expansion can
\ happen, the ones that name a keyword become one. A PpNum still here was
\ never pasted into anything that is a token of C's.
: RECLASSIFY ( -- ) {: | t k -- :}
   TOKS V# 0 ?DO
      I TOKS V@ TO t
      t t.kind @ PpNum = IF
         t WHERE-T !
         ." c4fc: not a number: " t t.val @ t t.len @ TYPE .AT CR ABORT THEN
      t t.kind @ Id = IF
         t t.val @ t t.len @ KW-FIND TO k
         k 0< 0= IF k t t.kind !  0 t t.val !  0 t t.len ! THEN
      THEN
   LOOP ;

\ -- entry points -------------------------------------------------------

\ -D NAME   or   -D NAME=VALUE
: PP-DEFINE ( a u -- ) {: a u | e -- :}
   0 TO e
   BEGIN e u < IF a e + C@ 61 <> ELSE 0 THEN WHILE e 1+ TO e REPEAT
   e u >= IF
      a u 0  S" 1" LEX-STR>V V-NOEOF MAC-DEF
   ELSE
      a e 0  a e + 1+  u e - 1-  LEX-STR>V V-NOEOF MAC-DEF
   THEN ;

\ What is defined before any -D, as c4lc-pp.lisp's pp:builtins.
\ __c4_inttypes__: signed, unsigned, short and long are real types
\ here (M4), so stddef.h must not #define them away as it does for
\ c4cc. A gcc -E standing in for this passes it as -D (PREPROC_LC).
\ __c4_word__: the cell's bytes, 4 or 8 (libc.h's LONG_MAX).
\ __STDC__ 1 and __STDC_VERSION__ 199901L, as c4lc says (c4lc-design
\ 14.32), though c4fc refuses a VLA.
: PP-RESET ( -- )
   MACROS 256 VEC-INIT  0 CDEPTH !  0 #INCL !  0 #PATHS !  0 SPLN !
   0 PP-PACK !  0 #PACKS !
   S" __c4_inttypes__=1" PP-DEFINE
   S" __STDC__=1" PP-DEFINE  S" __STDC_VERSION__=199901L" PP-DEFINE
   1 CELLS 8 = IF S" __c4_word__=8" ELSE S" __c4_word__=4" THEN PP-DEFINE ;

: PP-FILE ( a u -- )                      \ preprocess that file into TOKS
   1 PPMODE !
   TOKS 262144 VEC-INIT   TOKS PPOUT !
   65536 NEW-VEC PPIN !
   PP-LEX-INCLUDE PP-PUSHV
   PP-GO
   RECLASSIFY ;

\ The dump the differential compares: kind and value only. gcc -E and
\ c4fc's own preprocessor agree on the TOKENS and cannot agree on the
\ line numbers, because one of them emits `# 12 "file"` markers and the
\ other consumes them.
: DUMP-PPTOKENS ( -- ) {: | t -- :}
   TOKS V# 0 ?DO
      I TOKS V@ TO t
      OB-RESET
      t t.kind @ KNAME OB-T  32 OB-C
      t t.kind @ NUMK? IF t t.val @ OB-N ELSE
      t t.kind @ Id  = IF t t.val @ t t.len @ OB-T ELSE
      t t.kind @ DUP Str = SWAP WStr = OR IF t t.val @ t t.len @ OB-T ELSE
      48 OB-C THEN THEN THEN
      OB-FLUSH
   LOOP ;
