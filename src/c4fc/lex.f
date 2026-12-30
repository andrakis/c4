\ c4fc lex.f -- the C tokenizer (c4lc L0).
\
\ Mirrors c4lc-lex.lisp, which mirrors c4cc's next() byte for byte.
\ The oracle is c4lc's own golden dump:
\ src/c4sp/tests/expected/c4lc-tokens.txt, and the two must agree token
\ for token including line numbers.
\
\ Three tables and a loop. Adding a keyword is one KEYWORD row; adding
\ an operator is one OPER row; adding a token kind is one KIND: row --
\ and KIND: derives the printed name from the Forth name, so a kind
\ cannot be spelled one way and printed another.

\ -- token kinds --------------------------------------------------------
\ c4th's dictionary is case-sensitive, so Int, If and Do do not collide
\ with INT, IF and DO. The row is the token's name, and it prints as it
\ is written.

128 CONSTANT KIND-MAX
VARIABLE #KINDS   0 #KINDS !
CREATE KNBUF 2048 ALLOT   VARIABLE KNB   0 KNB !
CREATE KNOFF KIND-MAX CELLS ALLOT
CREATE KNLEN KIND-MAX CELLS ALLOT

: KIND: ( "name" -- )
   >IN @ >R                                  \ read the name, then put it back
   BL WORD COUNT
   DUP #KINDS @ CELLS KNLEN + !
   KNB @ #KINDS @ CELLS KNOFF + !
   DUP >R  KNBUF KNB @ + SWAP MOVE  R> KNB +!
   R> >IN !
   CREATE #KINDS @ , 1 #KINDS +!
   DOES> @ ;
: KNAME ( id -- a u )
   DUP CELLS KNOFF + @ KNBUF +  SWAP CELLS KNLEN + @ ;

KIND: Eof   KIND: Num   KIND: Id    KIND: Str
KIND: Hash  KIND: HashHash
\ EndMac is not a C token: it is the marker the preprocessor pushes
\ after a macro's expansion so it knows when the expansion has been
\ rescanned and the macro may be expanded again. It never reaches the
\ output, and pp.f is the only file that mentions it.
KIND: EndMac
\ keywords
KIND: Char  KIND: Else  KIND: Enum  KIND: If    KIND: Int
KIND: Return KIND: Sizeof KIND: While KIND: Switch KIND: Case
KIND: Default KIND: Break KIND: For  KIND: Continue
KIND: Static KIND: Extern KIND: Attribute
KIND: Constructor KIND: Destructor
KIND: Struct KIND: Union KIND: Typedef KIND: Do
\ operators and punctuation
KIND: Assign KIND: Eq   KIND: Ne    KIND: Lt   KIND: Gt
KIND: Le     KIND: Ge   KIND: Shl   KIND: Shr
KIND: Add    KIND: Sub  KIND: Mul   KIND: Div  KIND: Mod
KIND: Inc    KIND: Dec  KIND: Arrow KIND: Dot
KIND: And    KIND: Or   KIND: Xor   KIND: Tilde KIND: Not
KIND: Lan    KIND: Lor  KIND: Cond  KIND: Colon
KIND: AddA   KIND: SubA KIND: MulA  KIND: DivA KIND: ModA
KIND: ShlA   KIND: ShrA KIND: AndA  KIND: OrA  KIND: XorA
KIND: Semi   KIND: Comma KIND: Lparen KIND: Rparen
KIND: Lbrace KIND: Rbrace KIND: Brak KIND: Rbrak
\ M4: the integer type words and qualifiers, and the two literal kinds a
\ U suffix makes (unsigned int, unsigned long). Appended, so every kind
\ that was already here keeps its number.
KIND: Const  KIND: Volatile KIND: Signed KIND: Unsigned
KIND: Short  KIND: Long
KIND: NumU   KIND: NumUL
\ M7b: void, which is char in c4, has a kind of its own only so that a
\ parameter list can tell `(void)` from `(char)`. The parser takes Void
\ wherever it takes Char. Appended, like the M4 kinds.
KIND: Void
\ M9: what a #pragma pack line leaves for the parser, its t.val the
\ packing in force (pp.f's D-PRAGMA). Appended, like the others.
KIND: Pack
\ a preprocessing number that is no number (3des_tab), t.val/t.len its
\ spelling: ## and # take it whole, and pp.f refuses one left over.
KIND: PpNum
\ 10L and 10LL on a 64-bit host: a long, not an int (c4lc-design 14.23)
KIND: NumL
\ L"...", a wide string (c4lc-design 14.28): its bytes, as a Str's, each a
\ wchar_t to the parser (n_wstr). Appended, like the others.
KIND: WStr

\ -- the keyword table --------------------------------------------------
\   KEYWORD <text> <kind>       one row per C keyword

256 CONSTANT KW-MAX
VARIABLE #KW   0 #KW !
CREATE KWBUF 1024 ALLOT   VARIABLE KWB   0 KWB !
CREATE KWOFF KW-MAX CELLS ALLOT
CREATE KWLEN KW-MAX CELLS ALLOT
CREATE KWKIND KW-MAX CELLS ALLOT

: KEYWORD ( "text" "kind" -- )
   BL WORD COUNT
   DUP #KW @ CELLS KWLEN + !
   KWB @ #KW @ CELLS KWOFF + !
   DUP >R KWBUF KWB @ + SWAP MOVE R> KWB +!
   BL WORD FIND 0= IF ." lex: KEYWORD: unknown kind" CR ABORT THEN
   EXECUTE #KW @ CELLS KWKIND + !
   1 #KW +! ;

KEYWORD char    Char        KEYWORD else    Else
KEYWORD enum    Enum        KEYWORD if      If
KEYWORD int     Int         KEYWORD return  Return
KEYWORD sizeof  Sizeof      KEYWORD while   While
KEYWORD switch  Switch      KEYWORD case    Case
KEYWORD default Default     KEYWORD break   Break
KEYWORD for     For         KEYWORD continue Continue
KEYWORD static  Static      KEYWORD extern  Extern
KEYWORD __attribute__ Attribute
KEYWORD constructor Constructor
KEYWORD destructor  Destructor
KEYWORD struct  Struct      KEYWORD union   Union
KEYWORD typedef Typedef     KEYWORD do      Do
\ void IS char in c4, as in c4's own symbol seeding.
KEYWORD void    Void
KEYWORD const   Const       KEYWORD volatile Volatile
KEYWORD signed  Signed      KEYWORD unsigned Unsigned
KEYWORD short   Short       KEYWORD long    Long

: KW-FIND ( a u -- kind | -1 ) {: a u -- k :}
   #KW @ 0 ?DO
      u I CELLS KWLEN + @ = IF
         a  I CELLS KWOFF + @ KWBUF +  u  BYTES= IF
            I CELLS KWKIND + @ UNLOOP EXIT
         THEN
      THEN
   LOOP -1 ;

\ -- the operator table -------------------------------------------------
\   OPER <text> <kind>          one row per operator
\
\ Matched LONGEST first, computed rather than declared, so the rows can
\ be written in any order. Declaring them longest-first and scanning for
\ the first hit would work too, and would silently mislex >>= the day
\ somebody tidied the list.

128 CONSTANT OP-MAX
VARIABLE #OP   0 #OP !
CREATE OPBUF 512 ALLOT   VARIABLE OPB   0 OPB !
CREATE OPOFF OP-MAX CELLS ALLOT
CREATE OPLEN OP-MAX CELLS ALLOT
CREATE OPKIND OP-MAX CELLS ALLOT

: OPER ( "text" "kind" -- )
   BL WORD COUNT
   DUP #OP @ CELLS OPLEN + !
   OPB @ #OP @ CELLS OPOFF + !
   DUP >R OPBUF OPB @ + SWAP MOVE R> OPB +!
   BL WORD FIND 0= IF ." lex: OPER: unknown kind" CR ABORT THEN
   EXECUTE #OP @ CELLS OPKIND + !
   1 #OP +! ;

OPER <<= ShlA   OPER >>= ShrA
OPER ==  Eq     OPER !=  Ne     OPER <=  Le     OPER >=  Ge
OPER <<  Shl    OPER >>  Shr    OPER ++  Inc    OPER --  Dec
OPER ->  Arrow  OPER &&  Lan    OPER ||  Lor
OPER +=  AddA   OPER -=  SubA   OPER *=  MulA   OPER %=  ModA
OPER &=  AndA   OPER |=  OrA    OPER ^=  XorA
OPER =   Assign OPER +   Add    OPER -   Sub    OPER *   Mul
OPER %   Mod    OPER <   Lt     OPER >   Gt     OPER &   And
OPER |   Or     OPER ^   Xor    OPER ~   Tilde  OPER !   Not
OPER ?   Cond   OPER :   Colon  OPER ;   Semi   OPER ,   Comma
OPER (   Lparen OPER )   Rparen OPER {   Lbrace OPER }   Rbrace
OPER [   Brak   OPER ]   Rbrak  OPER .   Dot

\ -- the source ---------------------------------------------------------

VARIABLE SRC   VARIABLE SLEN   VARIABLE POS   VARIABLE LINE
\ backslash-newlines in the current logical line: a splice keeps LINE,
\ so a multi-line #define stays one line for the preprocessor, and the
\ newline that ends the logical line counts them (c4lc-lex.lisp's too)
VARIABLE SPLICES
VARIABLE CONFORMING   0 CONFORMING !

\ Preprocessor mode. In it '#' and '##' become tokens instead of a
\ line to skip, <header> after `include` is one Str token, and an
\ identifier records whether '(' touches it. Everything else -- every
\ escape quirk, every operator -- is the same lexer, which is the
\ point: pp.f works on TOKENS, so there is only ever one tokenizer.
VARIABLE PPMODE    0 PPMODE !
VARIABLE WANT-HDR  0 WANT-HDR !
: BYTES2= ( a1 u1 a2 u2 -- f )
   ROT OVER <> IF DROP 2DROP 0 EXIT THEN  BYTES= ;

: PEEK ( i -- c )  DUP SLEN @ < IF SRC @ + C@ ELSE DROP 0 THEN ;
: CH   ( -- c )    POS @ PEEK ;
: AT-END? ( -- f ) POS @ SLEN @ >= ;

: ID1? ( c -- f ) {: c -- f :}
   c 96 > c 123 < AND   c 64 > c 91 < AND OR   c 95 = OR ;
: ID?  ( c -- f ) DUP ID1? SWAP DUP 47 > SWAP 58 < AND OR ;
: DIG? ( c -- f ) DUP 47 > SWAP 58 < AND ;
: OCT? ( c -- f ) DUP 47 > SWAP 56 < AND ;
: HEXV ( c -- v ) {: c -- v :}
   c DIG? IF c 48 - EXIT THEN
   c 96 > c 103 < AND IF c 87 - EXIT THEN
   c 64 > c 71 < AND IF c 55 - EXIT THEN
   -1 ;

\ -- tokens -------------------------------------------------------------

\ t.adj is set on an identifier that '(' TOUCHES, which is the one bit
\ that separates a function-like #define from an object-like one whose
\ body happens to start with a paren. t.file is the serial of the
\ buffer the token was lexed from: a directive runs to the end of its
\ LINE, and after an #include two different files' line numbers sit
\ next to each other on the stream.
\
\ Two things a token's value loses ride along for # and ## (pp.f's
\ PP-SPELL), as in c4lc-lex.lisp's lex:emit: ADJ-WHITE in t.adj when
\ white space (a comment, a newline) came before the token, and in
\ t.sa/t.su a literal's spelling as the source wrote it -- quotes,
\ base and suffix. #e of `stricmp(kind, "*.MAP")` keeps its quotes and
\ spacing that way, and `c##ULL` of 0x10 pastes 0x10ULL, not 16ULL.
1 CONSTANT ADJ-PAREN                      \ t.adj: '(' touches / <header>
2 CONSTANT ADJ-WHITE                      \ t.adj: white space before
BEGIN-STRUCTURE TOK
   FIELD: t.kind   FIELD: t.val   FIELD: t.len   FIELD: t.line
   FIELD: t.adj    FIELD: t.file  FIELD: t.sa    FIELD: t.su
END-STRUCTURE

CREATE TOKS VEC ALLOT
VARIABLE LEXV   TOKS LEXV !               \ where TOK, appends
VARIABLE LEXF   0 LEXF !                  \ serial of the buffer in hand
VARIABLE T-ADJ  0 T-ADJ !                 \ consumed by the next TOK,
VARIABLE T-WS   0 T-WS !                  \ so are these three
VARIABLE T-SA   0 T-SA !
VARIABLE T-SU   0 T-SU !
: TOK, ( kind val len -- ) {: k v n | t -- :}
   TOK ALLOT: TO t
   k t t.kind !  v t t.val !  n t t.len !  LINE @ t t.line !
   T-ADJ @ T-WS @ IF ADJ-WHITE OR THEN t t.adj !  0 T-ADJ !  0 T-WS !
   LEXF @ t t.file !
   T-SA @ t t.sa !  T-SU @ t t.su !  0 T-SU !
   t LEXV @ V, ;
\ the next token's spelling: the source from S up to POS
: SPELLED ( s -- )  DUP SRC @ + T-SA !  POS @ SWAP - T-SU ! ;

\ -- scanners -----------------------------------------------------------

: SKIP-LINE  BEGIN AT-END? 0= CH 10 <> AND WHILE 1 POS +! REPEAT ;
\ In PPMODE a backslash-newline inside a comment is a splice, as anywhere
\ else, so a comment over one in a #define keeps the directive one logical
\ line (glib's gmacros.h); c4lc's lex:skipblock the same
: CMT-SPLICE? ( -- n )                   \ its bytes, or 0
   PPMODE @ 0= CH 92 <> OR IF 0 EXIT THEN
   POS @ 1+ PEEK 10 = IF 2 EXIT THEN
   POS @ 1+ PEEK 13 = POS @ 2 + PEEK 10 = AND IF 3 EXIT THEN
   0 ;
: SKIP-BLOCK
   2 POS +!
   BEGIN AT-END? 0= WHILE
      CMT-SPLICE? ?DUP IF POS +! 1 SPLICES +! ELSE
      CH 10 = IF 1 LINE +! THEN
      CH 42 = POS @ 1+ PEEK 47 = AND IF 2 POS +! EXIT THEN
      1 POS +!
      THEN
   REPEAT ;

: SCAN-DEC ( v -- v )  BEGIN CH DIG? WHILE 10 * CH 48 - + 1 POS +! REPEAT ;
: SCAN-OCT ( v -- v )  BEGIN CH OCT? WHILE  8 * CH 48 - + 1 POS +! REPEAT ;
: SCAN-HEX ( -- v )
   0 BEGIN CH HEXV DUP 0< 0= WHILE SWAP 16 * + 1 POS +! REPEAT DROP ;

\ nonzero -> decimal, 0x/0X -> hex, else octal (0 alone falls out as 0)
: SCAN-NUMBER ( -- v )
   CH 48 <> IF 0 SCAN-DEC EXIT THEN
   1 POS +!
   CH 120 = CH 88 = OR IF 1 POS +! SCAN-HEX EXIT THEN
   0 SCAN-OCT ;

\ C's escapes, with or without -conforming (c4lc-design 14.20), as
\ c4lc-lex.lisp's lex:escape2 and c4cc's.
: ESC-OCT ( -- v )                      \ C stops an octal escape at three
   0 0 BEGIN DUP 3 < CH OCT? AND WHILE SWAP 8 * CH 48 - + SWAP 1+ 1 POS +! REPEAT DROP ;
: ESCAPE ( -- b )                       \ POS is just past the backslash
   CH 120 = CH 88 = OR IF 1 POS +! SCAN-HEX EXIT THEN
   CH OCT? IF ESC-OCT EXIT THEN
   CH 110 = IF 1 POS +! 10 EXIT THEN
   CH 116 = IF 1 POS +!  9 EXIT THEN
   CH 114 = IF 1 POS +! 13 EXIT THEN
   CH  97 = IF 1 POS +!  7 EXIT THEN
   CH  98 = IF 1 POS +!  8 EXIT THEN
   CH 102 = IF 1 POS +! 12 EXIT THEN
   CH 118 = IF 1 POS +! 11 EXIT THEN
   CH 1 POS +! ;

\ index of the closing quote, backslash consuming the next byte
: STR-END ( q -- e ) {: q -- e :}
   POS @
   BEGIN DUP SLEN @ < WHILE
      DUP PEEK DUP q = IF DROP EXIT THEN
      92 = IF 2 + ELSE 1+ THEN
   REPEAT ;

: DECODE ( end dst -- n ) {: end dst -- n :}
   0
   BEGIN POS @ end < WHILE
      CH 92 = IF
         1 POS +!
         \ -conforming: a backslash-newline in a string is nothing at all
         CONFORMING @ 0<> CH 10 = AND IF 1 POS +! ELSE ESCAPE OVER dst + C!  1+ THEN
      ELSE
         CH 1 POS +! OVER dst + C!  1+
      THEN
   REPEAT ;

\ -- the token makers ---------------------------------------------------

\ Is what comes before POSITION, on its line, a '#'? Then the word after
\ it is a directive's name (c4lc's lex:afterhash?)
: AFTER-HASH? {: p -- f :}
   BEGIN p 0< IF 0 ELSE SRC @ p + C@ DUP 32 = SWAP 9 = OR THEN WHILE p 1- TO p REPEAT
   p 0< IF 0 ELSE SRC @ p + C@ 35 = THEN ;

: T-IDENT {: | s a u -- :}
   POS @ TO s
   BEGIN CH ID? WHILE 1 POS +! REPEAT
   SRC @ s + TO a   POS @ s - TO u
   \ In PPMODE every word is an Id: keywords do not exist yet. C
   \ recognises them in a phase AFTER macro expansion, which is exactly
   \ why `#define int long` is legal and why `#ifndef int` asks about a
   \ macro rather than about a type. pp.f classifies them at the end.
   PPMODE @ IF
      a u S" include" BYTES2= a u S" include_next" BYTES2= OR
      IF s 1- AFTER-HASH? WANT-HDR ! THEN            \ arm the <...> scan
      CH 40 = IF 1 T-ADJ ! THEN                      \ '(' TOUCHES the name
      Id a u TOK, EXIT
   THEN
   a u KW-FIND DUP 0< 0= IF 0 0 TOK, EXIT THEN
   DROP  Id a u TOK, ;

\ u/U makes a literal unsigned and l/L (any number of them) widens it;
\ the unsigned part makes NumU, or NumUL with an l; an l alone makes NumL
\ where a long is wider than C's int (c4lc's lex:numk).
: SCAN-SUFFIX ( -- kind ) {: | u l -- k :}
   0 TO u  0 TO l
   BEGIN
      CH 117 = CH 85 = OR IF 1 TO u 1 POS +! 1 ELSE
      CH 108 = CH 76 = OR IF l 1+ TO l 1 POS +! 1 ELSE 0 THEN THEN
   WHILE REPEAT
   u 0= IF l 0<> 1 CELLS 8 = AND IF NumL ELSE Num THEN EXIT THEN
   l 0= IF NumU ELSE NumUL THEN ;
\ Preprocessing numbers (C 6.4.8, c4lc-design 14.22): in PPMODE a digit
\ takes every letter, digit, _ and . after it, and a sign after e E p P,
\ into one token. Only a spelling that goes on past the number becomes a
\ PpNum (so 0xe+1 stays 0xe + 1); c4lc-lex.lisp's lex:ppnum is the same,
\ but that it reads a float, which c4fc has none of: 1.5 is a PpNum here.
: PPNC? ( c -- f )  DUP ID? SWAP 46 = OR ;
: PPEXP? ( c -- f ) {: c -- f :}  c 101 = c 69 = OR c 112 = OR c 80 = OR ;
: T-PPNUM {: s -- :}                      \ S: where it starts; POS in it
   BEGIN CH PPNC?  CH 43 = CH 45 = OR  POS @ 1- PEEK PPEXP? AND  OR
   WHILE 1 POS +! REPEAT
   s SPELLED  PpNum SRC @ s + POS @ s - TOK, ;
\ A hex or octal literal past INT_MAX has C's type (c4lc-lex.lisp's
\ lex:chex, c4lc-design 14.44): without a u, unsigned long past 2^63,
\ and unsigned int from 2^31 to 2^32-1 when it has no l either. A decimal
\ one, and any with a u, are as SCAN-SUFFIX says.
: HEXK ( v k s -- v k' ) {: v k s -- v k' :}
   SRC @ s + C@ 48 <> IF v k EXIT THEN
   k Num = k NumL = OR 0= IF v k EXIT THEN
   v 0< IF v NumUL EXIT THEN
   k Num = v 2147483647 > AND v 4294967295 > 0= AND IF v NumU EXIT THEN
   v k ;
: T-NUM {: | s -- :}
   POS @ TO s  SCAN-NUMBER SCAN-SUFFIX  s HEXK
   PPMODE @ 0<> CH PPNC? AND IF 2DROP s T-PPNUM EXIT THEN
   s SPELLED  SWAP 0 TOK, ;
\ every kind that carries a number in t.val
: NUMK? ( k -- f )  DUP Num = OVER NumU = OR OVER NumL = OR SWAP NumUL = OR ;

: T-STR {: | s end dst n -- :}
   POS @ TO s  1 POS +!
   34 STR-END TO end
   end POS @ - 1+ ALLOT: TO dst
   end dst DECODE TO n
   end 1+ POS !  s SPELLED
   Str dst n TOK, ;

: T-CHAR-FROM {: s | end dst n -- :}      \ S: where its spelling starts
   1 POS +!
   39 STR-END TO end
   end POS @ - 1+ ALLOT: TO dst
   end dst DECODE TO n
   end 1+ POS !  s SPELLED
   \ the last byte, 0 to 255 as c4lc's string:byte gives it ('\xff' is
   \ 255): c4th's C@ sign-extends. -conforming, for 'ab' and longer,
   \ gcc's: each byte shifted in from the right, the last four kept, as
   \ c4lc's lex:charval ('\x1aMED' is 0x1a4d4544)
   CONFORMING @ 0= n 2 < OR IF
      Num  n 0> IF dst n 1- + C@ 255 AND ELSE 0 THEN  0 TOK, EXIT
   THEN
   Num  0  n  n 4 - 0 MAX  ?DO  256 *  dst I + C@ 255 AND +  LOOP  0 TOK, ;
: T-CHAR  POS @ T-CHAR-FROM ;
\ L'x', a wide character constant: the character's value, as 'x' (libc's
\ wchar_t is the C locale's byte: wchar.c), spelled with its L, as c4lc
: T-WCHAR  POS @  1 POS +!  T-CHAR-FROM ;
\ L"...", a wide string: WStr, its bytes as T-STR decodes them, spelled
\ with its L, as c4lc-lex.lisp's
: T-WSTR {: | s end dst n -- :}
   POS @ TO s  2 POS +!
   34 STR-END TO end
   end POS @ - 1+ ALLOT: TO dst
   end dst DECODE TO n
   end 1+ POS !  s SPELLED
   WStr dst n TOK, ;

: T-SLASH {: | d -- :}
   POS @ 1+ PEEK TO d
   d 47 = IF SKIP-LINE  1 T-WS ! EXIT THEN
   d 42 = IF SKIP-BLOCK 1 T-WS ! EXIT THEN
   d 61 = IF DivA 0 0 TOK, 2 POS +! EXIT THEN
   Div 0 0 TOK, 1 POS +! ;

: OP-MATCH ( -- kind len ) {: | best blen n -- :}
   -1 TO best   0 TO blen
   #OP @ 0 ?DO
      I CELLS OPLEN + @ TO n
      n blen >  POS @ n + SLEN @ <=  AND IF
         SRC @ POS @ +  I CELLS OPOFF + @ OPBUF +  n  BYTES= IF
            I CELLS OPKIND + @ TO best   n TO blen
         THEN
      THEN
   LOOP
   best blen ;

\ -- the loop -----------------------------------------------------------

\ #include <name>: one Str token, not a stream of operators
: T-HEADER {: | s n dst -- :}
   1 POS +!  POS @ TO s
   BEGIN AT-END? 0= CH 62 <> AND CH 10 <> AND WHILE 1 POS +! REPEAT
   POS @ s - TO n
   n 1+ ALLOT: TO dst   SRC @ s + dst n MOVE
   1 POS +!  0 WANT-HDR !
   1 T-ADJ !                              \ t.adj on a Str marks <angle>
   Str dst n TOK, ;

: T-HASH
   PPMODE @ 0= IF SKIP-LINE EXIT THEN
   POS @ 1+ PEEK 35 = IF HashHash 0 0 TOK, 2 POS +! EXIT THEN
   Hash 0 0 TOK, 1 POS +! ;

: LEX-STEP {: | c -- :}
   CH TO c
   c 92 = POS @ 1+ PEEK 10 = AND IF 2 POS +! 1 SPLICES +! EXIT THEN   \ splice
   c 92 = POS @ 1+ PEEK 13 = AND POS @ 2 + PEEK 10 = AND
   IF 3 POS +! 1 SPLICES +! EXIT THEN     \ and before a CR LF, as c4lc
   c 10 = IF 1 POS +! SPLICES @ 1+ LINE +! 0 SPLICES ! 0 WANT-HDR ! 1 T-WS ! EXIT THEN
   c 33 < IF 1 POS +! 1 T-WS ! EXIT THEN
   c 35 = IF T-HASH EXIT THEN
   WANT-HDR @ c 60 = AND IF T-HEADER EXIT THEN
   c 76 = POS @ 1+ PEEK 39 = AND IF T-WCHAR EXIT THEN
   c 76 = POS @ 1+ PEEK 34 = AND IF T-WSTR EXIT THEN
   c ID1? IF T-IDENT EXIT THEN
   c DIG? IF T-NUM   EXIT THEN
   c 46 = PPMODE @ 0<> AND POS @ 1+ PEEK DIG? AND IF POS @ T-PPNUM EXIT THEN
   c 47  = IF T-SLASH EXIT THEN
   c 34  = IF T-STR  EXIT THEN
   c 39  = IF T-CHAR EXIT THEN
   OP-MATCH OVER 0< IF 2DROP 1 POS +! EXIT THEN
   POS +!  0 0 TOK, ;

CREATE PATHB 1024 ALLOT
: ZPATH ( a u -- z )  DUP >R PATHB SWAP MOVE 0 PATHB R@ + C! R> DROP PATHB ;

\ A file is read into a scratch buffer and then copied into the arena
\ at its real size, because Id and Str tokens point INTO the source and
\ so it has to outlive the scan -- and because #include means several
\ sources are live at once.
\ Grown as the file is read rather than sized for the largest source
\ anyone might ever hand it. It is kept between files, so the cost is
\ the biggest single source, not the sum.
VARIABLE RDMAX   0 RDMAX !
VARIABLE RDBUF   0 RDBUF !
: RD-GROW ( -- ) {: | n new -- :}
   RDMAX @ 2* 65536 MAX TO n
   n ALLOCATE TO new
   new 0= IF ." lex: out of memory reading the source" CR ABORT THEN
   RDBUF @ IF RDBUF @ new RDMAX @ MOVE THEN
   new RDBUF !   n RDMAX ! ;
VARIABLE #FILES  0 #FILES !
: READ-FILE ( a u -- addr len ) {: a u | fd n dst -- addr len :}
   a u ZPATH OPENF TO fd
   fd 0< IF ." lex: cannot open the source" CR ABORT THEN
   0 TO n
   BEGIN
      n 65536 + RDMAX @ > IF RD-GROW THEN
      fd RDBUF @ n + 65536 READF DUP 0>
   WHILE n + TO n REPEAT DROP
   fd CLOSEF
   n 1+ ALLOT: TO dst   RDBUF @ dst n MOVE
   dst n ;

: LEX-BUF ( addr len v -- ) {: addr len v -- :}
   addr SRC !  len SLEN !  0 POS !  1 LINE !  0 SPLICES !  0 WANT-HDR !  0 T-ADJ !
   0 T-WS !  0 T-SU !
   v LEXV !  1 #FILES +!  #FILES @ LEXF !
   BEGIN AT-END? 0= WHILE LEX-STEP REPEAT
   Eof 0 0 TOK, ;

: NEW-VEC ( n -- v ) {: n | v -- v :}  VEC ALLOT: TO v  v n VEC-INIT  v ;

: LEX-FILE ( a u -- )                     \ the whole file into TOKS
   READ-FILE TOKS DUP 262144 VEC-INIT LEX-BUF ;
: LEX-FILE>V ( a u -- v )                 \ ... into a vector of its own
   READ-FILE 4096 NEW-VEC DUP >R LEX-BUF R> ;
\ The directory a quoted #include is resolved relative to: everything up
\ to the last '/' of the path, empty when there is none.
: DIRNAME ( a u -- a u' ) {: a u | r -- a r :}   \ includes the trailing '/'
   0 TO r
   u 0 ?DO a I + C@ 47 = IF I 1+ TO r THEN LOOP
   a r ;
: LEX-STR>V ( a u -- v ) {: a u | dst -- v :}
   u 1+ ALLOT: TO dst  a dst u MOVE
   dst u 64 NEW-VEC DUP >R LEX-BUF R> ;

\ -- the dump, in c4lc's format -----------------------------------------
\ Rendered into a buffer and then printed AS A C STRING, stopping at the
\ first nul. That is not decoration: c4sp prints a token line that way,
\ so `"tab\there\rcr\0nul..."` loses everything from the \0 onward --
\ the rest of the string, the line number and the closing paren. c4lc's
\ TOKEN is intact; only its dump is lossy. Reproducing it keeps the
\ oracle exact, which is worth more here than a prettier dump: a change
\ in what the lexer does stays a diff instead of hiding among a known
\ one. The faithful bytes are still checked -- by every phase after this
\ one, which reads the token and not the transcript.

CREATE OBUF 4096 ALLOT   VARIABLE OBN
: OB-RESET  0 OBN ! ;
: OB-C  ( c -- )   OBN @ 4096 < IF OBUF OBN @ + C! 1 OBN +! ELSE DROP THEN ;
: OB-T  ( a u -- ) 0 ?DO DUP C@ OB-C 1+ LOOP DROP ;
CREATE NBUF 24 ALLOT   VARIABLE NBP
: OB-N ( n -- )
   DUP 0< IF 45 OB-C NEGATE THEN
   NBUF 24 + NBP !
   BEGIN -1 NBP +!  DUP 10 MOD 48 + NBP @ C!  10 /  DUP 0= UNTIL DROP
   NBP @  NBUF 24 + OVER -  OB-T ;
: OB-FLUSH ( -- )                       \ print it as a C string, then CR
   0                                    \ bytes before the first nul
   BEGIN DUP OBN @ < IF DUP OBUF + C@ 0<> ELSE 0 THEN WHILE 1+ REPEAT
   OBUF SWAP TYPE CR ;

: .TOK ( t -- ) {: t -- :}
   OB-RESET
   [CHAR] ( OB-C
   t t.kind @ KNAME OB-T  32 OB-C
   t t.kind @ NUMK? IF t t.val @ OB-N ELSE
   t t.kind @ Id  = IF t t.val @ t t.len @ OB-T ELSE
   t t.kind @ DUP Str = SWAP WStr = OR IF t t.val @ t t.len @ OB-T ELSE
   48 OB-C THEN THEN THEN
   32 OB-C  t t.line @ OB-N
   [CHAR] ) OB-C
   OB-FLUSH ;
: DUMP-TOKENS  TOKS V# 0 ?DO I TOKS V@ .TOK LOOP ;
: COUNT-TOKENS ( -- ) OB-RESET S" tokens " OB-T TOKS V# OB-N OB-FLUSH ;
