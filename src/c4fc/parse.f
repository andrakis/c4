\ c4fc parse.f -- tokens to AST.
\
\ Recursive descent, and a symbol table that is three scopes deep at
\ most: builtins, globals, and the function in hand. C wants a table
\ rather than a grammar for exactly one reason -- a name means different
\ things depending on what has been declared -- which is also why the
\ design does not reach for a grammar DSL.
\
\ Forth-2012 allows one {: :} per definition, so every local a word uses
\ is declared at its top. That is a real constraint on how these words
\ are shaped and it is worth stating rather than working around.

\ The compile-time symbol table is the one buffer here that may NOT be
\ grown, because it is the one whose entries are pointed AT: an n_var
\ node holds the symbol itself, and so do the forward-reference list,
\ VA-MAKE and the switch record. Moving it would leave every one of
\ them pointing into freed memory. It is also the cheapest thing in the
\ compiler -- eight thousand entries is under half a megabyte -- so it
\ is simply sized once and generously, and the abort stays an abort.
\ NSYM, STAB, STN, NLOC, NGLO, TP and ST[] moved to emit.f, next to the
\ SYMR they are all about -- inline.f sits between emit.f and gen.f and
\ needs the symbol table and the frame counter to retarget a spliced
\ body's locals.
: ST, ( a u class val ct agg sz -- ) {: a u c v ct ag sz | y -- :}
   STN @ NSYM < 0= IF ." c4fc: symbol table full" .AT CR ABORT THEN
   STN @ ST[] TO y
   a y y.name !  u y y.nlen !  1 y y.type !  c y y.class !  v y y.val !
   ct y y.ct !  ag y y.agg !  sz y y.sz !
   0 y y.atk !  0 y y.fwd !
   0 y y.q !  0 y y.rq !  0 y y.pt !  0 y y.pq !  0 y y.cv !  0 y y.def !
   1 STN +! ;
\ the symbol just made
: ST-LAST ( -- y )  STN @ 1- ST[] ;
: ST-FIND ( a u -- sym|0 ) {: a u | y -- s :}    \ newest first: locals win
   STN @ 0 ?DO
      STN @ 1- I - ST[] TO y
      y y.nlen @ u = IF
         y y.name @ a u BYTES= IF y UNLOOP EXIT THEN
      THEN
   LOOP 0 ;

\ -- the token cursor ---------------------------------------------------

: TOK@ ( -- t )    TP @ TOKS V@ ;
: TK   ( -- kind ) TOK@ t.kind @ ;
: TV   ( -- v )    TOK@ t.val @ ;
: TL   ( -- n )    TOK@ t.len @ ;
: TNEXT            1 TP +! ;
VARIABLE PARSING   0 PARSING !       \ c4fc.f sets it around PROGRAM
: (.AT) ( -- )  PARSING @ IF TOK@ ELSE WHERE-T @ THEN .AT-TOK ;
' (.AT) IS .AT
: WANT ( kind -- )
   TK <> IF ." c4fc: " TOK@ .WHERE ." : unexpected token" CR ABORT THEN
   TNEXT ;

\ -- the infix table ----------------------------------------------------
\   <token kind> <precedence> <C4 opcode> INFIX      one row per operator

64 CONSTANT IMAX
VARIABLE #IN   0 #IN !
CREATE INK IMAX CELLS ALLOT
CREATE INP IMAX CELLS ALLOT
CREATE INO IMAX CELLS ALLOT
: INFIX ( kind prec opcode -- )
   #IN @ CELLS INO + !  #IN @ CELLS INP + !  #IN @ CELLS INK + !  1 #IN +! ;
: IN-FIND ( kind -- i|-1 ) {: k -- i :}
   #IN @ 0 ?DO k I CELLS INK + @ = IF I UNLOOP EXIT THEN LOOP -1 ;

\ || and && are NOT here: they are short-circuit branches, so they are
\ node kinds with methods rather than rows with an opcode.
Or   5 oOR  INFIX   Xor 6 oXOR INFIX   And 7 oAND INFIX
Eq   8 oEQ  INFIX   Ne  8 oNE  INFIX
Lt   9 oLT  INFIX   Gt  9 oGT  INFIX   Le  9 oLE  INFIX   Ge 9 oGE INFIX
Shl 10 oSHL INFIX   Shr 10 oSHR INFIX
Add 11 oADD INFIX   Sub 11 oSUB INFIX
Mul 12 oMUL INFIX   Div 12 oDIV INFIX  Mod 12 oMOD INFIX

\ L op= R is L = L op R, the lvalue's tree in both places (c4lc-parse's
\ p:compound) -- unless evaluating L does something (EFFECTS?), when it
\ is n_opasgn and gen.f evaluates L once. The binary operator an
\ assignment operator stands for, or 0
: COMPOUND-OF ( kind -- kind' | 0 ) {: k -- k' :}
   k AddA = IF Add EXIT THEN  k SubA = IF Sub EXIT THEN  k MulA = IF Mul EXIT THEN
   k DivA = IF Div EXIT THEN  k ModA = IF Mod EXIT THEN  k ShlA = IF Shl EXIT THEN
   k ShrA = IF Shr EXIT THEN  k AndA = IF And EXIT THEN  k OrA = IF Or EXIT THEN
   k XorA = IF Xor EXIT THEN  0 ;

DEFER PARSE-TYPE                        \ members are declarations too, and
DEFER BASE-TYPE                         \ sizeof appears inside constants
DEFER STARS ( t -- t' )
\ The qualifiers of the base type just parsed (BQ), and of a declarator
\ after its stars (DQ): set DQ from BQ, call STARS, read DQ back.
VARIABLE BQ   0 BQ !
VARIABLE DQ   0 DQ !


: NAME=? ( a1 u1 a2 u2 -- f ) {: a u b v -- f :}
   u v <> IF 0 EXIT THEN  a b u BYTES= ;

\ does a token of kind k start a type? (here for a cast in a constant)
: KIND-TYPE? ( k -- f ) {: k -- f :}
   k Int = k Char = OR k Void = OR k Struct = OR k Union = OR k Enum = OR
   k Const = OR k Volatile = OR k Signed = OR k Unsigned = OR
   k Short = OR k Long = OR ;

\ -- constant expressions ------------------------------------------------
\ enum bodies and initialisers need values, not code, and they need the
\ same precedence the code path uses -- so this walks the same table and
\ applies the opcodes numerically instead of emitting them. C's
\ comparisons yield 0 or 1 where Forth's yield 0 or -1, which is one AND.

\
\ M4: every value carries its type, in CTY, and two are combined by
\ TFOLD (emit.f) -- the arithmetic the tree pass folds with and the one
\ c4lc's p:tfold does -- so `0xFFFFFFFFu >> 4` is a logical shift here
\ exactly as it is at run time, and a plain int >> is arithmetic, which
\ it was in c4lc and was NOT here: this used Forth's RSHIFT.
DEFER CEXPR
DEFER CONST-EXPR                        \ the whole thing, ?: and all
VARIABLE CTY   1 CTY !
: CAPPLY ( a at b bt op -- v ) {: a at b bt o | v ok -- v :}
   a at b bt o TFOLD TO ok TO v
   ok 0= IF ." c4fc: that operator is not allowed in a constant" .AT CR ABORT THEN
   FTY @ CTY !  v ;

\ a literal's type: what a U suffix makes of it
: LIT-TYPE ( v kind -- t ) {: v k -- t :}
   k NumUL = IF t_ulong EXIT THEN
   k NumL = IF t_long EXIT THEN
   k NumU = IF
      W64? IF v 0< v M32 > OR IF t_ulong EXIT THEN THEN
      t_uint EXIT THEN
   \ one that no 32 bits hold is a long too (c4lc-parse's p:longnum?)
   W64? IF v 0< v M32 > OR IF t_long EXIT THEN THEN
   t_int ;

\ sizeof in a constant: of a type, or (M9) SIZEOF-NODE of what EXPR
\ makes of an expression, all defined further down
DEFER CSIZEOF-EXPR ( -- n )
DEFER CSIZEOF-UNARY ( -- n )
DEFER CADDR-UNARY ( -- n )              \ &X, defined with them
: CPRIMARY ( -- v ) {: | s v -- v :}
   TK NUMK?      IF TV TK LIT-TYPE CTY !  TV TNEXT EXIT THEN
   TK Sub    = IF TNEXT 13 CEXPR TO v  0 t_int v CTY @ oSUB CAPPLY EXIT THEN
   TK Add    = IF TNEXT 13 CEXPR EXIT THEN
   TK Not    = IF TNEXT 13 CEXPR 0= 1 AND t_int CTY ! EXIT THEN
   TK Tilde  = IF TNEXT 13 CEXPR TO v  -1 t_int v CTY @ oXOR CAPPLY EXIT THEN
   \ &X: offsetof as libc.h spells it, ((int)&((T *)0)->m)
   TK And    = IF TNEXT CADDR-UNARY t_int CTY ! EXIT THEN
   \ a cast (docs/ports-feasibility.md §8, step 4): the operand converted
   \ as the generated code converts it, c4lc-parse's p:constcast. A
   \ pointer type keeps the value.
   TK Lparen =  TP @ 1+ TOKS V@ t.kind @ KIND-TYPE? AND IF
      TNEXT PARSE-TYPE TO s  Rparen WANT
      13 CEXPR TO v
      s T-STRUCT? IF ." c4fc: " TOK@ .WHERE ." : a constant was expected" CR ABORT THEN
      s T-ARITH? IF
         s t_int = CTY @ t_uint = AND W64? AND IF v 32 SEXT TO v THEN
         s CTY !  v s CONVVAL EXIT THEN
      t_int CTY !  v EXIT THEN
   TK Lparen = IF TNEXT CONST-EXPR Rparen WANT EXIT THEN
   \ sizeof of a type, or of a string literal: its bytes and the NUL (M7b)
   TK Sizeof = IF TNEXT
      TK Lparen <> IF CSIZEOF-UNARY t_size CTY ! EXIT THEN   \ sizeof NAME
      Lparen WANT
      TK Str = IF
         0 TO v  BEGIN TK Str = WHILE v TL + TO v TNEXT REPEAT
         Rparen WANT t_size CTY !  v 1+ EXIT THEN
      CSIZEOF-EXPR Rparen WANT t_size CTY ! EXIT THEN
   TK Id = IF
      TV TL ST-FIND TO s
      s 0= IF ." c4fc: unknown name in a constant" .AT CR ABORT THEN
      \ a static const scalar with a constant initialiser is one too
      s y.cv @ IF TNEXT s y.cty @ CTY !  s y.cval @ EXIT THEN
      s y.class @ c_const <> IF ." c4fc: not a constant" .AT CR ABORT THEN
      TNEXT t_int CTY !  s y.val @ EXIT
   THEN
   ." c4fc: " TOK@ .WHERE ." : a constant was expected" CR ABORT ;

: (CEXPR) ( lev -- v ) {: lev | v vt i p r -- v :}
   CPRIMARY TO v   CTY @ TO vt
   BEGIN
      TK IN-FIND TO i
      i 0< IF vt CTY ! v EXIT THEN
      i CELLS INP + @ TO p
      p lev < IF vt CTY ! v EXIT THEN
      TNEXT
      p 1+ CEXPR TO r
      v vt r CTY @ i CELLS INO + @ CAPPLY TO v   CTY @ TO vt
   AGAIN ;
' (CEXPR) IS CEXPR
\ && and || (M7b), both sides always read: a constant has nothing to
\ skip. Then ?: at the top, which libbb.h's compile-time checks need.
: C-LAND ( -- v ) {: | v r -- v :}
   5 CEXPR TO v
   BEGIN TK Lan = WHILE
      TNEXT 5 CEXPR TO r   v 0<> r 0<> AND 1 AND TO v   t_int CTY !
   REPEAT v ;
: C-LOR ( -- v ) {: | v r -- v :}
   C-LAND TO v
   BEGIN TK Lor = WHILE
      TNEXT C-LAND TO r   v 0<> r 0<> OR 1 AND TO v   t_int CTY !
   REPEAT v ;
: C-COND ( -- v ) {: | c a at b bt -- v :}
   C-LOR TO c
   TK Cond = IF
      TNEXT RECURSE TO a  CTY @ TO at  Colon WANT  RECURSE TO b  CTY @ TO bt
      c IF at CTY ! a ELSE bt CTY ! b THEN EXIT THEN
   c ;
' C-COND IS CONST-EXPR

\ -- static locals (M7b) ---------------------------------------------------
\ A static local is a global named FUNCTION.NAME, as c4lc-parse's
\ p:statics names it: DECL declares it, under that name from the start
\ (so it cannot merge with a global of the plain name), and SALIAS maps
\ the plain name to it inside the function. The records are kept past
\ the function's end by STATICS-KEEP, which FUNCTION calls where it used
\ to drop the whole scope.
DEFER DECL-D
VARIABLE CURFN-A   VARIABLE CURFN-U       \ the function being parsed
VARIABLE PROTO-MORE   0 PROTO-MORE !     \ FUNCTION left a prototype's comma for DECL
VARIABLE ST-MANGLE   0 ST-MANGLE !        \ DECL is declaring a static local
VARIABLE FN-STATICS  0 FN-STATICS !
32 CONSTANT SAL-MAX
CREATE SALA SAL-MAX CELLS ALLOT   CREATE SALU SAL-MAX CELLS ALLOT
CREATE SALMA SAL-MAX CELLS ALLOT  CREATE SALMU SAL-MAX CELLS ALLOT
VARIABLE SALN   0 SALN !
CREATE SLI SAL-MAX CELLS ALLOT   VARIABLE SLN   0 SLN !   \ their STN indices
: STATICS-RESET ( a u -- )  CURFN-U ! CURFN-A !  0 SALN !  0 SLN !  0 FN-STATICS ! ;
: SALIAS ( a u -- a' u' ) {: a u -- a u :}
   SALN @ 0 ?DO
      I CELLS SALU + @ u = IF
         I CELLS SALA + @ a u BYTES= IF
            I CELLS SALMA + @  I CELLS SALMU + @  UNLOOP EXIT THEN
      THEN
   LOOP a u ;
: MANGLE ( a u -- a' u' ) {: a u | d n -- a u :}
   SALN @ SAL-MAX < 0= IF ." c4fc: too many static locals in one function" .AT CR ABORT THEN
   CURFN-U @ 1+ u + TO n   n 1+ ALLOT: TO d
   CURFN-A @ d CURFN-U @ MOVE   46 d CURFN-U @ + C!   a d CURFN-U @ + 1+ u MOVE
   a SALN @ CELLS SALA + !   u SALN @ CELLS SALU + !
   d SALN @ CELLS SALMA + !  n SALN @ CELLS SALMU + !   1 SALN +!
   d n ;
: STATIC-DECL ( -- ) {: | sb -- :}
   STN @ TO sb
   -1 ST-MANGLE !  DECL-D  0 ST-MANGLE !
   STN @ sb ?DO
      SLN @ SAL-MAX < 0= IF ." c4fc: too many static locals in one function" .AT CR ABORT THEN
      I SLN @ CELLS SLI + !  1 SLN +!
   LOOP
   -1 FN-STATICS ! ;
\ `extern int forwardmove[2];` and `void V_MarkRect(int, int, int, int);`
\ in a block (docs/ports-feasibility.md §8, step 1): DECL declares them,
\ and they are kept past the function's end with its static locals,
\ which is where c4lc puts them (p:blockexterns). A prototype's FUNCTION
\ starts a frame count of its own, so the block's is kept aside.
: BLOCK-EXTERN ( -- ) {: | sb nl -- :}
   STN @ TO sb   NLOC @ TO nl
   DECL-D
   nl NLOC !
   STN @ sb ?DO
      SLN @ SAL-MAX < 0= IF ." c4fc: too many static locals in one function" .AT CR ABORT THEN
      I SLN @ CELLS SLI + !  1 SLN +!
   LOOP
   -1 FN-STATICS ! ;
\ does the declaration at hand declare a function, `T *name(...)`, before
\ any initializer? Then it is a prototype line, BLOCK-EXTERN's. A line
\ that declares a local beside one is refused: c4lc takes it, c4fc not yet.
: PROTO-LINE? ( -- f ) {: | i k d init pr lo pk -- f :}
   TP @ TO i   0 TO d   0 TO init   0 TO pr   0 TO lo   0 TO pk
   BEGIN
      k TO pk   i TOKS V@ t.kind @ TO k
      k Eof = d 0= k Semi = AND OR IF
         pr lo AND IF ." c4fc: a prototype and a local in one declaration" .AT CR ABORT THEN
         pr EXIT THEN
      d 0= k Assign = AND IF -1 TO init THEN
      d 0= k Comma = AND IF 0 TO init THEN
      \ a struct's, a union's or an enum's tag names no declarator
      d 0= init 0= AND k Id = AND  pk Struct = pk Union = OR pk Enum = OR 0= AND IF
         i 1+ TOKS V@ t.kind @ Lparen = IF -1 TO pr ELSE -1 TO lo THEN THEN
      \ a function pointer's name is a local's
      d 0= init 0= AND k Lparen = AND IF i 1+ TOKS V@ t.kind @ Mul = IF -1 TO lo THEN THEN
      k Lparen = k Brak = OR k Lbrace = OR IF d 1+ TO d THEN
      k Rparen = k Rbrak = OR k Rbrace = OR IF d 1- TO d THEN
      i 1+ TO i
   AGAIN ;
\ The function's scope ends at BASE, but its static locals' records live
\ on, after whatever was at BASE: c4lc declares them just before the
\ function, and among globals that is the same place.
: STATICS-KEEP ( base -- ) {: b | buf -- :}
   SLN @ 0= IF b STN ! EXIT THEN
   SLN @ SYMR * ALLOT: TO buf
   SLN @ 0 ?DO  I CELLS SLI + @ ST[]  buf I SYMR * +  SYMR MOVE  LOOP
   b STN !
   SLN @ 0 ?DO  buf I SYMR * +  STN @ ST[]  SYMR MOVE  1 STN +!  LOOP ;

\ -- function-pointer declarators (M7b) -----------------------------------
\ `T (*name)(params)`, `T (*name[N])(params)`, nameless in a cast or a
\ parameter. c4 calls through any word, so the declarator declares an
\ int, or an array of them -- or, when the function returns something
\ else, a word whose type says what (types.f's FN-TYPE): c4lc-parse's
\ p:fnptrdecl. The parameter list
\ is skipped token by token there and here, so a struct first named in
\ it gets an id in neither.
: FNPTR? ( -- f )  TK Lparen =  TP @ 1+ TOKS V@ t.kind @ Mul = AND ;
: SKIP-PARENS ( -- ) {: | d -- :}           \ a ( to its matching ), inclusive
   0 TO d
   BEGIN
      TK Eof = IF ." c4fc: unterminated parameter list" .AT CR ABORT THEN
      TK Lparen = IF d 1+ TO d THEN
      TK Rparen = IF d 1- TO d THEN
      TNEXT
      d 0=
   UNTIL ;
\ ( * [qualifiers] [NAME] [[N]] ) ( ... ): the name (0 0 when there is
\ none) and the array size (-1 when it is no array, 0 for []); FN-TY the
\ declarator's type, an int, or a pointer to rows. LAST-TY is what STARS
\ made last (c4lc-parse's p:lastty). FNPTR-DECL is after MORE-DIMS.
VARIABLE FN-TY   1 FN-TY !
VARIABLE LAST-TY   1 LAST-TY !

\ -- nodes --------------------------------------------------------------

\ -- expressions --------------------------------------------------------

DEFER EXPR                              \ ( lev -- node )

: TYPE? ( -- f )  TK KIND-TYPE? ;

\ Members are laid out one cell at a time: c4lc gives a char member a
\ whole cell, which is visible the moment a struct starts with two of
\ them -- { char a; char b; int c; } is twenty-four bytes and b is at
\ eight, not one.
\
\ A UNION lays every member at 0 and is as big as its biggest, rounded up
\ to a word, as c4lc-gen's g:slayout does it. It used to be laid out as
\ a struct here, so x.c of `union { int i; char c; } x` was at 8 and
\ sizeof was 16 (found by M7b's aggregate initializers).
\ T a[N][M]...: the dimensions after the first, made the element type's
\ rows, the innermost first -- c4lc-parse's p:elemty, at the same point
CREATE DIMBUF 16 CELLS ALLOT
VARIABLE LB-ELEM   0 LB-ELEM !          \ the element type LOCAL-BRACES fills
: MORE-DIMS ( t -- t' ) {: t | n -- t :}
   0 TO n
   BEGIN TK Brak = WHILE
      TNEXT CONST-EXPR DIMBUF n CELLS + !  n 1+ TO n  Rbrak WANT
   REPEAT
   BEGIN n 0> WHILE  n 1- TO n  t DIMBUF n CELLS + @ ROW-TYPE TO t  REPEAT
   t ;
: FNPTR-DECL ( -- a u n ) {: | a u n rt -- a u n :}
   LAST-TY @ TO rt
   TNEXT TNEXT
   BEGIN TK Const = TK Volatile = OR WHILE TNEXT REPEAT
   0 TO a  0 TO u  -1 TO n
   TK Id = IF TV TO a  TL TO u  TNEXT THEN
   TK Brak = IF
      TNEXT  TK Rbrak = IF 0 TO n ELSE CONST-EXPR TO n THEN  Rbrak WANT
   THEN
   Rparen WANT
   \ `T (*p)[N]`, `(T (*)[N])`: a pointer to an array, a row of the type
   \ the stars made (c4lc-parse's p:arrptrdecl)
   TK Brak = IF  rt MORE-DIMS 2 + FN-TY !  a u n EXIT THEN
   TK Lparen <> IF ." c4fc: the parameter list of a function pointer was expected" .AT CR ABORT THEN
   SKIP-PARENS   rt FN-TYPE FN-TY !
   a u n ;
\ C's layout (M9, c4lc-parse's p:slayout): each member at a multiple of its
\ own alignment, the struct as aligned as its most aligned member.
\ #pragma pack(n) caps a member's alignment at n (PACK-NOW, 0 for none,
\ from the preprocessor's Pack tokens), and with it the struct's.
VARIABLE PACK-NOW   0 PACK-NOW !
: PACKED ( a -- a' )  PACK-NOW @ ?DUP IF MIN THEN ;
\ Bit-fields (c4lc-parse's p:bflay, docs/c4cxx-plan.md 3.9): `T name : W`
\ is W bits of a unit of T's size, at MB-OFF, from bit MB-BO up. gcc's
\ layout by default: a field starts at the next bit unless it would cross
\ a boundary of its type's alignment, `T : 0` goes to the next boundary,
\ an unnamed field adds nothing to the struct's alignment, and a #pragma
\ pack that lowers a field type's alignment is refused. -mms-bitfields is
\ MSVC's (and gcc -mms-bitfields's): a unit holds the fields that follow
\ while they are of a type of its size and fit, and any other member or
\ `T : 0` closes it.
VARIABLE MSBF      0 MSBF !     \ -mms-bitfields
VARIABLE BF-END   -1 BF-END !   \ gcc's: the bit after the last member, while they are bit-fields
VARIABLE BF-UO                  \ MSVC's open unit: its offset, its size (0: none), its bits used
VARIABLE BF-US     0 BF-US !
VARIABLE BF-UB     0 BF-UB !
: BF-TYPE? ( t -- f )
   DUP t_char = OVER t_int = OR OVER t_long = OR OVER t_uchar = OR OVER t_schar = OR
   OVER t_short = OR OVER t_ushort = OR OVER t_uint = OR SWAP t_ulong = OR ;
: BF-UNS? ( t -- f )  DUP t_uchar = OVER t_ushort = OR OVER t_uint = OR SWAP t_ulong = OR ;
\ the widest a field may be: its type's bits (uint's value is 32 bits on a
\ 64-bit target too)
: BF-MAX ( t -- n )  DUP t_uint = W64? AND IF DROP 32 ELSE T-SIZE 8 * THEN ;
\ a named field's record: its value an int, unless it is unsigned and as
\ wide as the word
: BF-MEM, ( k a u t w q uo bo -- ) {: k a u t w q uo bo | vt -- :}
   t BF-UNS? w WBITS = AND IF t ELSE t_int THEN TO vt
   k a u vt uo 0 MEM,  q MEM-Q!  bo w t T-SIZE t BF-UNS? 0= MEM-BF! ;
: BF-MEMBER ( k a u t w q isu off mx al -- off' mx' al' )
   {: k a u t w q isu off mx al | s na ma ub sb0 sb eb uo bo fits -- off mx al :}
   t BF-TYPE? 0= IF ." c4fc: a bit-field of a type other than an integer type" .AT CR ABORT THEN
   w 0< IF ." c4fc: a bit-field of negative width" .AT CR ABORT THEN
   w t BF-MAX > IF ." c4fc: a bit-field wider than its type" .AT CR ABORT THEN
   w 0= a 0<> AND IF ." c4fc: a named bit-field of width 0" .AT CR ABORT THEN
   t T-SIZE TO s   t T-ALIGN TO na   na PACKED TO ma
   MSBF @ IF
      w 0= IF 0 BF-US !  off mx al EXIT THEN
      isu 0= BF-US @ s = AND  BF-UB @ w + s 8 * > 0= AND TO fits
      isu IF 0 ELSE fits IF BF-UO @ ELSE off ma ALIGN-UP THEN THEN TO uo
      fits IF BF-UB @ ELSE 0 THEN TO bo
      isu IF 0 BF-US ! ELSE uo BF-UO !  s BF-US !  bo w + BF-UB ! THEN
      a IF k a u t w q uo bo BF-MEM, THEN
      isu fits OR IF off ELSE uo s + THEN   s mx MAX   ma al MAX  EXIT
   THEN
   ma na < IF ." c4fc: a bit-field in a packed struct takes -mms-bitfields" .AT CR ABORT THEN
   ma 8 * TO ub
   isu IF 0 ELSE BF-END @ 0< IF off 8 * ELSE BF-END @ THEN THEN TO sb0
   w 0= IF sb0 ub ALIGN-UP ELSE
      sb0 ub /  sb0 w 1- + ub /  = IF sb0 ELSE sb0 ub ALIGN-UP THEN THEN TO sb
   sb w + TO eb
   sb ub / ma * TO uo
   isu IF -1 ELSE eb THEN BF-END !
   a IF k a u t w q uo sb uo 8 * - BF-MEM, THEN
   isu IF off ELSE eb 7 + 8 / THEN
   w 7 + 8 / mx MAX
   a IF ma al MAX ELSE al THEN ;
: PARSE-MEMBERS ( k isu -- )
   {: k isu | t a u off n ag mt et bq q fn mx sz al ma bw bf s1 s2 s3 s4 -- :}
   Lbrace WANT
   0 TO off   0 TO mx   1 TO al
   \ a struct defined in a member's type lays itself out in between
   BF-END @ TO s1  BF-US @ TO s2  BF-UO @ TO s3  BF-UB @ TO s4
   -1 BF-END !  0 BF-US !
   BEGIN TK Rbrace <> WHILE
      BASE-TYPE TO t   BQ @ TO bq
      BEGIN
         bq DQ !  t STARS TO mt   DQ @ TO q
         1 TO n   0 TO ag   0 TO bf   0 TO a  0 TO u
         TK Colon = IF
            TNEXT CONST-EXPR TO bw  1 TO bf  0 TO q    \ an unnamed bit-field
         ELSE FNPTR? IF
            FNPTR-DECL TO fn TO u TO a   FN-TY @ TO mt   0 TO q
            a 0= IF ." c4fc: bad struct member name" .AT CR ABORT THEN
            fn 0< 0= IF fn TO n  1 TO ag  mt DUP TO et 2 + TO mt THEN
         ELSE
            TV TO a  TL TO u  Id WANT
            TK Brak = IF
               TNEXT CONST-EXPR TO n Rbrak WANT   mt MORE-DIMS TO mt
               1 TO ag   mt DUP TO et 2 + TO mt   q 2 LSHIFT TO q
            THEN
            TK Colon = ag 0= AND IF TNEXT CONST-EXPR TO bw  1 TO bf THEN
         THEN THEN
         bf IF
            k a u mt bw q isu off mx al BF-MEMBER TO al TO mx TO off
         ELSE
            -1 BF-END !  0 BF-US !
            ag IF et ELSE mt THEN T-ALIGN PACKED TO ma
            ma al MAX TO al
            isu IF 0 ELSE off ma ALIGN-UP THEN TO off
            k a u mt off ag MEM,   q MEM-Q!   ag IF n et T-SIZE * MEM-ASZ! THEN
            n ag IF et ELSE mt THEN T-SIZE * TO sz
            isu IF
               sz mx MAX TO mx
            ELSE off sz + TO off THEN
         THEN
         TK Comma = WHILE TNEXT
      REPEAT
      Semi WANT
   REPEAT
   Rbrace WANT
   isu IF mx ELSE off THEN al ALIGN-UP  k CELLS ST-SIZE + !
   al k CELLS ST-ALIGN + !
   s1 BF-END !  s2 BF-US !  s3 BF-UO !  s4 BF-UB ! ;

\ Any run of the specifiers C allows -- const, volatile, signed,
\ unsigned, short, long, int, char, a struct or union -- in any order.
\ enum [TAG] [{ A, B = 5, C }] as a type specifier (M7b): an int, whose
\ constants the body defines -- c4lc-parse's p:enumspec.
\ Under -fshort-enums (c4lc-parse's p:enumtag) its type is the smallest
\ that holds the constants -- unsigned char, unsigned short or unsigned
\ int when none is negative, else signed char, short or int -- and a tag
\ keeps it for `enum TAG` without a body, the latest tag of the name
\ first. ENUM-SPEC leaves the type in ENUM-TY.
VARIABLE ENUM-TY
512 CONSTANT EMAX-TAG
CREATE ET-NAME EMAX-TAG CELLS ALLOT
CREATE ET-NLEN EMAX-TAG CELLS ALLOT
CREATE ET-TYPE EMAX-TAG CELLS ALLOT
VARIABLE #ETAGS   0 #ETAGS !
: ET-FIND ( a u -- t ) {: a u | i -- t :}
   #ETAGS @ TO i
   BEGIN i 0> WHILE
      i 1- TO i
      i CELLS ET-NLEN + @ u = IF
         i CELLS ET-NAME + @ a u BYTES= IF i CELLS ET-TYPE + @ EXIT THEN
      THEN
   REPEAT t_int ;
: ET-ADD ( a u t -- ) {: a u t | k -- :}
   #ETAGS @ TO k
   k EMAX-TAG < 0= IF ." c4fc: too many enum tags" .AT CR ABORT THEN
   a k CELLS ET-NAME + !  u k CELLS ET-NLEN + !  t k CELLS ET-TYPE + !
   k 1+ #ETAGS ! ;
: ENUM-FIT ( lo hi -- t ) {: lo hi -- t :}
   lo 0< 0= IF
      hi 255 > 0= IF t_uchar EXIT THEN
      hi 65535 > 0= IF t_ushort EXIT THEN
      t_uint EXIT THEN
   lo -128 < 0= hi 127 > 0= AND IF t_schar EXIT THEN
   lo -32768 < 0= hi 32767 > 0= AND IF t_short EXIT THEN
   t_int ;
: ENUM-SPEC ( -- ) {: | a u v ta tu lo hi n -- :}
   Enum WANT
   0 TO ta  0 TO tu  0 TO n
   TK Id = IF TV TO ta  TL TO tu  TNEXT THEN   \ an optional tag
   TK Lbrace = IF
      TNEXT  0 TO v
      BEGIN TK Rbrace <> WHILE
         TV TO a  TL TO u  Id WANT
         TK Assign = IF TNEXT CONST-EXPR TO v THEN
         a u c_const v t_int 0 0 ST,
         n 0= IF v TO lo  v TO hi ELSE
            v lo < IF v TO lo THEN  v hi > IF v TO hi THEN THEN
         n 1+ TO n
         v 1+ TO v
         TK Comma = IF TNEXT THEN
      REPEAT
      Rbrace WANT
      lo hi ENUM-FIT ENUM-TY !
      SHORTENUMS @ ta 0<> AND IF ta tu ENUM-TY @ ET-ADD THEN
   ELSE
      ta IF ta tu ET-FIND ELSE t_int THEN ENUM-TY !
   THEN ;

: (BASE-TYPE) ( -- t ) {: | k a u q sg un sh lg ch it st isu -- t :}
   0 TO q  0 TO sg  0 TO un  0 TO sh  0 TO lg  0 TO ch  0 TO it  -1 TO st
   BEGIN
      TK Const    = IF q 1 OR TO q  TNEXT 1 ELSE
      TK Volatile = IF q 2 OR TO q  TNEXT 1 ELSE
      TK Signed   = IF 1 TO sg TNEXT 1 ELSE
      TK Unsigned = IF 1 TO un TNEXT 1 ELSE
      TK Short    = IF 1 TO sh TNEXT 1 ELSE
      TK Long     = IF lg 1+ TO lg TNEXT 1 ELSE
      \ ch 2: plain char under -funsigned-char
      TK Char     = IF UCHAR @ IF 2 ELSE 1 THEN TO ch TNEXT 1 ELSE
      TK Void     = IF 1 TO ch TNEXT 1 ELSE
      TK Int      = IF 1 TO it TNEXT 1 ELSE
      TK Struct = TK Union = OR st 0< AND
         sg un + sh + lg + ch + it + 0= AND IF
         TK Union = TO isu
         TNEXT
         0 TO a  0 TO u
         TK Id = IF TV TO a  TL TO u  TNEXT THEN
         a u ST-FINDS TO k
         k 0< IF a u ST-NEW TO k THEN
         TK Lbrace = IF k isu PARSE-MEMBERS THEN
         k ST-TYPE TO st  1
      ELSE
      TK Enum = st 0< AND
         sg un + sh + lg + ch + it + 0= AND IF
         ENUM-SPEC  SHORTENUMS @ IF ENUM-TY @ TO st ELSE 1 TO it THEN  1
      ELSE 0
      THEN THEN THEN THEN THEN THEN THEN THEN THEN THEN THEN
   WHILE REPEAT
   q BQ !
   st 0< 0= IF st EXIT THEN
   ch IF un IF t_uchar ELSE sg IF t_schar ELSE
      ch 2 = IF t_uchar ELSE t_char THEN THEN THEN EXIT THEN
   sh IF un IF t_ushort ELSE t_short THEN EXIT THEN
   \ long long is the word on a 64-bit host, as in c4lc. On a 32-bit one
   \ c4lc makes it two words (M8, c4lc-design 14.7); c4fc does not, and
   \ says so rather than give a long long 32 bits.
   lg 1 > 1 CELLS 4 = AND IF
      ." c4fc: " TOK@ .WHERE ." : long long on a 32-bit target needs c4lc" CR ABORT THEN
   lg IF un IF t_ulong ELSE t_wlong THEN EXIT THEN
   un IF t_uint EXIT THEN
   sg it OR q OR IF t_int EXIT THEN
   ." c4fc: " TOK@ .WHERE ." : a type was expected" CR ABORT ;
' (BASE-TYPE) IS BASE-TYPE
\ Stars belong to the DECLARATOR, not to the base type: `int *a, *b;`
\ is two pointers and `int *a, b;` is a pointer and an int. Parsing them
\ with the base type made the second declarator inherit the first's, and
\ nothing caught it until a real header wrote both forms.
\ Each star moves DQ up a level, and its own const/volatile follow it.
: (STARS) ( t -- t' )
   BEGIN
      TK Mul = IF 2 + DQ @ 2 LSHIFT DQ ! TNEXT 1 ELSE
      TK Const = IF DQ @ 1 OR DQ ! TNEXT 1 ELSE
      TK Volatile = IF DQ @ 2 OR DQ ! TNEXT 1 ELSE 0 THEN THEN THEN
   WHILE REPEAT
   DUP LAST-TY ! ;
' (STARS) IS STARS
: (PARSE-TYPE) ( -- t )  BASE-TYPE  BQ @ DQ !  STARS ;
' (PARSE-TYPE) IS PARSE-TYPE
: SKIP-TYPE PARSE-TYPE DROP ;

\ A call's arguments, at most MAXARGS. There were room for eight and no
\ check, so a ninth (C4IX's boot_caps has nine) went past the cells into
\ whatever the arena held next: the first string literal among the
\ arguments, its bytes then written into the image as that pointer's.
32 CONSTANT MAXARGS
: ARGS ( -- args n ) {: | v n -- :}
   MAXARGS CELLS ALLOT: TO v   0 TO n
   TK Rparen <> IF
      BEGIN
         n MAXARGS = IF ." c4fc: " TOK@ .WHERE ." : more than 32 arguments" CR ABORT THEN
         1 EXPR v n CELLS + !  n 1+ TO n  TK Comma = WHILE TNEXT REPEAT
   THEN
   Rparen WANT
   v n ;

\ Adjacent string literals are one string, which is how a long message
\ is written across two lines. Expressions only, as in c4lc: an
\ initialiser takes the first literal and nothing more.
\
\ The bytes are copied into the ARENA and the data offset is not handed
\ out until emission, because c4lc allocates its literals during code
\ generation and the tree passes run before that: a string inside
\ `if (0)` costs nothing in c4lc's image and must cost nothing here.
CREATE SLBUF 8192 ALLOT
\ a string, or L"...", a wide one (c4lc-design 14.28); STR-LIT sets
\ SL-WIDE when one of those it joins is wide, as c4lc-parse's p:strlit
: STRK? ( k -- f )  DUP Str = SWAP WStr = OR ;
VARIABLE SL-WIDE   0 SL-WIDE !
: STR-LIT ( -- a u ) {: | n d -- a u :}
   0 TO n   0 SL-WIDE !
   BEGIN TK STRK? WHILE
      TK WStr = IF -1 SL-WIDE ! THEN
      n TL + 8192 > IF ." c4fc: string literal too long" .AT CR ABORT THEN
      TV SLBUF n + TL MOVE   n TL + TO n   TNEXT
   REPEAT
   n 1+ ALLOT: TO d   SLBUF d n MOVE
   d n ;

\ What sizeof says of an expression: a string literal is its bytes and
\ the NUL, a named array its storage, an array member its storage, and
\ anything else its type's size -- c4lc-gen's g:sizeofx and sizeofa.
: SIZEOF-NODE ( nd -- n ) {: nd | k s -- n :}
   nd @ TO k
   k n_str = IF nd >slen @ 1+ EXIT THEN
   k n_wstr = IF nd >slen @ 1+ CELLS EXIT THEN
   k n_var = k n_gvar = OR IF
      nd >sym @ TO s
      s y.agg @ IF s y.sz @ ELSE s y.ct @ T-SIZE THEN EXIT
   THEN
   k n_member = IF
      nd >mbit @ IF ." c4fc: sizeof of a bit-field" .AT CR ABORT THEN
      nd >magg @ IF nd >masz @ ELSE nd >mtype @ T-SIZE THEN EXIT
   THEN
   k n_index = IF nd >lhs @ CT T-DEREF T-SIZE EXIT THEN
   k n_deref = IF nd >opnd @ CT T-DEREF T-SIZE EXIT THEN
   nd CT T-SIZE ;

: PRIMARY ( -- node ) {: | s a u v k nd ct -- n :}
   TK Num = IF TV Num OVER SWAP LIT-TYPE TNEXT NUM-OF EXIT THEN
   TK NUMK? IF
      TV TK LIT-TYPE TO ct
      TV  ct t_uint = IF M32 AND THEN  ct NUM-OF  TNEXT EXIT THEN
   TK STRK? IF STR-LIT  SL-WIDE @ IF n_wstr ELSE n_str THEN  N2 EXIT THEN
   \ sizeof folds to a constant here, at parse time (M7b: of any
   \ expression, c4lc's sizeofa and sizeofe). A type in parentheses is a
   \ type; `sizeof(T[n])` is sizeof(T) * n, which is how Busybox writes
   \ BUILD_BUG_ON. Anything else is a unary expression, parenthesized or
   \ not, whose size SIZEOF-NODE reads off it without generating it.
   TK Sizeof = IF
      TNEXT
      TK Lparen =  TP @ 1+ TOKS V@ t.kind @ KIND-TYPE? AND IF
         TNEXT PARSE-TYPE T-SIZE t_size NUM-OF TO v
         TK Brak = IF
            TNEXT  1 EXPR TO nd  Rbrak WANT  Rparen WANT
            n_bin 4 CELLS NEW TO s
            v s >lhs !  nd s >rhs !  oMUL s >op !  s EXIT
         THEN
         Rparen WANT  v EXIT
      THEN
      13 EXPR SIZEOF-NODE t_size NUM-OF EXIT
   THEN
   TK Lparen = IF
      TNEXT
      TYPE? IF
         PARSE-TYPE TO ct   DQ @ TO k
         FNPTR? IF FNPTR-DECL DROP 2DROP  FN-TY @ TO ct  0 TO k THEN
         Rparen WANT   13 EXPR TO nd
         n_cast 4 CELLS NEW TO v
         nd v >expr !  ct v >ctype !  k v >cq !  v EXIT THEN
      1 EXPR TO nd
      TK Comma = IF
         16 CELLS ALLOT: TO v   nd v !  1 TO k
         BEGIN TK Comma = WHILE TNEXT  1 EXPR v k CELLS + !  k 1+ TO k REPEAT
         n_comma 4 CELLS NEW TO nd
         0 nd >fn !  v nd >args !  k nd >argn !
      THEN
      Rparen WANT  nd EXIT
   THEN
   TK Id = IF
      TV TO a  TL TO u  TNEXT
      \ __func__ (M7b): the function's name, a string, as c4lc's p:idexpr
      a u S" __func__" NAME=?  a u S" __FUNCTION__" NAME=? OR
      a u S" __PRETTY_FUNCTION__" NAME=? OR IF
         CURFN-A @ CURFN-U @ n_str N2 EXIT THEN
      a u SALIAS TO u TO a                \ a static local's own global
      a u ST-FIND TO s
      \ The discovery pass runs before anything is known, and a call may
      \ come before the definition with no prototype anywhere -- which
      \ is the very thing that pass exists to find out. Stand a
      \ placeholder in and carry on; its output is thrown away.
      s 0= IF
         COLLECT @ IF
            a u c_fun -1 t_int 0 0 ST,  STN @ 1- ST[] TO s
         ELSE ." c4fc: undeclared " a u TYPE .AT CR ABORT THEN
      THEN
      TK Lparen = IF
         TNEXT ARGS TO k TO v
         n_call 4 CELLS NEW TO nd
         s nd >fn !  v nd >args !  k nd >argn !
         s y.class @ c_builtin =  s y.val @ oALCA =  AND IF 1 FN-ALLOCA ! THEN
         nd EXIT
      THEN
      s y.class @ c_const = IF s y.val @ t_int NUM-OF EXIT THEN
      \ A function's name used as a value: its address escapes here, and
      \ this is the only place that can happen. Recording it HERE is why
      \ the inliner needs no walker to find address-taken functions --
      \ and why it cannot repeat c4lc's mistake of knowing only one of
      \ the two spellings (docs/inline-small-functions.md).
      s y.class @ c_fun = s y.class @ c_ext = OR IF
         1 s y.atk !
         s y.name @ s y.nlen @ ATK,
         s n_fnref N1 EXIT THEN
      s  s y.class @ c_glo = s y.class @ c_extg = OR IF n_gvar ELSE n_var THEN
      N1 EXIT
   THEN
   ." c4fc: " TOK@ .WHERE ." : an expression was expected" CR ABORT ;

: MEMBER ( base -- node ) {: b | t k i a u nd -- n :}
   \ n_member is four cells: base, offset, type, aggregate
   b CT T-DEREF TO t
   t T-STRUCT? 0= IF ." c4fc: not a structure" .AT CR ABORT THEN
   t T-INDEX TO k
   TV TO a  TL TO u  Id WANT
   k a u MEM-FIND TO i
   i 0< IF ." c4fc: no such member: " a u TYPE .AT CR ABORT THEN
   n_member 8 CELLS NEW TO nd
   b nd >lhs !
   i CELLS MB-OFF  + @ nd >moff !
   i CELLS MB-TYPE + @ nd >mtype !
   i CELLS MB-AGG  + @ nd >magg !
   i CELLS MB-QUAL + @ nd >mq !
   i CELLS MB-ASZ  + @ nd >masz !
   i CELLS MB-BW   + @ IF i 1+ ELSE 0 THEN nd >mbit !
   nd ;

\ what a call of the expression n calls: (*fp)(x) calls fp, but (*pf)(x),
\ pf a pointer to a function pointer, what pf points at; (*f)(x) and
\ (&f)(x), f a function, call f -- c4lc-gen's g:calltgt
: CALL-TGT ( n -- n' )
   DUP >TAG n_addr = IF DUP >opnd @ >TAG n_fnref = IF >opnd @ THEN EXIT THEN
   DUP >TAG n_deref = IF
      DUP >opnd @ >TAG n_fnref = IF >opnd @ EXIT THEN
      DUP >opnd @ >TAG n_addr = IF >opnd @ RECURSE EXIT THEN
      DUP >opnd @ CT T-PTR? IF EXIT THEN
      >opnd @ RECURSE THEN ;
: POSTFIX ( -- node ) {: | n k v nd -- n :}
   PRIMARY TO n
   BEGIN
      TK Brak = IF
         TNEXT  n  1 EXPR  n_index N2 TO n  Rbrak WANT
      ELSE TK Dot = IF
         TNEXT  n n_addr N1 MEMBER TO n     \ x.m is (&x)->m
      ELSE TK Arrow = IF
         TNEXT  n MEMBER TO n
      ELSE TK Inc = IF TNEXT n n_postinc N1 TO n
      ELSE TK Dec = IF TNEXT n n_postdec N1 TO n
      ELSE TK Lparen = IF
         \ a call through any expression (M7b); (*fp)(x) calls fp
         TNEXT  ARGS TO k TO v
         n CALL-TGT TO n
         n >TAG n_fnref = IF  n >sym @ TO n  n_call ELSE n_icall THEN
         4 CELLS NEW TO nd
         n nd >fn !  v nd >args !  k nd >argn !  nd TO n
      ELSE n EXIT
      THEN THEN THEN THEN THEN THEN
   AGAIN ;

\ Unary operators bind tighter than any infix one, so each parses its
\ operand at the Inc level. Negating a literal folds, as c4 does it --
\ which is why -1 is one IMM and not a multiply.
: UNARY ( -- node )
   TK Not   = IF TNEXT 13 EXPR n_not   N1 EXIT THEN
   TK Tilde = IF TNEXT 13 EXPR n_bnot  N1 EXIT THEN
   TK Sub   = IF TNEXT
                 TK Num = TK NumL = OR IF TV TK LIT-TYPE TV NEGATE SWAP TNEXT NUM-OF EXIT THEN
                 13 EXPR n_neg N1 EXIT THEN
   TK Add   = IF TNEXT 13 EXPR EXIT THEN            \ unary plus is nothing
   TK Mul   = IF TNEXT 13 EXPR n_deref N1 EXIT THEN
   TK And   = IF TNEXT 13 EXPR n_addr  N1 EXIT THEN
   TK Inc   = IF TNEXT 13 EXPR n_preinc N1 EXIT THEN
   TK Dec   = IF TNEXT 13 EXPR n_predec N1 EXIT THEN
   POSTFIX ;

\ Does evaluating this do anything -- a call, an assignment or a ++
\ anywhere in it? c4lc-parse's p:effects?. A compound assignment whose
\ lvalue does is n_opasgn, and every other stays L = L op R, which is
\ what the optimizer wants of i += 1. No locals: it recurses with the
\ expression, and c4th's locals stack is not checked.
: EFFECTS? ( n -- f )
   DUP >TAG
   DUP n_call = OVER n_icall = OR OVER n_asgn = OR OVER n_opasgn = OR
   OVER n_preinc = OR OVER n_predec = OR OVER n_postinc = OR OVER n_postdec = OR
   IF 2DROP -1 EXIT THEN
   DUP n_bin = OVER n_index = OR OVER n_lor = OR OVER n_land = OR IF
      DROP DUP >lhs @ RECURSE IF DROP -1 EXIT THEN  >rhs @ RECURSE EXIT THEN
   DUP n_member = IF DROP >lhs @ RECURSE EXIT THEN
   DUP n_cast = IF DROP >expr @ RECURSE EXIT THEN
   DUP n_not = OVER n_bnot = OR OVER n_neg = OR OVER n_deref = OR OVER n_addr = OR IF
      DROP >opnd @ RECURSE EXIT THEN
   DUP n_cond = IF
      DROP DUP >cond @ RECURSE IF DROP -1 EXIT THEN
      DUP >body @ RECURSE IF DROP -1 EXIT THEN
      >else @ RECURSE EXIT THEN
   n_comma = IF
      0 SWAP DUP >argn @ 0 ?DO DUP >args @ I CELLS + @ RECURSE ROT OR SWAP LOOP
      DROP EXIT THEN
   DROP 0 ;

: (EXPR) ( lev -- node ) {: lev | n i p r q nd -- n :}
   UNARY TO n
   BEGIN
      TK Assign = lev 1 <= AND IF
         TNEXT  n 1 EXPR n_asgn N2 TO n
      ELSE TK COMPOUND-OF TO q  q 0<> lev 1 <= AND IF
         TNEXT  1 EXPR TO r
         n_bin 4 CELLS NEW TO nd
         n nd >lhs !  r nd >rhs !  q IN-FIND CELLS INO + @ nd >op !
         n nd  n EFFECTS? IF n_opasgn ELSE n_asgn THEN  N2 TO n
      ELSE TK Cond = lev 2 <= AND IF
         TNEXT  1 EXPR TO r  Colon WANT  2 EXPR TO q
         n_cond 4 CELLS NEW TO nd
         n nd >cond !  r nd >body !  q nd >else !  nd TO n
      ELSE TK Lor = lev 3 <= AND IF
         TNEXT  n 4 EXPR n_lor N2 TO n
      ELSE TK Lan = lev 4 <= AND IF
         TNEXT  n 5 EXPR n_land N2 TO n
      ELSE
         TK IN-FIND TO i
         i 0< IF n EXIT THEN
         i CELLS INP + @ TO p
         p lev < IF n EXIT THEN
         TNEXT
         p 1+ EXPR TO r
         n_bin 4 CELLS NEW TO nd
         n nd >lhs !  r nd >rhs !  i CELLS INO + @ nd >op !
         nd TO n
      THEN THEN THEN THEN THEN
   AGAIN ;
' (EXPR) IS EXPR

\ -- statements ---------------------------------------------------------

DEFER STATEMENT                         \ blocks and statements nest
\ a local's brace list and its stores (M7b), with the global initializers
DEFER LOCAL-BRACES ( ag na -- ai iv ivn na' )
DEFER LOCAL-RECS ( ety cnt ai -- v )

\ An array or a struct takes as many frame slots as it takes cells, and
\ its name stands for the address of the LOWEST one -- locals grow
\ downwards, so int a[4] as the first local is slots 1..4 and a is
\ LEA -4.
: (CSIZEOF-EXPR) ( -- n )  TYPE? IF PARSE-TYPE T-SIZE ELSE 1 EXPR SIZEOF-NODE THEN ;
' (CSIZEOF-EXPR) IS CSIZEOF-EXPR
: (CSIZEOF-UNARY) ( -- n )  UNARY SIZEOF-NODE ;
' (CSIZEOF-UNARY) IS CSIZEOF-UNARY
\ &X in a constant (c4lc-parse's p:constaddr): X is a chain of -> and .
\ from a constant pointer, and its address is that pointer plus the
\ members' offsets -- offsetof's &((T *)0)->m. x.m is (&x)->m here.
: CADDR-BAD ( -- )
   ." c4fc: only offsetof's &((T *)0)->m has a constant address here" .AT CR ABORT ;
DEFER CADDR ( nd -- n )
: CPTR ( nd -- n )
   DUP @ n_cast = IF >expr @ RECURSE EXIT THEN
   DUP @ n_num = IF >val @ EXIT THEN
   DUP @ n_addr = IF >opnd @ CADDR EXIT THEN
   DROP CADDR-BAD ;
: (CADDR) ( nd -- n )
   DUP @ n_member <> IF DROP CADDR-BAD THEN
   DUP >mbit @ IF ." c4fc: the address of a bit-field in a constant" .AT CR ABORT THEN
   DUP >lhs @ CPTR  SWAP >moff @ + ;
' (CADDR) IS CADDR
: (CADDR-UNARY) ( -- n )  13 EXPR CADDR ;
' (CADDR-UNARY) IS CADDR-UNARY

\ A variable-length array, `int a[n];` (c4lc-design 14.28): c4lc has them,
\ c4fc not. c4fc takes C89's declarations only, at the top of a block, so
\ the C99 programs a configure script tries were never its to compile. An
\ array size naming a local (a parameter, a variable), outside a sizeof, is
\ one: refused here, by name, rather than as "not a constant".
: VLA-AT? ( -- f ) {: | i d k tk y -- f :}
   TP @ TO i   0 TO d
   BEGIN
      i TOKS V@ TO tk   tk t.kind @ TO k
      k Eof = IF 0 EXIT THEN
      d 0= k Rbrak = AND IF 0 EXIT THEN
      k Sizeof = IF 0 EXIT THEN
      k Id = IF
         tk t.val @ tk t.len @ ST-FIND TO y
         y IF y y.class @ c_loc = IF -1 EXIT THEN THEN
      THEN
      k Lparen = k Brak = OR IF d 1+ TO d THEN
      k Rparen = k Rbrak = OR IF d 1- TO d THEN
      i 1+ TO i
   AGAIN ;
: VLA-REFUSE ( -- )
   ." c4fc: a variable-length array: c4fc takes constant sizes only (c4lc has VLAs)" .AT CR ABORT ;
\ -- setjmp anywhere (plan-perl P1b, c4lc-design 14.52) ---------------
\ c4lc-parse's p:sjfix, node for node, so that the two give one image. A
\ setjmp that is not the whole condition of an if or a switch, nor a
\ whole expression statement (its !, its cast, == or != a constant, or a
\ comma ending in one of those), is hoisted into an if of its own ahead
\ of its statement,
\    if (__c4ix_setjmp(B)) $sj = __c4ix_jmpval(B); else $sj = 0;
\ and the statement reads $sj, a local taken where the statement is: the
\ slot c4lc's block declaration takes. A comma ending in the setjmp has
\ its other operands made statements first. c4fc has no typedef, so
\ setjmp.h is not for it: a source declares __c4ix_setjmp and
\ __c4ix_jmpval itself (src/tests/c4lc_sjany.c). The recursive words take
\ no locals: c4th's locals stack is not checked (EFFECTS?).

\ a call of __c4ix_setjmp
: SJCALL? ( n -- f )
   DUP 0= IF EXIT THEN
   DUP >TAG n_call <> IF DROP 0 EXIT THEN
   >fn @ DUP y.nlen @ 13 <> IF DROP 0 EXIT THEN
   y.name @ S" __c4ix_setjmp" BYTES= ;
\ a setjmp anywhere in it (c4lc's p:hassj?)
: HASSJ? ( n -- f )
   DUP 0= IF EXIT THEN
   DUP SJCALL? IF DROP -1 EXIT THEN
   DUP >TAG
   DUP n_bin = OVER n_index = OR OVER n_lor = OR OVER n_land = OR
   OVER n_asgn = OR OVER n_opasgn = OR IF
      DROP DUP >lhs @ RECURSE IF DROP -1 EXIT THEN  >rhs @ RECURSE EXIT THEN
   DUP n_member = IF DROP >lhs @ RECURSE EXIT THEN
   DUP n_cast = IF DROP >expr @ RECURSE EXIT THEN
   DUP n_not = OVER n_bnot = OR OVER n_neg = OR OVER n_deref = OR OVER n_addr = OR
   OVER n_preinc = OR OVER n_predec = OR OVER n_postinc = OR OVER n_postdec = OR IF
      DROP >opnd @ RECURSE EXIT THEN
   DUP n_cond = IF
      DROP DUP >cond @ RECURSE IF DROP -1 EXIT THEN
      DUP >body @ RECURSE IF DROP -1 EXIT THEN
      >else @ RECURSE EXIT THEN
   DUP n_icall = IF DROP DUP >fn @ RECURSE IF DROP -1 EXIT THEN n_call THEN
   DUP n_call = SWAP n_comma = OR IF
      0 SWAP DUP >argn @ 0 ?DO DUP >args @ I CELLS + @ RECURSE ROT OR SWAP LOOP
      DROP EXIT THEN
   DROP 0 ;
\ a shape the setjmp may keep, as a whole condition or statement
: SJSAFE? ( n -- f )
   DUP SJCALL? IF
      0 SWAP DUP >argn @ 0 ?DO DUP >args @ I CELLS + @ HASSJ? ROT OR SWAP LOOP
      DROP 0= EXIT THEN
   DUP 0= IF EXIT THEN
   DUP >TAG
   DUP n_not = IF DROP >opnd @ RECURSE EXIT THEN
   DUP n_cast = IF DROP >expr @ RECURSE EXIT THEN
   DUP n_bin = IF
      DROP DUP >op @ DUP oEQ = SWAP oNE = OR 0= IF DROP 0 EXIT THEN
      DUP >lhs @ RECURSE 0= IF DROP 0 EXIT THEN
      >rhs @ >TAG n_num = EXIT THEN
   n_comma = IF
      DUP >argn @ 1- 0 ?DO DUP >args @ I CELLS + @ HASSJ? IF DROP 0 UNLOOP EXIT THEN LOOP
      DUP >args @ OVER >argn @ 1- CELLS + @ RECURSE NIP EXIT THEN
   DROP 0 ;

\ the statements hoisted ahead of the one in hand
64 CONSTANT SJMAX
CREATE SJPRE SJMAX CELLS ALLOT   VARIABLE SJN   0 SJN !
VARIABLE SJK   0 SJK !                \ a child of this node held one
: SJ+ ( stmt -- )
   SJN @ SJMAX < 0= IF ." c4fc: too much ahead of a setjmp" .AT CR ABORT THEN
   SJPRE SJN @ CELLS + !  1 SJN +! ;
: SJNAME ( -- a u )  S" $sj" ;
\ the setjmp C: its if ahead, and $sj in its place
: SJONE ( c -- v ) {: c | a y f nd t e -- v :}
   c >args @ @ TO a
   a EFFECTS? IF ." c4fc: setjmp of a jmp_buf named with side effects (it is read twice)" .AT CR ABORT THEN
   a HASSJ? IF ." c4fc: a setjmp inside setjmp's argument" .AT CR ABORT THEN
   S" __c4ix_jmpval" ST-FIND TO f
   f 0= IF ." c4fc: setjmp where it is no whole condition needs __c4ix_jmpval declared" .AT CR ABORT THEN
   1 NLOC +!
   SJNAME c_loc NLOC @ NEGATE t_int 0 0 ST,   ST-LAST TO y
   1 CELLS ALLOT: TO t   a t !
   n_call 4 CELLS NEW TO nd   f nd >fn !  t nd >args !  1 nd >argn !
   y n_var N1  nd n_asgn N2  n_expst N1 TO t
   y n_var N1  0 t_int NUM-OF n_asgn N2  n_expst N1 TO e
   n_if 4 CELLS NEW TO nd   c nd >cond !  t nd >body !  e nd >else !
   nd SJ+
   y n_var N1 ;
DEFER SJHOIST ( n -- n' )
\ a child cell: hoisted in place if it holds the setjmp
: SJCELL ( addr -- )
   DUP @ HASSJ? IF
      SJK @ IF ." c4fc: two setjmps in one statement" .AT CR ABORT THEN
      -1 SJK !  DUP @ SJHOIST SWAP !
   ELSE DROP THEN ;
: SJARGS ( n -- )  DUP >argn @ 0 ?DO DUP >args @ I CELLS + SJCELL LOOP DROP ;
\ any other node: the child that holds it (c4lc's p:sjnode)
: SJNODE ( n -- n )
   SJK @ >R  0 SJK !
   DUP >TAG
   DUP n_bin = OVER n_index = OR OVER n_lor = OR OVER n_land = OR
   OVER n_asgn = OR OVER n_opasgn = OR IF DROP DUP >lhs SJCELL DUP >rhs SJCELL ELSE
   DUP n_member = IF DROP DUP >lhs SJCELL ELSE
   DUP n_cast = IF DROP DUP >expr SJCELL ELSE
   DUP n_not = OVER n_bnot = OR OVER n_neg = OR OVER n_deref = OR OVER n_addr = OR
   OVER n_preinc = OR OVER n_predec = OR OVER n_postinc = OR OVER n_postdec = OR IF
      DROP DUP >opnd SJCELL ELSE
   DUP n_cond = IF DROP DUP >cond SJCELL DUP >body SJCELL DUP >else SJCELL ELSE
   DUP n_icall = IF DROP DUP >fn SJCELL DUP SJARGS ELSE
   DUP n_call = SWAP n_comma = OR IF DUP SJARGS THEN
   THEN THEN THEN THEN THEN THEN
   R> SJK ! ;
\ a comma whose last operand holds it: the others first, as statements
: SJCOMMA ( n -- n' )
   DUP >argn @ 1- 0 ?DO DUP >args @ I CELLS + @ HASSJ? IF SJNODE UNLOOP EXIT THEN LOOP
   DUP >argn @ 1- 0 ?DO DUP >args @ I CELLS + @ n_expst N1 SJ+ LOOP
   DUP >args @ SWAP >argn @ 1- CELLS + @ SJHOIST ;
: (SJHOIST) ( n -- n' )
   DUP SJCALL? IF SJONE EXIT THEN
   DUP >TAG n_comma = IF SJCOMMA EXIT THEN
   SJNODE ;
' (SJHOIST) IS SJHOIST
\ what was hoisted, kept: its count, then the statements
: SJ-PACK ( -- pre ) {: | p -- p :}
   SJN @ 1+ CELLS ALLOT: TO p   SJN @ p !
   SJN @ 0 ?DO SJPRE I CELLS + @  p I 1+ CELLS + ! LOOP
   0 SJN !  p ;
\ an if's, a switch's or a return's expression, or an expression
\ statement's: PRE is 0, or what goes ahead of the statement
: SJ-COND ( c -- pre c' )
   DUP HASSJ? 0= IF 0 SWAP EXIT THEN
   DUP SJSAFE? IF 0 SWAP EXIT THEN
   0 SJN !  SJHOIST  SJ-PACK SWAP ;
\ the statement after what was hoisted, the two a block
: SJ-WRAP ( nd pre -- nd' ) {: nd p | n a -- r :}
   p 0= IF nd EXIT THEN
   p @ TO n   n 1+ CELLS ALLOT: TO a
   n 0 ?DO p I 1+ CELLS + @  a I CELLS + ! LOOP
   nd a n CELLS + !
   a n 1+ n_blk N2 ;
\ a loop's own parts, and initializers, take a setjmp only whole
: SJ-LOOP ( c -- c )
   DUP HASSJ? IF DUP SJSAFE? 0= IF
      ." c4fc: setjmp in a loop's condition: only as the whole condition" .AT CR ABORT THEN THEN ;
: SJ-INIT ( e -- e )
   DUP HASSJ? IF ." c4fc: setjmp in an initializer: assign it in a statement of its own" .AT CR ABORT THEN ;

: LOCAL-DECLS ( v -- ) {: v | ct dt t a u sz ag na iv ivn y nd nn bq q fn ai -- :}
   BEGIN TYPE? TK Static = OR TK Extern = OR WHILE
      TK Static = IF STATIC-DECL ELSE
      TK Extern = PROTO-LINE? OR IF BLOCK-EXTERN ELSE
      BASE-TYPE TO ct   BQ @ TO bq
      BEGIN
         bq DQ !  ct STARS TO dt   DQ @ TO q
         FNPTR? IF
            FNPTR-DECL TO fn TO u TO a   FN-TY @ TO dt   0 TO q
            a 0= IF ." c4fc: bad local declaration" .AT CR ABORT THEN
         ELSE
            TV TO a  TL TO u  Id WANT   -2 TO fn
         THEN
         dt TO t   0 TO sz   0 TO ag   -1 TO na
         fn -2 = IF TK Brak = ELSE fn 0< 0= THEN IF
            fn -2 = IF
               TNEXT
               TK Rbrak = IF -1 TO na ELSE VLA-AT? IF VLA-REFUSE THEN CONST-EXPR TO na THEN
               Rbrak WANT   dt MORE-DIMS TO dt
            ELSE fn TO na THEN
            1 TO ag   dt 2 + TO t   q 2 LSHIFT TO q
         ELSE
            dt T-STRUCT? IF dt T-SIZE TO sz THEN
         THEN
         \ the initialiser, which is CODE and belongs to the block
         0 TO iv   0 TO ivn   0 TO nd   0 TO ai
         TK Assign = IF
            TNEXT
            TK Lbrace =  ag dt T-STRUCT? OR  AND IF
               dt LB-ELEM !  ag na LOCAL-BRACES TO na TO ivn TO iv TO ai
            ELSE ag IF
               TK STRK? IF
                  TL TO ivn   ivn CELLS ALLOT: TO iv
                  ivn 0 ?DO TV I + C@  TK WStr = IF 255 AND THEN  iv I CELLS + ! LOOP
                  na 0< IF ivn 1+ TO na THEN
                  TNEXT
               ELSE
                  Lbrace WANT
                  256 CELLS ALLOT: TO iv   0 TO ivn
                  BEGIN TK Rbrace <> WHILE
                     CONST-EXPR iv ivn CELLS + !  ivn 1+ TO ivn
                     TK Comma = IF TNEXT THEN
                  REPEAT
                  Rbrace WANT
                  na 0< IF ivn TO na THEN
               THEN
            ELSE
               TK Lbrace = IF
                  TNEXT  1 EXPR SJ-INIT TO nd
                  TK Comma = IF TNEXT THEN  Rbrace WANT
               ELSE 1 EXPR SJ-INIT TO nd THEN
            THEN THEN
         THEN
         ag IF  na 1 < IF 1 TO na THEN  na dt T-SIZE * TO sz  THEN
         sz 0= IF
            1 NLOC +!
            a u c_loc NLOC @ NEGATE dt 0 0 ST,
         ELSE
            sz 1 CELLS 1- + 1 CELLS / NLOC +!
            a u c_loc NLOC @ NEGATE t 1 sz ST,
         THEN
         q ST-LAST y.q !
         ai IF
            STN @ 1- ST[] TO y
            n_lagg 4 CELLS NEW TO nn
            y nn >lsym !   sz nn >lbytes !
            dt  ag IF na ELSE -1 THEN  ai LOCAL-RECS nn >lrecs !
            nn v V,
         THEN
         \ iv alone is `= ""` or `= {}`: no values, every element zeroed
         nd 0<> ivn 0<> OR iv 0<> OR IF
            STN @ 1- ST[] TO y
            n_linit 7 CELLS NEW TO nn
            nd nn >expr !  y nn >isym !  iv nn >ivals !  ivn nn >ivn !
            ag IF na ELSE -1 THEN nn >icount !
            \ how an element is stored: 1 a byte, 2 two bytes, 0 a word
            ag IF dt T-BYTE? IF 1 ELSE dt T-HALF? IF 2 ELSE 0 THEN THEN
            ELSE 0 THEN nn >ibyte !
            nn v V,
         THEN
         TK Comma = WHILE TNEXT
      REPEAT
      Semi WANT
      THEN THEN
   REPEAT ;

\ Every block takes declarations, not just a function's outermost one:
\ C allows them at the top of any block and real code writes them there.
\ The frame only ever grows -- a nested block's slots are not reused
\ once it closes, which is what c4lc does too.
\
\ The statements are gathered in a GROWABLE vector and then copied into
\ the arena at their real size. They used to go straight into a fixed
\ 256-cell array with nothing checking the count, which is fine until a
\ switch with twenty-five arms writes past the end of it.
: COMPOUND ( -- node ) {: | v a n -- :}
   Lbrace WANT
   VEC ALLOT: TO v   v 64 VEC-INIT
   v LOCAL-DECLS
   BEGIN TK Rbrace <> WHILE  STATEMENT v V,  REPEAT
   Rbrace WANT
   v V# TO n
   n 1 MAX CELLS ALLOT: TO a
   n 0 ?DO I v V@  a I CELLS + !  LOOP
   a n n_blk N2 ;

256 CONSTANT CVMAX
CREATE CVAL CVMAX CELLS ALLOT   VARIABLE CVN   0 CVN !
: CASE-VALUE ( -- v )  CONST-EXPR ;

\ A full expression, the comma operator and all: what a statement, a
\ for clause, a condition and a return value are (c4lc's p:fullexpr).
\ Inside parentheses the primary parser takes the commas itself.
: FULLEXPR ( -- node ) {: | nd v k -- n :}
   1 EXPR TO nd
   TK Comma = IF
      16 CELLS ALLOT: TO v   nd v !  1 TO k
      BEGIN TK Comma = WHILE TNEXT  1 EXPR v k CELLS + !  k 1+ TO k REPEAT
      n_comma 4 CELLS NEW TO nd
      0 nd >fn !  v nd >args !  k nd >argn !
   THEN  nd ;

: (STATEMENT) ( -- node ) {: | c b e i s nd lo hi a u -- n :}
   TK Semi   = IF TNEXT n_empty 1 CELLS NEW EXIT THEN
   TK Lbrace = IF COMPOUND EXIT THEN
   TK If = IF
      TNEXT Lparen WANT FULLEXPR SJ-COND TO c TO a Rparen WANT
      STATEMENT TO b   0 TO e
      TK Else = IF TNEXT STATEMENT TO e THEN
      n_if 4 CELLS NEW TO nd
      c nd >cond !  b nd >body !  e nd >else !  nd a SJ-WRAP EXIT
   THEN
   TK While = IF
      TNEXT Lparen WANT FULLEXPR SJ-LOOP TO c Rparen WANT  STATEMENT TO b
      n_while 3 CELLS NEW TO nd
      c nd >cond !  b nd >body !  nd EXIT
   THEN
   TK Do = IF
      TNEXT STATEMENT TO b
      While WANT Lparen WANT FULLEXPR SJ-LOOP TO c Rparen WANT Semi WANT
      n_do 3 CELLS NEW TO nd
      c nd >cond !  b nd >body !  nd EXIT
   THEN
   TK For = IF
      TNEXT Lparen WANT
      0 TO i   TK Semi   <> IF FULLEXPR SJ-LOOP TO i THEN  Semi WANT
      0 TO c   TK Semi   <> IF FULLEXPR SJ-LOOP TO c THEN  Semi WANT
      0 TO s   TK Rparen <> IF FULLEXPR SJ-LOOP TO s THEN  Rparen WANT
      STATEMENT TO b
      n_for 5 CELLS NEW TO nd
      c nd >cond !  b nd >body !  i nd >init !  s nd >step !  nd EXIT
   THEN
   TK Switch = IF
      TNEXT Lparen WANT FULLEXPR SJ-COND TO c TO a Rparen WANT
      CVN @ TO i
      STATEMENT TO b
      CVN @ i = IF ." c4fc: a switch with no cases" .AT CR ABORT THEN
      CVAL i CELLS + @ TO lo   lo TO hi
      CVN @ i ?DO
         CVAL I CELLS + @ TO s
         s lo < IF s TO lo THEN
         s hi > IF s TO hi THEN
      LOOP
      n_switch 5 CELLS NEW TO nd
      c nd >cond !  b nd >body !  lo nd >lo !  hi nd >hi !
      i CVN !
      nd a SJ-WRAP EXIT
   THEN
   TK Case = IF
      TNEXT CASE-VALUE TO c Colon WANT
      c CVAL CVN @ CELLS + !  1 CVN +!
      c n_case N1 EXIT
   THEN
   TK Default = IF TNEXT Colon WANT n_default 1 CELLS NEW EXIT THEN
   TK Break    = IF TNEXT Semi WANT n_break 1 CELLS NEW EXIT THEN
   TK Continue = IF TNEXT Semi WANT n_cont  1 CELLS NEW EXIT THEN
   \ `return;` with no value is a void function leaving, and is a LEV
   \ with nothing computed before it.
   TK Return   = IF
      TNEXT  0 TO a  TK Semi = IF 0 ELSE FULLEXPR SJ-COND SWAP TO a THEN
      Semi WANT n_ret N1  a SJ-WRAP EXIT THEN
   \ goto and labels (M7b). `goto` is no keyword, here or in c4lc, so
   \ the statement is known by its shape: goto NAME ;  and  NAME :
   \ A label just before the closing brace labels an empty statement.
   TK Id = IF
      TV TL S" goto" NAME=?  TP @ 1+ TOKS V@ t.kind @ Id = AND IF
         TNEXT  TV TO a  TL TO u  TNEXT  Semi WANT   -1 FN-LABELS !
         n_goto 4 CELLS NEW TO nd
         a nd >lname !  0 nd >body !  u nd >llen !  nd EXIT
      THEN
      TP @ 1+ TOKS V@ t.kind @ Colon = IF
         TV TO a  TL TO u  TNEXT TNEXT   -1 FN-LABELS !
         TK Rbrace = IF n_empty 1 CELLS NEW ELSE STATEMENT THEN TO b
         n_labeled 4 CELLS NEW TO nd
         a nd >lname !  b nd >body !  u nd >llen !  nd EXIT
      THEN
   THEN
   FULLEXPR SJ-COND TO c TO a  Semi WANT  c n_expst N1  a SJ-WRAP ;
' (STATEMENT) IS STATEMENT


: BLOCK ( -- node )  COMPOUND ;

\ -- declarations -------------------------------------------------------

\ ... is not a special form: it is one more parameter, unnamed, and the
\ CALL SITE is where the work happens. That is why int vsum(int n, ...)
\ finds n at bp+3 and not bp+2.
\
\ `(void)` is no parameters at all. A parameter may have no name, as in
\ a prototype's `int f(int, char *)`; it gets an empty one, which no
\ lookup can find.
\ the words a parameter of type t takes: a struct's own size, rounded
\ up to words, for one passed by value (M9); else one
: PWORDS-OF ( t -- w )
   DUP T-STRUCT? IF T-SIZE 1 CELLS 1- + 1 CELLS / ELSE DROP 1 THEN ;
VARIABLE PWORDS   0 PWORDS !            \ what PARAMS's fixed parameters take
: PARAMS ( -- n va ) {: | n base ct va a u w s y -- n va :}
   Lparen WANT
   STN @ TO base   0 TO n   0 TO va
   TK Void =  TP @ 1+ TOKS V@ t.kind @ Rparen = AND IF TNEXT THEN
   TK Rparen <> IF
      BEGIN
         TK Dot = IF
            TNEXT Dot WANT Dot WANT
            1 TO va   n 1+ TO n
            0
         ELSE
            PARSE-TYPE TO ct
            FNPTR? IF
               FNPTR-DECL DROP TO u TO a   FN-TY @ TO ct
               a u c_loc 0 ct 0 0 ST,   0 ST-LAST y.q !   n 1+ TO n
            ELSE
            TK Id = IF TV TL ELSE S" " THEN
            c_loc 0 ct 0 0 ST,   DQ @ ST-LAST y.q !   n 1+ TO n
            TK Id = IF TNEXT THEN
            \ T name[] or T name[N]: C's parameter is a pointer to T
            TK Brak = IF
               TNEXT  TK Rbrak <> IF CONST-EXPR DROP THEN  Rbrak WANT
               ST-LAST y.ct @ MORE-DIMS 2 + ST-LAST y.ct !
               ST-LAST y.q @ 2 LSHIFT ST-LAST y.q !
            THEN
            \ a struct passed by value is its own storage, as a local one is
            ST-LAST y.ct @ T-STRUCT? IF
               1 ST-LAST y.agg !  ST-LAST y.ct @ T-SIZE ST-LAST y.sz ! THEN
            TK Comma <> TK Rparen <> AND IF Id WANT THEN
            THEN
            TK Comma =
         THEN
      WHILE TNEXT REPEAT
   THEN
   Rparen WANT
   \ c4 puts the LAST argument at bp+2. A parameter takes words -- one, or
   \ a struct's own -- and its slot is its lowest: the kth sits at
   \ bp + (words + va + 2) - (the words up to and including it)
   0 TO w
   n va - 0 ?DO  base I + ST[] y.ct @ PWORDS-OF w + TO w  LOOP
   w PWORDS !
   0 TO s
   n va - 0 ?DO
      base I + ST[] TO y
      y y.ct @ PWORDS-OF s + TO s
      w va + 2 + s -  y y.val !
   LOOP
   n va ;
\ does a parameter list pass a struct by value? Then a splice would hand
\ the callee the caller's own struct to change (c4lc-tree's t:sparams?)
: STRUCT-PARAMS? ( base n -- f ) {: b n -- f :}
   n 0 ?DO  b I + ST[] y.ct @ T-STRUCT? IF -1 UNLOOP EXIT THEN  LOOP  0 ;

\ Skip a function body at the TOKEN level -- no parse, so no string
\ literal is allocated and no symbol is made. A dead function has to
\ cost nothing at all, not merely emit nothing.
\ The parameters' types and masks, as two arrays of n cells: what a call
\ needs for the const check (M4), and what PREREGISTER carries across
\ the two passes.
: PSIG ( base n -- pt pq ) {: b n | pt pq -- pt pq :}
   n 1 MAX CELLS ALLOT: TO pt   n 1 MAX CELLS ALLOT: TO pq
   n 0 ?DO
      b I + ST[] y.ct @  pt I CELLS + !
      b I + ST[] y.q @   pq I CELLS + !
   LOOP
   pt pq ;
: SIG! ( y rq pt pq -- ) {: y rq pt pq -- :}
   rq y y.rq !  pt y y.pt !  pq y y.pq ! ;

: SKIP-BODY ( -- ) {: | d -- :}
   0 TO d
   BEGIN
      TK Eof = IF ." c4fc: unterminated function body" .AT CR ABORT THEN
      TK Lbrace = IF d 1+ TO d THEN
      TK Rbrace = IF d 1- TO d THEN
      TNEXT
      d 0=
   UNTIL ;

: FUNCTION ( a u ct sc at rq -- )
   {: a u ct sc at rq | base body y n va base0 fi entp inlsv sn bodytp pt pq -- :}
   STN @ TO base0
   a u ST-FIND TO y
   y 0= IF
      a u c_fun -1 ct 0 0 ST,
      STN @ 1- ST[] TO y
   THEN
   STN @ TO base   0 NLOC !
   PARAMS TO va TO n
   va y y.va !   n va - y y.nfix !   PWORDS @ y y.nfixw !
   base n va - PSIG TO pq TO pt
   \ Recorded from the PROTOTYPE as well as the definition: a variadic
   \ call site needs __c4cc_make_va, and a unit that only declares it --
   \ every C4IX module does -- still calls it.
   a u S" __c4cc_make_va" NAME=? IF y VA-MAKE ! THEN
   TK Semi = TK Comma = OR IF                \ a prototype and nothing more
      \ `void A(void), B(void);`: the comma is DECL's, for the next one
      TK Semi = IF TNEXT ELSE 1 PROTO-MORE ! THEN
      \ a definition's signature wins over a prototype's, as in c4lc
      y y.pt @ 0= IF y rq pt pq SIG! THEN
      COLLECT @ IF a u ct va PROTO, THEN
      OBJECT @ COLLECT @ 0= AND IF
         a u EXT-FIND TO fi
         fi 0< 0= IF c_ext y y.class !  fi y y.val ! THEN
      THEN
      base STN ! EXIT THEN
   \ A second body for one name in the unit, static or not, is an error:
   \ c4cc took the later one without a word (c4lc's g:prepass says so too)
   y y.def @ IF ." c4fc: redefinition of function " a u TYPE .AT CR ABORT THEN
   1 y y.def !
   \ Pass two of -O: a function nothing live can reach is skipped whole
   \ -- no symbol, no code, no strings, as if it had not been written.
   OPTIMIZE @ COLLECT @ 0= AND IF
      a u FN-LIVE? 0= IF
         1 NDROP +!  SKIP-BODY  base0 STN !  EXIT THEN
   THEN
   CHERE y y.val !
   y rq pt pq SIG!
   a u S" main" NAME=? IF CHERE ENTRY ! THEN
   \ 0x20 marks a variadic function, which is one byte and the last
   \ difference to fall out of the whole of F7.
   a u ct 129 CHERE  sc at OR  va IF 32 OR THEN  SYM,
   at 1 AND IF CHERE CONSN @ CELLS CONS @ + !  1 CONSN +! THEN
   at 2 AND IF CHERE DESN  @ CELLS DESS @ + !  1 DESN  +! THEN
   TP @ TO bodytp                       \ for the inliner's size budget
   0 FN-LABELS !
   a u STATICS-RESET
   0 FN-ALLOCA !
   BLOCK TO body                        \ parse first: ENT needs the count
   OPTIMIZE @ IF body FOLD TO body THEN
   \ Pass one of -O: who does this function reach, and is it a root?
   COLLECT @ IF
      a u FN-DEF TO fi
      fi ct  n va -  va FN-SIG!
      fi rq pt pq FN-SIG2!
      a u DG-DEF
      at 3 AND IF a u ROOT, THEN
      \ In object mode every non-static function is exported, so every
      \ one of them is a root: another unit may call it.
      OBJECT @ sc 8 <> AND IF a u ROOT, THEN
      a u S" main" NAME=? IF a u ROOT, THEN
      a u S" __c4cc_make_va" NAME=? IF a u ROOT, THEN
      fi CURFN !  body REFS  -1 CURFN !
   THEN
   LABEL-RESET
   \ Remember where the ENT is. A splice inside the body allocates more
   \ frame words, and by then this instruction is already emitted -- so
   \ its operand is patched afterwards rather than guessed at up front.
   \ OP2, lays down [op][operand], so the operand is the next word.
   \ __builtin_alloca's two words, S and T, after the locals (gen.f)
   FN-ALLOCA @ IF  NLOC @ 1+ NEGATE ALLOCA-S !  2 NLOC +!  ELSE  0 ALLOCA-S !  THEN
   0 ALLOCA-READY !
   CHERE TO entp
   0 TCUR !  0 TMAX !
   NLOC @ oENT OP2,
   \ S starts at the frame's bottom, its LEA patched with the ENT's
   ALLOCA-S @ IF
      ALLOCA-S @ oLEA OP2,  oPSH OP,  CHERE ALLOCA-P !  0 oLEA OP2,  oSI OP,
   THEN
   \ A function whose address is taken must not be spliced INTO: C4KE
   \ reads its ENT operand and jumps past it, so the frame that operand
   \ describes is a contract with code elsewhere, and a splice grows it.
   INLINING @ TO inlsv
   a u ATK? IF 0 INLINING ! THEN
   \ nor into one that calls __builtin_alloca: its S and T come after
   \ the locals, and c4lc's splices go before them (c4lc-tree's t:alloca?)
   FN-ALLOCA @ IF 0 INLINING ! THEN
   a u FN-NAME!  ct rq FN-RET!
   ULAB-RESET
   \ -O: who reads which name (tree.f's DS-NOTE) -- not while a callee may
   \ be spliced in, whose names the count would not have seen
   0 #DS !  0 DS-ON !
   OPTIMIZE @ INLINING @ 0= AND IF  -1 DS-COUNTING !  body REFS  0 DS-COUNTING !  -1 DS-ON !  THEN
   body STMT
   0 DS-ON !
   ULAB-CHECK
   inlsv INLINING !
   NLOC @ TMAX @ +  entp 1+ CELLS CODE @ + !
   ALLOCA-S @ IF  NLOC @ TMAX @ + NEGATE  ALLOCA-P @ 1+ CELLS CODE @ + !  THEN
   \ return emits its own LEV, so a function ending in one gets one LEV
   \ -- unless a branch lands here, in which case the LEV that is here
   \ belongs to the arm that took it and the other arm needs its own.
   LAST-OP oLEV <> LABEL-HERE? OR IF oLEV OP, THEN
   \ Worth splicing into its callers?
   \
   \ Size is measured in TOKENS -- the span this body consumed -- which
   \ the parser already knows and which needs no walk over the tree.
   \
   \ The parameters and locals are NOT dropped for a candidate: its body
   \ tree points at those symbol records, and a splice retargets their
   \ y.val to slots in the caller. Blanking the name length instead
   \ keeps them alive but unfindable, because ST-FIND matches on
   \ `y.nlen @ u =` and no identifier has length zero.
   STN @ base - TO sn
   INLINING @ COLLECT @ 0= AND
   va 0= AND  at 3 AND 0= AND  y y.atk @ 0= AND
   a u ATK? 0= AND
   a u S" main" NAME=? 0= AND
   TP @ bodytp - INLMAX @ <= AND
   base n va - STRUCT-PARAMS? 0= AND
   sn 0> AND
   FN-LABELS @ 0= AND                   \ a label spliced twice is placed twice
   FN-STATICS @ 0= AND                  \ a splice would retarget their records
   IF
      y body base sn n va - IC,
      sn 0 ?DO  0 base I + ST[] y.nlen !  LOOP
      EXIT
   THEN
   base STATICS-KEEP ;                  \ parameters and locals go out of scope

\ static is attrs 8, and extern declares without defining. __attribute__
\ ((constructor)) and ((destructor)) are 1 and 2, and also put the
\ function's code index in the image's constructor or destructor list --
\ which is what makes them run.
: STORAGE ( -- sc ) {: | sc -- sc :}
   0 TO sc
   BEGIN
      TK Static = IF 8 TO sc TNEXT 1 ELSE
      TK Extern = IF -1 TO sc TNEXT 1 ELSE 0 THEN THEN
   WHILE REPEAT
   sc ;
: ATTRS ( -- at ) {: | at -- at :}
   0 TO at
   BEGIN TK Attribute = WHILE
      TNEXT Lparen WANT Lparen WANT
      BEGIN TK Rparen <> WHILE
         TK Constructor = IF at 1 OR TO at THEN
         TK Destructor  = IF at 2 OR TO at THEN
         TNEXT
      REPEAT
      Rparen WANT Rparen WANT
   REPEAT
   at ;

\ An initialiser puts its bytes in region 1 and fixes the address there
\ and then, because region 1 begins at zero.
256 CONSTANT IVMAX
CREATE IVAL IVMAX CELLS ALLOT
: INIT-WRITE ( off elemtype n -- ) {: off et n | v -- :}
   n 0 ?DO
      IVAL I CELLS + @ TO v
      et T-BYTE? IF v off I + ID-C! ELSE
      et T-HALF? IF
         v 255 AND  off I 2* + ID-C!
         v 8 RSHIFT 255 AND  off I 2* 1+ + ID-C!
      ELSE v off I CELLS + ID-! THEN THEN
   LOOP ;

\ a record DECL has retired: no class anything walks, and no name
7 CONSTANT c_gone

\ -- aggregate initializers (M7b) ------------------------------------------
\ c4lc-gen's g:globalaggr, word for word. An initializer is first a tree:
\   kind 0 a number (cell 1), 1 a string (address, length), 2 a name
\   (address, length), 3 a brace list (a vector of nodes), 4 `[I] = X`
\   (I, X), 5 `.M = X` (address, length, X)
\ and then it is walked against the type twice, the same way both times:
\ AMODE 0 puts every string a POINTER takes into region 1, in order,
\ before the global -- as `char *s = "..."` always has -- and AMODE 1
\ writes each value at its offset in the global's zeroed storage, a string
\ pointer or a function address becoming a data patch where it lies. A
\ value is a byte, two bytes or a word by its type, as INIT-WRITE writes
\ them. An aggregate met without braces takes its elements from the
\ enclosing list (C's brace elision).
: INIT-NODE ( kind a b c -- node ) {: k a b c | n -- n :}
   4 CELLS ALLOT: TO n  k n !  a n CELL+ !  b n 2 CELLS + !  c n 3 CELLS + !  n ;
\ a name standing alone that no constant answers: a function, presumably
: INIT-NAME? ( -- f ) {: | y nk -- f :}
   TK Id <> IF 0 EXIT THEN
   TP @ 1+ TOKS V@ t.kind @ TO nk
   nk Comma = nk Rbrace = OR nk Semi = OR 0= IF 0 EXIT THEN
   TV TL ST-FIND TO y
   y 0= IF -1 EXIT THEN
   y y.class @ c_const = y y.cv @ OR 0= ;
\ c4lc-parse's p:exprleaf?: in a local's brace list, a leaf that starts
\ with &, or has a string, a type name, or a name no constant answers
\ before the next , or }, is an expression; a string to start is a string
VARIABLE LOCAL-INIT   0 LOCAL-INIT !
: EXPR-LEAF? ( -- f ) {: | i k d y tk -- f :}
   TK STRK? IF 0 EXIT THEN
   TK And = IF -1 EXIT THEN
   TP @ TO i   0 TO d
   BEGIN
      i TOKS V@ TO tk   tk t.kind @ TO k
      k Eof = IF 0 EXIT THEN
      d 0=  k Comma = k Rbrace = OR k Semi = OR  AND IF 0 EXIT THEN
      k STRK? IF -1 EXIT THEN
      k KIND-TYPE? IF -1 EXIT THEN
      k Id = IF
         tk t.val @ tk t.len @ ST-FIND TO y
         y 0= IF -1 EXIT THEN
         y y.class @ c_const = y y.cv @ OR 0= IF -1 EXIT THEN
      THEN
      k Lparen = k Brak = OR IF d 1+ TO d THEN
      k Rparen = k Rbrak = OR IF d 1- TO d THEN
      i 1+ TO i
   AGAIN ;
DEFER INIT-ITEM
: INIT-BRACES ( -- node ) {: | v -- n :}
   Lbrace WANT   16 NEW-VEC TO v
   BEGIN TK Rbrace <> WHILE
      INIT-ITEM v V,
      TK Comma = IF TNEXT THEN
   REPEAT
   Rbrace WANT
   3 v 0 0 INIT-NODE ;
\ -- addresses in a global's brace list (docs/ports-feasibility.md §8,
\ step 4), what c4lc-parse's p:foldinit folds: casts in front of a string,
\ an address or a name, `&a[k]...` and a row `a[k]` of an array of
\ arrays. The address is node kind 7, a name and a byte offset.
: CAST-AT? ( i -- f )
   DUP TOKS V@ t.kind @ Lparen =  SWAP 1+ TOKS V@ t.kind @ KIND-TYPE? AND ;
: CAST-END ( i -- i' ) {: i | d k -- i :}       \ past a cast's )
   0 TO d
   BEGIN
      i TOKS V@ t.kind @ TO k
      k Lparen = IF d 1+ TO d THEN   k Rparen = IF d 1- TO d THEN
      i 1+ TO i
      d 0=  k Eof = OR
   UNTIL i ;
\ is token I a name no constant answers?
: NONCONST-AT? ( i -- f ) {: i | t y -- f :}
   i TOKS V@ TO t
   t t.kind @ Id <> IF 0 EXIT THEN
   t t.val @ t t.len @ ST-FIND TO y
   y 0= IF -1 EXIT THEN
   y y.class @ c_const = y y.cv @ OR 0= ;
\ `[k]...` after global A U: the byte offset and what it ends on, which
\ must be a row unless the element's address was asked for (AMP)
: ADDR-INDEX ( a u amp -- node ) {: a u amp | y et off k -- n :}
   a u ST-FIND TO y
   y 0= IF ." c4fc: an initializer can name only a function or a global: " a u TYPE .AT CR ABORT THEN
   y y.class @ DUP c_glo = SWAP c_extg = OR  y y.agg @ 0<> AND 0= IF ." c4fc: initializer element is not a constant" .AT CR ABORT THEN
   y y.ct @ T-DEREF TO et   0 TO off   -1 TO k
   BEGIN TK Brak = WHILE
      k 0< 0= IF
         et T-ROW? 0= IF ." c4fc: initializer element is not a constant" .AT CR ABORT THEN
         et ROW-ELEM TO et THEN
      TNEXT CONST-EXPR TO k  Rbrak WANT
      k et T-SIZE * off + TO off
   REPEAT
   amp 0= et T-ROW? 0= AND IF ." c4fc: initializer element is not a constant" .AT CR ABORT THEN
   7 a u off INIT-NODE ;
: ADDR-LEAF ( -- node ) {: | a u amp -- n :}
   BEGIN TP @ CAST-AT? WHILE TP @ CAST-END TP ! REPEAT
   TK STRK? IF STR-LIT TO u TO a  SL-WIDE @ IF 8 ELSE 1 THEN a u 0 INIT-NODE EXIT THEN
   0 TO amp   TK And = IF TNEXT -1 TO amp THEN
   TK Id <> IF ." c4fc: & initialiser requires a function name" .AT CR ABORT THEN
   TV TO a  TL TO u  TNEXT
   TK Brak = IF a u amp ADDR-INDEX EXIT THEN
   2 a u 0 INIT-NODE ;
\ a leaf for ADDR-LEAF: casts and then a string, an &, or a name that is
\ no constant; or a name that is no constant, indexed
: ADDR-LEAF? ( -- f ) {: | i c k -- f :}
   TP @ TO i   0 TO c
   BEGIN i CAST-AT? WHILE i CAST-END TO i  -1 TO c REPEAT
   i TOKS V@ t.kind @ TO k
   c IF  k STRK? k And = OR i NONCONST-AT? OR EXIT THEN
   i NONCONST-AT? i 1+ TOKS V@ t.kind @ Brak = AND ;
: INIT-LEAF ( -- node ) {: | a u -- n :}
   TK Lbrace = IF INIT-BRACES EXIT THEN
   LOCAL-INIT @ IF EXPR-LEAF? IF 6 1 EXPR 0 0 INIT-NODE EXIT THEN THEN
   ADDR-LEAF? IF ADDR-LEAF EXIT THEN
   TK STRK? IF STR-LIT TO u TO a  SL-WIDE @ IF 8 ELSE 1 THEN a u 0 INIT-NODE EXIT THEN
   TK And = IF ADDR-LEAF EXIT THEN
   INIT-NAME? IF TV TO a  TL TO u  TNEXT  2 a u 0 INIT-NODE EXIT THEN
   0 CONST-EXPR 0 0 INIT-NODE ;
: (INIT-ITEM) ( -- node ) {: | c a u -- n :}
   TK Brak = IF
      TNEXT CONST-EXPR TO c  Rbrak WANT  Assign WANT
      4 c INIT-LEAF 0 INIT-NODE EXIT THEN
   TK Dot =  TP @ 1+ TOKS V@ t.kind @ Id = AND IF
      TNEXT  TV TO a  TL TO u  TNEXT  Assign WANT
      5 a u INIT-LEAF INIT-NODE EXIT THEN
   INIT-LEAF ;
' (INIT-ITEM) IS INIT-ITEM

\ a data word at SLOT holding global Y's address (M7b), c4lc-gen's
\ g:fnpatch: an extern's symbol, an initialised global's offset, or an
\ uninitialised one's number, for PLACE-GLOBALS to place
: GLOBAL-PAT ( slot y -- ) {: o y -- :}
   y y.class @ c_extg = IF o y y.val @ SYMPAT, EXIT THEN
   y y.ini @ IF o y y.val @ STRPAT, ELSE o y y.val @ GLOPAT, THEN ;
\ ... plus an offset (step 4): it rides in the patch, and for extern data
\ in the word itself, which c4rlink adds to the symbol's address
: GLOBAL-PAT+ ( slot y off -- ) {: o y k -- :}
   y y.class @ c_extg = IF  k IF k o ID-! THEN  o y GLOBAL-PAT EXIT THEN
   k TAB-OFF !  o y GLOBAL-PAT ;
: GLOBAL? ( y -- f )  y.class @ DUP c_glo = SWAP c_extg = OR ;
\ a name in a scalar's initializer: -> fr fk gy, where fr is a function's
\ code address (-1 none, -3 an extern's, then fk is its number) and gy a
\ global's record (0 none)
: INIT-ADDR ( a u -- fr fk gy ) {: a u | y -- fr fk gy :}
   a u ST-FIND TO y
   y 0= IF ." c4fc: an initialiser can name only a function or a global" .AT CR ABORT THEN
   y GLOBAL? IF -1 0 y EXIT THEN
   COLLECT @ IF a u ROOT, THEN          \ a global holding &fn is a root
   y y.class @ c_ext = IF -3 y y.val @ 0 EXIT THEN
   COLLECT @ y y.class @ c_fun = AND y y.val @ 0< AND IF 0 0 0 EXIT THEN   \ pass one
   y y.class @ c_fun <> y y.val @ 0< OR IF
      ." c4fc: & initialiser requires a defined function or a global" .AT CR ABORT THEN
   y y.val @ 0 0 ;

\ how many elements a brace list fills: designators move the index
: AGG-COUNT ( node -- n ) {: nd | v i mx j e -- n :}
   nd CELL+ @ TO v   0 TO i   0 TO mx
   v V# 0 ?DO
      I v V@ TO e
      e @ 4 = IF e CELL+ @ ELSE i THEN TO j
      j 1+ TO i   i mx > IF i TO mx THEN
   LOOP mx ;

VARIABLE AMODE   0 AMODE !
4096 CONSTANT SQ-MAX
CREATE SQ SQ-MAX CELLS ALLOT   VARIABLE SQN   VARIABLE SQI
: SQ, ( off -- )
   SQN @ SQ-MAX < 0= IF ." c4fc: too many strings in one initializer" .AT CR ABORT THEN
   SQ SQN @ CELLS + !  1 SQN +! ;
: SQ> ( -- off )  SQ SQI @ CELLS + @  1 SQI +! ;

\ a local's stores (M7b): AMODE 2 records each value where it goes, as
\ (offset type node value) -- an expression node, or 0 and a number --
\ for gen.f's n_lagg to store when the declaration runs
VARIABLE LREC
: LREC, ( off ty node v -- ) {: o t nd v | r -- :}
   4 CELLS ALLOT: TO r  o r !  t r CELL+ !  nd r 2 CELLS + !  v r 3 CELLS + !
   r LREC @ V, ;
: AGG-PUT ( v ty off -- ) {: v t o -- :}
   t T-BYTE? IF v o ID-C! EXIT THEN
   t T-HALF? IF v 255 AND o ID-C!  v 8 RSHIFT 255 AND o 1+ ID-C! EXIT THEN
   v o ID-! ;
: AGG-SCALAR ( ty off node -- ) {: t o nd | k y -- :}
   nd @ TO k
   AMODE @ 2 = IF
      k 0 = IF  o t 0 nd CELL+ @ LREC,  EXIT THEN
      k 1 = IF  o t  nd CELL+ @ nd 2 CELLS + @ n_str N2  0 LREC,  EXIT THEN
      k 8 = IF  o t  nd CELL+ @ nd 2 CELLS + @ n_wstr N2  0 LREC,  EXIT THEN
      k 6 = IF  o t  nd CELL+ @  0 LREC,  EXIT THEN
      ." c4fc: unsupported initializer element" .AT CR ABORT THEN
   k 7 = IF
      AMODE @ 0= IF EXIT THEN
      nd CELL+ @ nd 2 CELLS + @ ST-FIND TO y
      y 0= IF ." c4fc: an initializer can name only a function or a global: "
         nd CELL+ @ nd 2 CELLS + @ TYPE .AT CR ABORT THEN
      o y nd 3 CELLS + @ GLOBAL-PAT+  EXIT THEN
   k 0 = IF AMODE @ IF nd CELL+ @ t o AGG-PUT THEN EXIT THEN
   k 8 = IF                              \ L"...": its words (c4lc-design 14.28)
      AMODE @ 0= IF nd CELL+ @ nd 2 CELLS + @ ID-WSTR, SQ,
      ELSE o SQ> STRPAT, THEN EXIT THEN
   k 1 = IF
      AMODE @ 0= IF nd CELL+ @ nd 2 CELLS + @ ID-STR, SQ,
      ELSE o SQ> STRPAT, THEN EXIT THEN
   k 2 = IF
      AMODE @ 0= IF EXIT THEN
      nd CELL+ @ nd 2 CELLS + @ ST-FIND TO y
      y IF y GLOBAL? IF  o y GLOBAL-PAT  EXIT THEN THEN
      y IF y y.class @ c_ext = IF  o y y.val @ SYMPAT,  EXIT THEN THEN
      \ pass one of -O or -c makes its externs only at its end, and its
      \ output is thrown away: a prototype stands in for now
      COLLECT @ IF y IF y y.class @ c_fun = IF
         nd CELL+ @ nd 2 CELLS + @ ROOT,  EXIT THEN THEN THEN
      y IF y y.class @ c_fun <> y y.val @ 0< OR IF 0 TO y THEN THEN
      y 0= IF ." c4fc: an initializer can name only a function or a global: "
         nd CELL+ @ nd 2 CELLS + @ TYPE .AT CR ABORT THEN
      o y y.val @ FNPAT,
      COLLECT @ IF nd CELL+ @ nd 2 CELLS + @ ROOT, THEN   \ a table is what reaches it
      EXIT THEN
   ." c4fc: unsupported initializer element" .AT CR ABORT ;
\ `{ 5 }` for a scalar is 5
: AGG-UNWRAP ( node -- node' )
   BEGIN DUP @ 3 = WHILE
      CELL+ @  DUP V# 1 <> IF ." c4fc: too many initializers for a scalar" .AT CR ABORT THEN
      0 SWAP V@
   REPEAT ;
: AGG-STRFILL ( cnt off node -- ) {: c o nd -- :}
   nd 2 CELLS + @ c > IF ." c4fc: a string does not fit its array" .AT CR ABORT THEN
   AMODE @ 2 = IF
      nd 2 CELLS + @ 0 ?DO  o I + t_char 0 nd CELL+ @ I + C@ LREC,  LOOP EXIT THEN
   AMODE @ IF nd 2 CELLS + @ 0 ?DO nd CELL+ @ I + C@ o I + ID-C! LOOP THEN ;
\ ... and a wchar_t array's L"...": a word a byte (c4lc-gen's g:iwstrfill)
: WCHAR-T? ( t -- f )  DUP t_int = SWAP t_uint = OR ;
: AGG-WSTRFILL ( cnt off node -- ) {: c o nd -- :}
   nd 2 CELLS + @ c > IF ." c4fc: a string does not fit its array" .AT CR ABORT THEN
   AMODE @ 2 = IF
      nd 2 CELLS + @ 0 ?DO  o I CELLS + t_int 0 nd CELL+ @ I + C@ 255 AND LREC,  LOOP EXIT THEN
   AMODE @ IF nd 2 CELLS + @ 0 ?DO nd CELL+ @ I + C@ 255 AND o I CELLS + ID-! LOOP THEN ;

DEFER AGG-FILL ( ety cnt off v i -- i' )
\ an array's elements from V at I; BR is false when they come from an
\ enclosing list, which keeps what this array does not take
: AGG-ARR ( ety cnt off v i br -- i' ) {: et c o v i br | idx nd sv j -- i :}
   0 TO idx
   BEGIN i v V# < WHILE
      i v V@ TO nd   0 TO sv
      nd @ 4 = IF
         br 0= IF i EXIT THEN
         nd CELL+ @ TO idx   nd TO sv   nd 2 CELLS + @ i v V!
      THEN
      idx c < 0= IF
         sv IF sv i v V! THEN
         br IF ." c4fc: too many initializers for an array" .AT CR ABORT THEN
         i EXIT THEN
      i TO j
      et -1  o idx et T-SIZE * +  v i AGG-FILL TO i
      sv IF sv j v V! THEN
      idx 1+ TO idx
   REPEAT i ;
\ a bit-field's item of an initializer list, its unit at OFF (c4lc-gen's
\ g:ibits): an integer constant, merged into the unit's bytes
: AGG-BITS ( off m node -- ) {: o m nd | lo w b u -- :}
   nd AGG-UNWRAP TO nd
   AMODE @ 2 = IF
      \ a local's: recorded as its unit's offset, -(m+1) for a type (the
      \ mark of a bit-field, m its member) and the value, for n_lagg
      nd @ 0 = IF  o m 1+ NEGATE 0 nd CELL+ @ LREC,  EXIT THEN
      nd @ 6 = IF  o m 1+ NEGATE nd CELL+ @ 0 LREC,  EXIT THEN
      ." c4fc: an initializer of a bit-field that is not an integer: "
      m CELLS MB-NAME + @ m CELLS MB-NLEN + @ TYPE .AT CR ABORT THEN
   nd @ 0 <> IF ." c4fc: an initializer of a bit-field that is not an integer constant: "
      m CELLS MB-NAME + @ m CELLS MB-NLEN + @ TYPE .AT CR ABORT THEN
   AMODE @ 0= IF EXIT THEN
   m CELLS MB-BW + @ TO w   m CELLS MB-BO + @ TO b
   w WBITS = IF -1 ELSE 1 w LSHIFT 1- THEN b LSHIFT TO lo     \ the field's mask
   0 TO u
   m CELLS MB-BZ + @ 0 ?DO  IDATA @ o + I + C@ 255 AND  I 8 * LSHIFT  u OR TO u  LOOP
   u lo INVERT AND  nd CELL+ @ b LSHIFT lo AND  OR TO u
   m CELLS MB-BZ + @ 0 ?DO  u I 8 * RSHIFT 255 AND  o I + ID-C!  LOOP ;
\ the member after J of struct K, or -1
: NEXT-MEM ( k j -- j' ) {: k j -- j :}
   #MEMS @ j 1+ ?DO I CELLS MB-OWNER + @ k = IF I UNLOOP EXIT THEN LOOP -1 ;
\ a union lays every member at 0, and takes one initializer
: UNION? ( k -- f ) {: k | m n -- f :}
   0 TO n   k -1 NEXT-MEM TO m
   BEGIN m 0< 0= WHILE
      m CELLS MB-OFF + @ IF 0 EXIT THEN
      \ a bit-field at 0 is at its unit's bit 0 too, in a union
      m CELLS MB-BW + @ IF m CELLS MB-BO + @ IF 0 EXIT THEN THEN
      n 1+ TO n   k m NEXT-MEM TO m
   REPEAT n 1 > ;
: AGG-STRUCT ( sty off v i br -- i' ) {: st o v i br | k m nd sv uni mt j -- i :}
   st T-INDEX TO k   k -1 NEXT-MEM TO m   k UNION? TO uni
   BEGIN i v V# < WHILE
      i v V@ TO nd   0 TO sv
      nd @ 5 = IF
         br 0= IF i EXIT THEN
         k nd CELL+ @ nd 2 CELLS + @ MEM-FIND TO m
         m 0< IF ." c4fc: no such member in a designator: "
            nd CELL+ @ nd 2 CELLS + @ TYPE .AT CR ABORT THEN
         nd TO sv   nd 3 CELLS + @ i v V!
      THEN
      m 0< IF
         sv IF sv i v V! THEN
         br IF ." c4fc: too many initializers for a struct" .AT CR ABORT THEN
         i EXIT THEN
      m CELLS MB-TYPE + @ TO mt   i TO j
      m CELLS MB-BW + @ IF
         o m CELLS MB-OFF + @ +  m  i v V@  AGG-BITS  i 1+ TO i
      ELSE
      m CELLS MB-AGG + @ IF
         mt T-DEREF  m CELLS MB-ASZ + @ mt T-DEREF T-SIZE /
      ELSE mt -1 THEN
      o m CELLS MB-OFF + @ +  v i AGG-FILL TO i
      THEN
      sv IF sv j v V! THEN
      uni IF -1 ELSE k m NEXT-MEM THEN TO m
   REPEAT i ;
: AGG-LIST ( ety cnt off v i br -- i' ) {: et c o v i br -- i :}
   c 0< IF et o v i br AGG-STRUCT ELSE et c o v i br AGG-ARR THEN ;
\ one object of element type ETY (an array of CNT, or -1 for none) at
\ OFF, from the node at I in V
: (AGG-FILL) ( ety cnt off v i -- i' ) {: et c o v i | nd k -- i :}
   c 0< et T-ROW? AND IF  et ROW-ELEM et ROW-COUNT o v i AGG-FILL EXIT THEN
   i v V@ TO nd   nd @ TO k
   c 0< et T-STRUCT? 0= AND IF  et o nd AGG-UNWRAP AGG-SCALAR  i 1+ EXIT THEN
   k 3 = IF  et c o nd CELL+ @ 0 -1 AGG-LIST DROP  i 1+ EXIT THEN
   k 1 = c 0< 0= AND et T-BYTE? AND IF  c o nd AGG-STRFILL  i 1+ EXIT THEN
   k 8 = c 0< 0= AND et WCHAR-T? AND IF  c o nd AGG-WSTRFILL  i 1+ EXIT THEN
   et c o v i 0 AGG-LIST ;
' (AGG-FILL) IS AGG-FILL
\ a global's whole brace list, at OFF
: AGG-TOP ( ety cnt off node -- )  CELL+ @ 0 -1 AGG-LIST DROP ;

\ a local's brace list (M7b), c4lc-parse's p:linit. An array's list of
\ plain numbers keeps the element-by-element stores it always had (iv
\ ivn, and no tree); anything else is a tree for LOCAL-RECS
: ALL-NUMS? ( node -- f ) {: nd | v f -- f :}
   nd CELL+ @ TO v   -1 TO f
   v V# 0 ?DO I v V@ @ IF 0 TO f THEN LOOP f ;
\ how many elements of type ET a brace list fills: a flat list of numbers
\ for an array of rows fills rows (c4lc-parse's p:initsize)
: ROWS-COUNT ( et node -- n ) {: et ai | k -- n :}
   et T-ROW? ai ALL-NUMS? AND IF
      et T-SCALARS TO k   ai CELL+ @ V# k 1- + k / EXIT THEN
   ai AGG-COUNT ;
: (LOCAL-BRACES) ( ag na -- ai iv ivn na' ) {: ag na | ai lv iv ivn -- ai iv ivn na :}
   1 LOCAL-INIT !  INIT-BRACES TO ai  0 LOCAL-INIT !
   ag LB-ELEM @ T-ROW? 0= AND IF ai ALL-NUMS? IF
      ai CELL+ @ TO lv   lv V# TO ivn   ivn 1 MAX CELLS ALLOT: TO iv
      ivn 0 ?DO I lv V@ CELL+ @ iv I CELLS + ! LOOP
      na 0< IF ivn TO na THEN
      0 iv ivn na EXIT THEN THEN
   ag na 0< AND IF LB-ELEM @ ai ROWS-COUNT TO na THEN
   ai 0 0 na ;
' (LOCAL-BRACES) IS LOCAL-BRACES
\ ... and its stores, walked as c4lc-gen's g:localaggr walks it
: (LOCAL-RECS) ( ety cnt ai -- v )
   16 NEW-VEC LREC !  2 AMODE !  0 SWAP AGG-TOP  0 AMODE !  LREC @ ;
' (LOCAL-RECS) IS LOCAL-RECS

\ -- initializers set at start-up (c4lc-parse's p:dyninit?) ------------
\ A scalar global whose initializer is not a form the folder takes -- a
\ string, &NAME, a NAME, a brace list or a constant expression -- is set
\ by __c4lc_init, a static constructor written after the unit, as c4lc
\ does: `int *tend = &table[4];`, `fixed *costable = sintable+(ANGLES/4);`.
\ The global itself is `T x = 0;`, a definition and never a constant, as
\ c4lc's (dynz): a second is "redefinition", another unit's is c4rlink's
\ "multiple definition", and an `int *x;` gives way to it. DYNV holds one
\ record per global:
\ name, length, its expression's tokens (a vector), and its symbol and
\ qualifiers while the constructor is compiled.
VARIABLE DYNV
: DYN-RESET ( -- )  16 NEW-VEC DYNV ! ;
: TOKK ( i -- k )  DUP TOKS V# < IF TOKS V@ t.kind @ ELSE DROP Eof THEN ;
: DYN-END? ( k -- f )  DUP Comma = SWAP Semi = OR ;
\ past a parenthesized group at I (p:skipgroup)
: DYN-GROUP ( i -- i' ) {: i | d k -- i :}
   0 TO d
   BEGIN
      i TOKK TO k
      k Eof = IF i EXIT THEN
      k Lparen = IF d 1+ TO d THEN   k Rparen = IF d 1- TO d THEN
      i 1+ TO i
      k Rparen = d 0= AND
   UNTIL i ;
\ past `[...]`s, `.m` and `->m` (p:skippost, p:skipbrak)
: DYN-POST ( i -- i' ) {: i | d k -- i :}
   BEGIN
      i TOKK TO k
      k Dot = k Arrow = OR IF i 2 + TO i 0 ELSE
      k Brak = IF
         i 1+ TO i   1 TO d
         BEGIN
            i TOKK TO k
            k Eof = IF -1 ELSE
            k Rbrak = d 1 = AND IF i 1+ TO i -1 ELSE
            k Brak = IF d 1+ TO d THEN   k Rbrak = IF d 1- TO d THEN
            i 1+ TO i  0 THEN THEN
         UNTIL 0
      ELSE -1 THEN THEN
   UNTIL i ;
\ past sizeof's unparenthesized operand, `*p`, `name`, `a[i].m` (p:skipunary)
: DYN-UNARY ( i -- i' ) {: i | k -- i :}
   BEGIN i TOKK DUP Mul = SWAP And = OR WHILE i 1+ TO i REPEAT
   i TOKK Id = IF i 1+ DYN-POST ELSE i THEN ;
\ up to the , or ; that ends it, does the initializer hold a string, an
\ &, a type name or a name that is no constant? sizeof's operand aside
\ (p:dynscan)
: DYN-SCAN ( i -- f ) {: i | d k -- f :}
   0 TO d
   BEGIN
      i TOKK TO k
      k Eof = IF 0 EXIT THEN
      d 0= k DYN-END? AND IF 0 EXIT THEN
      k Sizeof = IF
         i 1+ TOKK Lparen = IF i 1+ DYN-GROUP ELSE i 1+ DYN-UNARY THEN TO i
      ELSE
         k STRK? k And = OR IF -1 EXIT THEN
         k KIND-TYPE? IF -1 EXIT THEN
         k Id = IF i NONCONST-AT? IF -1 EXIT THEN THEN
         k Lparen = k Brak = OR IF d 1+ TO d THEN
         k Rparen = k Rbrak = OR IF d 1- TO d THEN
         i 1+ TO i
      THEN
   AGAIN ;
\ is the initializer at token I one for __c4lc_init? Not a string, &NAME
\ alone, a brace list or a NAME alone (p:dyninit?)
: DYN-AT? ( i -- f ) {: i | k k2 -- f :}
   i TOKK TO k   i 1+ TOKK TO k2
   k STRK? IF 0 EXIT THEN
   k And = IF  k2 Id = IF i 2 + TOKK DYN-END? 0= EXIT THEN  -1 EXIT THEN
   k Lbrace = IF 0 EXIT THEN
   k Id = k2 DYN-END? AND IF 0 EXIT THEN
   i DYN-SCAN ;
\ a static local's initializer names the function's other static locals
\ by their plain names, which mean FUNCTION.NAME only inside it: the
\ token is copied under the name SALIAS gives, as c4lc-parse resolves
\ the names where it reads the expression. A member's name stays.
: DYN-TOK ( t pk -- t' ) {: t pk | a u t2 -- t :}
   ST-MANGLE @ 0=  t t.kind @ Id <> OR  pk Dot = OR  pk Arrow = OR IF t EXIT THEN
   t t.val @ t t.len @ SALIAS TO u TO a
   a t t.val @ = IF t EXIT THEN
   TOK ALLOT: TO t2   t t2 TOK MOVE   a t2 t.val !  u t2 t.len !  t2 ;
\ at the `=` of global A U: record its expression and step past it, to
\ the , or ; -- DECL then makes the global `T x = 0;` (DYN-Z; DECL has
\ no room for another local)
VARIABLE DYN-Z
: DYN-REC ( a u -- ) {: a u | r d k v pk -- :}
   TNEXT
   16 NEW-VEC TO v   0 TO d   0 TO pk
   BEGIN
      TK TO k
      k Eof =  d 0= k DYN-END? AND  OR 0=
   WHILE
      k Lparen = k Brak = OR IF d 1+ TO d THEN
      k Rparen = k Rbrak = OR IF d 1- TO d THEN
      TOK@ pk DYN-TOK v V,   k TO pk
      TNEXT
   REPEAT
   5 CELLS ALLOT: TO r   a r !  u r CELL+ !  v r 2 CELLS + !
   r DYNV @ V,   1 DYN-Z ! ;

: DECL {: | a u ct dt t n sz ag sc at y ivn off es fa fu fr fs fx fk bq q ce fn ai sa su aet acn gy pm sbr -- :}
   STORAGE TO sc
   TYPE? 0= IF ." c4fc: a declaration was expected" .AT CR ABORT THEN
   BASE-TYPE TO ct   BQ @ TO bq
   ATTRS TO at
   TK Semi = IF TNEXT EXIT THEN         \ a struct definition and nothing more
   BEGIN
      bq DQ !  ct STARS TO dt   DQ @ TO q   0 TO pm
      FNPTR? IF
         FNPTR-DECL TO fn TO u TO a   FN-TY @ TO dt   0 TO q
         a 0= IF ." c4fc: bad global declaration" .AT CR ABORT THEN
      ELSE
         TV TO a  TL TO u  Id WANT   -2 TO fn
         ST-MANGLE @ 0= IF
            TK Lparen = IF
               a u dt sc 0 MAX at q FUNCTION
               PROTO-MORE @ 0= IF EXIT THEN
               0 PROTO-MORE !  1 TO pm
            THEN
         THEN
      THEN
      pm 0= IF
      ST-MANGLE @ IF
         TK Lparen = IF ." c4fc: a static local must be a variable" .AT CR ABORT THEN
         a u MANGLE TO u TO a
      THEN
      dt TO t   0 TO ag   1 CELLS TO sz   -1 TO n   0 TO ivn   dt TO es   0 TO ce
      fn -2 = IF TK Brak = ELSE fn 0< 0= THEN IF
         fn -2 = IF
            TNEXT
            TK Rbrak = IF 0 TO n ELSE CONST-EXPR TO n THEN
            Rbrak WANT   dt MORE-DIMS DUP TO dt TO es
         ELSE fn TO n THEN
         dt 2 + TO t   1 TO ag   q 2 LSHIFT TO q
      ELSE
         dt T-STRUCT? IF dt T-SIZE TO sz  1 TO ag THEN
      THEN
      \ the initialiser, if there is one
      -1 TO fr   -1 TO fs   0 TO ai   0 TO gy   0 TO sbr   0 DYN-Z !
      \ ... unless __c4lc_init sets it: then this is `T x = 0;`
      ag 0=  TK Assign = AND IF  TP @ 1+ DYN-AT? IF a u DYN-REC THEN  THEN
      TK Assign = DYN-Z @ OR IF
         DYN-Z @ IF 0 IVAL !  1 TO ivn ELSE
         TNEXT
         \ a scalar's string in braces, `char *s = { "..." };`: the string
         ag 0=  TK Lbrace = AND  TP @ 1+ TOKS V@ t.kind @ Str = AND IF TNEXT 1 TO sbr THEN
         \ ... and a char array's, `char m[] = { "..." };` (musl's regerror.c;
         \ c4lc's p:strbrace): the string, as without the braces
         ag  TK Lbrace = AND  TP @ 1+ TOKS V@ t.kind @ Str = AND  es T-BYTE? AND IF TNEXT 1 TO sbr THEN
         ag TK Lbrace = AND IF INIT-BRACES TO ai ELSE   \ an array's or a struct's
         TK And = IF                              \ int *fp = &fn;  int *p = &x;
            TNEXT  TV TO fa  TL TO fu  Id WANT
            fa fu INIT-ADDR TO gy TO fk TO fr
            0 IVAL !  1 TO ivn
         ELSE
         TK STRK? IF
            STR-LIT TO su TO sa                   \ "a" "b" is one string
            ag IF
               su 1+ TO ivn                       \ the nul counts
               su 0 ?DO sa I + C@  SL-WIDE @ IF 255 AND THEN  IVAL I CELLS + ! LOOP
               0 IVAL ivn 1- CELLS + !
            ELSE
               \ char *s = "..." is a POINTER: the bytes go to region 2
               \ and the global's own word is a data-to-data patch.
               \ ... an L"..." its words (c4lc-design 14.28)
               sa su  SL-WIDE @ IF ID-WSTR, ELSE ID-STR, THEN  TO fs   0 IVAL !  1 TO ivn
            THEN
         ELSE INIT-NAME? IF                       \ int (*fp)(int) = twice;
            TV TO fa  TL TO fu  TNEXT
            fa fu INIT-ADDR TO gy TO fk TO fr
            0 IVAL !  1 TO ivn
         ELSE TK Lbrace = IF
            TNEXT
            BEGIN TK Rbrace <> WHILE
               CONST-EXPR IVAL ivn CELLS + !  ivn 1+ TO ivn
               TK Comma = IF TNEXT THEN
            REPEAT
            Rbrace WANT
         ELSE
            CONST-EXPR IVAL !  1 TO ivn  1 TO ce
         THEN THEN THEN THEN THEN
         sbr IF  TK Comma = IF TNEXT THEN  Rbrace WANT  THEN
         THEN                                   \ DYN-Z
         ai IF
            \ M7b: the strings the pointers take first, then the storage,
            \ then every value at its offset (c4lc-gen's g:globalaggr)
            t dt <> IF  n 1 < IF es ai ROWS-COUNT TO n THEN  es TO aet  n TO acn  n es T-SIZE * TO sz
            ELSE dt TO aet  -1 TO acn  dt T-SIZE TO sz THEN
            0 AMODE !  0 SQN !   aet acn 0 ai AGG-TOP
            sz ID-ALLOT TO off
            1 AMODE !  0 SQI !   aet acn off ai AGG-TOP
            0 TO ivn
         ELSE
            ag IF
               n 1 < IF ivn TO n THEN
               n es T-SIZE * TO sz
            THEN
            sz ID-ALLOT TO off
         THEN
         \ a scalar is a whole word, as c4lc writes it: a negative char
         \ or short is sign-extended through all of it
         off  ag IF es ELSE t_int THEN  ivn INIT-WRITE
         fr 0< 0= IF off fr FNPAT, THEN
         fr -3 = IF off fk SYMPAT, THEN             \ an extern function (-c)
         fs 0< 0= IF off fs STRPAT, THEN
         gy IF off gy GLOBAL-PAT THEN               \ a global's address
         \ `extern T x[];` or `int x;` earlier, and this initialises it
         \ (M7b): the code already emitted names the old record's number,
         \ so that number now means this storage; the record retires, and
         \ the definition's symbol lands here, where c4lc puts it. They
         \ used to be two objects, and the code before the definition
         \ read the wrong one. An initialised global is a definition the
         \ discovery pass records too, so that an extern of it above is
         \ not taken for another unit's.
         COLLECT @ IF a u DG-DEF THEN
         a u ST-FIND TO y
         \ a second initialised definition of a global is an error; a
         \ static's two stay two objects (c4lc-gen's g:datapass)
         y IF y y.class @ c_glo = y y.ini @ 0<> AND sc 8 <> AND IF
            ." c4fc: redefinition of " a u TYPE .AT CR ABORT
         THEN THEN
         y IF y y.class @ c_glo = y y.ini @ 0= AND IF
            off  y y.val @ CELLS GOFF + !   c_gone y y.class !   0 y y.nlen !
         THEN THEN
         \ an aggregate records its byte size whether or not it was
         \ initialised, because sizeof(name) is answered from it
         a u c_glo off t ag  ag IF sz ELSE 0 THEN  ST,   \ region 1: final
         STN @ 1- ST[] TO y   1 y y.ini !  sc 0 MAX y y.sc !   q y y.q !
         \ a static const scalar with a constant initialiser is a
         \ constant from here on (CPRIMARY); it keeps its storage
         sc 8 = q 1 AND 0<> AND ag 0= AND ce AND dt T-ARITH? AND IF
            1 y y.cv !  IVAL @ dt CONVVAL y y.cval !  dt T-PROMOTE y y.cty !
         THEN
      ELSE
         ag IF n 1 < IF 1 TO n THEN n es T-SIZE * TO sz THEN
         \ `extern int x;` with no initialiser declares nothing here.
         \ In object mode it becomes a reference for c4rlink to fill in;
         \ in whole-program mode it is a global like any other.
         COLLECT @ IF
            sc -1 = IF a u t ag IF sz ELSE 0 THEN EXTG, ELSE a u DG-DEF THEN
         THEN
         \ `extern int x;` allocates nothing, whether or not it turns out
         \ to be an extern: if the unit defines x further down, that
         \ definition is what allocates it, and at its own position.
         \ Until then x is a forward record, a global's number for the
         \ code in between to name, which the definition takes over --
         \ as c4lc, which allocates in a pre-pass that skips the extern.
         0 TO fx
         COLLECT @ 0= sc -1 = AND IF
            OBJECT @ TO fx
            a u ST-FIND 0= IF
               OBJECT @ IF a u EXT-FIND ELSE -1 THEN TO fk
               fk 0< 0= IF
                  a u c_extg fk t ag sz ST,
                  STN @ 1- ST[] TO y   0 y y.sc !   q y y.q !
               ELSE a u DG-DEFINED? IF
                  a u c_glo NGLO @ t ag sz ST,
                  STN @ 1- ST[] TO y   0 y y.ini !  0 y y.sc !   q y y.q !
                  1 y y.fwd !   1 NGLO +!   1 TO fx
               THEN THEN
            THEN
         THEN
         \ extern int x; int x;  is one global, not two -- a repeated
         \ declaration of a name already known is the same object. A
         \ forward record retires, and its number moves here with the
         \ name, where c4lc allocates x and lists its symbol.
         fx 0= IF
            a u ST-FIND TO y   NGLO @ TO fk
            y IF y y.class @ c_glo <> IF 0 TO y THEN THEN
            y IF y y.fwd @ IF
               y y.val @ TO fk   c_gone y y.class !   0 y y.nlen !   0 TO y
            THEN THEN
            y 0= IF
               a u c_glo fk t ag sz ST,
               STN @ 1- ST[] TO y   sc 0 MAX y y.sc !   q y y.q !
               fk NGLO @ = IF 1 NGLO +! THEN
            THEN
         THEN
      THEN
      THEN                              \ pm: a prototype, nothing more to do
      TK Comma = WHILE TNEXT
   REPEAT
   Semi WANT ;

\ Every function this unit defines, registered before a line of it is
\ read -- so a call that comes before the definition and has no
\ prototype resolves, which is what c4lc's own pre-pass buys. Only the
\ live ones: a function -O has dropped is not there to be called.
: PREREGISTER ( -- ) {: | y -- :}
   #FNS @ 0 ?DO
      OPTIMIZE @ 0= I CELLS FN-LIVE + @ 0<> OR IF
         I CELLS FN-A + @  I CELLS FN-U + @  c_fun -1
         I CELLS FN-T + @  0 0 ST,
         STN @ 1- ST[] TO y
         I CELLS FN-V + @ y y.va !   I CELLS FN-N + @ y y.nfix !
         y  I CELLS FN-RQ + @  I CELLS FN-PT + @  I CELLS FN-PQ + @  SIG!
      THEN
   LOOP ;

\ A global with no initialiser, not static, in an object: a tentative
\ definition, which c4rlink makes one object with the other units'
\ (c4rlink.c, common_plan). Its symbol says so, ATTR_COMMON (128), and a
\ word nothing uses follows it, so that the address just past it is no
\ other global's -- c4rlink moves every reference into it to the one it
\ keeps. c4lc-gen's g:tattrs and g:tballoc, word for word.
: COMMON? ( y -- f )
   >R  OBJECT @  R@ y.ini @ 0= AND  R> y.sc @ 8 <> AND ;

\ Where the three data regions actually land. Region 1 was placed as it
\ was declared; regions 2 and 3 are relative until now, so every patch
\ that names one gets shifted here.
: PLACE-GLOBALS {: | off y -- :}
   \ region 2 straight after region 1, unaligned, as c4lc's strings are
   \ (emit.f, R2-PLACE)
   IDN @ DB2 !   R2-PLACE
   \ a word between the initialised data and region 3, as c4lc leaves:
   \ the address just past the last initialised object is then never
   \ region 3's first, which c4rlink puts somewhere else (emit.f)
   DB2 @ DN @ + ALIGNUP 1 CELLS + DB3 !
   DB2 @ FIX-REGION2
   0 TO off
   STN @ 0 ?DO
      I ST[] TO y
      y y.class @ c_glo = y y.ini @ 0= AND IF
         off ALIGNUP TO off
         DB3 @ off +  y y.val @ CELLS GOFF + !
         off y y.sz @ + TO off
         y COMMON? IF off 1 CELLS + TO off THEN
      THEN
   LOOP
   GOFF FIX-GLOBALS
   off UDN !
   \ the symbols, in declaration order whichever region they landed in
   STN @ 0 ?DO
      I ST[] TO y
      y y.class @ c_glo = IF
         y y.name @ y y.nlen @ y y.ct @ 131
         y y.ini @ IF y y.val @ ELSE y y.val @ CELLS GOFF + @ THEN
         y y.agg @ IF ATTR-ARRAY ELSE 0 THEN  y y.sc @ OR
         y COMMON? IF 128 OR THEN
         SYM,
      THEN
   LOOP ;

' DECL IS DECL-D

\ __c4lc_init (p:dynfunc), after the last function and before the
\ helpers: `static int __attribute__((constructor)) __c4lc_init() {
\ x = EXPR; ... }`, parsed from tokens made here and each initializer's
\ own. c4lc stores through `*(T *)&x`, which is the same code as `x`
\ (2026-11-14, every scalar type, plain and -O) but for a const x: its
\ const is lifted while the constructor is compiled, so it is set once.
CREATE DYN-TOKS VEC ALLOT
: DYN-FUNC ( -- ) {: | v r y tp -- :}
   DYNV @ V# 0= IF EXIT THEN
   64 NEW-VEC TO v   v LEXV !
   Static 0 0 TOK,  Int 0 0 TOK,
   Attribute 0 0 TOK,  Lparen 0 0 TOK,  Lparen 0 0 TOK,  Constructor 0 0 TOK,
   Rparen 0 0 TOK,  Rparen 0 0 TOK,
   Id S" __c4lc_init" TOK,  Lparen 0 0 TOK,  Rparen 0 0 TOK,  Lbrace 0 0 TOK,
   DYNV @ V# 0 ?DO
      I DYNV @ V@ TO r
      Id r @ r CELL+ @ TOK,  Assign 0 0 TOK,
      r 2 CELLS + @ DUP V# 0 ?DO I OVER V@ v V, LOOP DROP
      Semi 0 0 TOK,
      r @ r CELL+ @ ST-FIND TO y   y r 3 CELLS + !
      y IF  y y.q @ r 4 CELLS + !  y y.q @ 1 INVERT AND y y.q !  THEN
   LOOP
   Rbrace 0 0 TOK,  Eof 0 0 TOK,
   TOKS LEXV !
   TOKS DYN-TOKS VEC MOVE   v TOKS VEC MOVE   TP @ TO tp  0 TP !
   DECL
   DYN-TOKS TOKS VEC MOVE   tp TP !
   DYNV @ V# 0 ?DO
      I DYNV @ V@ TO r   r 3 CELLS + @ TO y
      y IF r 4 CELLS + @ y y.q ! THEN
   LOOP ;

: PROGRAM
   0 PACK-NOW !  DYN-RESET
   BEGIN TK Eof <> WHILE
      TK Pack = IF TV PACK-NOW ! TNEXT ELSE DECL THEN   \ a #pragma pack line
   REPEAT
   DYN-FUNC
   EMIT-HELPERS                         \ M4: after the last function, as c4lc
   FIX-FORWARDS
   PLACE-GLOBALS
   DB2 @ EMIT-TABPATS ;
