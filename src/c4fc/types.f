\ c4fc types.f -- the type algebra.
\
\ A type is ONE INTEGER, and the encoding is c4lc's rather than one of my
\ own, because the .c4r symbol record carries it and byte-identity means
\ carrying the same number:
\
\    char 0    int 1    and every * adds 2
\    char *    is 2     int *      is 3     int ** is 5
\    struct k  is 1024 + 64k, so struct A is 1024 and struct A * is 1026
\
\ Sixty-four apart is what leaves room for thirty-one levels of
\ indirection before two structs could collide, and it is what c4lc
\ does -- read off three structs in one file rather than guessed.
\
\ Everything a compiler asks of a type is here: how big is it, what does
\ a pointer to it step by, and what is it a pointer TO.
\
\ M4 put a band of scalars between the two, also sixty-four apart and
\ also two per star, so the struct rule covers them unchanged:
\
\    uchar 512   schar 576   short 640   ushort 704   uint 768   ulong 832
\
\ long is int on a 32-bit host and t_long on a 64-bit one; unsigned long is
\ ulong; uint is 32 bits at either word
\ size (gen.f keeps it in [0, 2^32) on a 64-bit host).
\
\ Qualifiers are NOT here. They are a mask beside the type -- two bits a
\ pointer level, bit 2k const and 2k+1 volatile, level 0 the object
\ itself -- in the symbol (y.q), the cast (>cq) and the member (MB-QUAL).

1024 CONSTANT T-STRUCT0
  64 CONSTANT T-STRIDE
 512 CONSTANT T-BAND0
 512 CONSTANT t_uchar   576 CONSTANT t_schar   640 CONSTANT t_short
 704 CONSTANT t_ushort  768 CONSTANT t_uint    832 CONSTANT t_ulong
\ long and long long on a 64-bit host (c4lc's g:LL there, c4lc-design
\ 14.23): an int's code, but a type of its own, since C makes a long and an
\ unsigned int a long where it makes an int and one unsigned. On a 32-bit
\ host long is t_int and this is never made.
 896 CONSTANT t_long
: (WLONG) ( -- t )  1 CELLS 8 = IF t_long ELSE t_int THEN ;
(WLONG) CONSTANT t_wlong
\ what sizeof is (c4lc's g:SIZE, c4lc-design 14.25): on a 64-bit host a
\ signed word that is an unsigned long when it meets an unsigned int, on a
\ 32-bit one an int
: (SIZE) ( -- t )  1 CELLS 8 = IF 960 ELSE t_int THEN ;
(SIZE) CONSTANT t_size
\ a pointer to a function that returns anything but an int, a char or void
\ (c4lc-parse's p:FN0): a word, but a type of its own, whose return type
\ is in FN-RETS. Two of the same return type are the same type. One that
\ returns a struct is an int here.
1025216 CONSTANT T-FN0
256 CONSTANT FN-MAX
CREATE FN-RETS FN-MAX CELLS ALLOT
VARIABLE #FNS   0 #FNS !
\ -funsigned-char (c4lc's p:uchar and gen:uchar): plain char is t_uchar,
\ and a string literal an unsigned char *. -fshort-enums (p:shortenums):
\ an enum is the smallest type that holds its constants, and its tag
\ keeps that type (parse.f's ENUM-SPEC). Watcom's char and enums.
VARIABLE UCHAR        0 UCHAR !
VARIABLE SHORTENUMS   0 SHORTENUMS !

256 CONSTANT SMAX-STRUCT
CREATE ST-NAME  SMAX-STRUCT CELLS ALLOT
CREATE ST-NLEN  SMAX-STRUCT CELLS ALLOT
CREATE ST-SIZE  SMAX-STRUCT CELLS ALLOT
\ M9. A row -- what T a[N][M] is an array of -- is a struct-band type with
\ no members: COUNT elements of ELEM, c4lc-parse's p:rowtype. Its count
\ is never 0, which is what tells it from a struct.
\ M9: a struct's alignment, its most aligned member's (a row's, its element's)
CREATE ST-ALIGN SMAX-STRUCT CELLS ALLOT
CREATE ST-ROWE  SMAX-STRUCT CELLS ALLOT
CREATE ST-ROWN  SMAX-STRUCT CELLS ALLOT
VARIABLE #STRUCTS   0 #STRUCTS !

512 CONSTANT MMAX-MEM
CREATE MB-OWNER MMAX-MEM CELLS ALLOT     \ which struct
CREATE MB-NAME  MMAX-MEM CELLS ALLOT
CREATE MB-NLEN  MMAX-MEM CELLS ALLOT
CREATE MB-TYPE  MMAX-MEM CELLS ALLOT
CREATE MB-OFF   MMAX-MEM CELLS ALLOT
CREATE MB-AGG   MMAX-MEM CELLS ALLOT     \ an array member is its own address
CREATE MB-QUAL  MMAX-MEM CELLS ALLOT     \ its qualifier mask
CREATE MB-ASZ   MMAX-MEM CELLS ALLOT     \ an array member's bytes, for sizeof (M7b)
\ a bit-field (c4lc-parse's p:bfrec): its width (0 for any other member),
\ its bits' offset in its unit, the unit's bytes, and whether it is signed.
\ MB-OFF is the unit's offset and MB-TYPE the type of its value.
CREATE MB-BW    MMAX-MEM CELLS ALLOT
CREATE MB-BO    MMAX-MEM CELLS ALLOT
CREATE MB-BZ    MMAX-MEM CELLS ALLOT
CREATE MB-BS    MMAX-MEM CELLS ALLOT
VARIABLE #MEMS   0 #MEMS !

: T-BASE ( t -- b )
   DUP T-BAND0 < IF 1 AND EXIT THEN
   T-BAND0 - T-STRIDE / T-STRIDE * T-BAND0 + ;
: T-STARS ( t -- n )  DUP T-BASE - 2 / ;
: T-PTR?  ( t -- f )  T-STARS 0> ;
\ a type as a .c4r symbol records it: int's code, as ever (g:recty)
: T-REC ( t -- t' )
   DUP t_long < 0= OVER 960 < AND IF t_long - t_int + THEN
   DUP T-FN0 < 0= IF T-STARS 2 * t_int + THEN ;
: T-FN? ( t -- f )  DUP T-FN0 < 0= SWAP T-STARS 0= AND ;
\ struct-band values: a struct, a union or a row
: T-AGG? ( t -- f )  DUP T-STRUCT0 < 0= OVER T-FN0 < AND SWAP T-STARS 0= AND ;
\ what a call through a pointer of type t gives
: FN-RET ( t -- rt )  DUP T-FN? IF T-FN0 - T-STRIDE / CELLS FN-RETS + @ ELSE DROP t_int THEN ;
: T-INDEX ( t -- k )  T-BASE T-STRUCT0 - T-STRIDE / ;
: T-ROW? ( t -- f )
   DUP T-AGG? IF T-INDEX CELLS ST-ROWN + @ 0<> ELSE DROP 0 THEN ;
\ a struct or union value; a row is not one
: T-STRUCT? ( t -- f )
   DUP T-AGG? IF T-ROW? 0= ELSE DROP 0 THEN ;
\ the type of a pointer to a function returning rt
: FN-TYPE ( rt -- t ) {: rt -- t :}
   rt t_int = rt t_char = OR rt T-AGG? OR IF t_int EXIT THEN
   #FNS @ 0 ?DO
      I CELLS FN-RETS + @ rt = IF I T-STRIDE * T-FN0 + UNLOOP EXIT THEN
   LOOP
   #FNS @ FN-MAX < 0= IF ." c4fc: too many kinds of function pointer" .AT CR ABORT THEN
   rt #FNS @ CELLS FN-RETS + !  #FNS @ T-STRIDE * T-FN0 +  1 #FNS +! ;
: ROW-ELEM  ( t -- t' )  T-INDEX CELLS ST-ROWE + @ ;
: ROW-COUNT ( t -- n )   T-INDEX CELLS ST-ROWN + @ ;
\ a row used as a value is the address of its first element
: DECAY ( t -- t' )  DUP T-ROW? IF ROW-ELEM 2 + THEN ;
: T-DEREF ( t -- t' ) 2 - ;
: T-ADDR  ( t -- t' ) 2 + ;
\ an integer VALUE type: no star, no struct
: T-ARITH? ( t -- f ) DUP T-AGG? 0= SWAP T-STARS 0= AND ;
: T-BYTE? ( t -- f )  DUP t_char = OVER t_uchar = OR SWAP t_schar = OR ;
: T-HALF? ( t -- f )  DUP t_short = SWAP t_ushort = OR ;

: T-SIZE ( t -- n )
   DUP T-PTR? IF DROP 1 CELLS EXIT THEN
   DUP T-BYTE? IF DROP 1 EXIT THEN
   DUP T-HALF? IF DROP 2 EXIT THEN
   DUP T-AGG? 0= IF DROP 1 CELLS EXIT THEN
   T-INDEX CELLS ST-SIZE + @ ;
\ What a pointer of this type steps by. One means "emit no multiply at
\ all", which is not an optimisation but what c4lc does -- char * walks
\ byte by byte with no MUL in sight.
: T-STEP ( t -- n )   T-DEREF T-SIZE ;

\ The usual arithmetic conversions. Everything narrower than a word
\ promotes to int, and int < uint < long (at 64 bits) < ulong.
: T-PROMOTE ( t -- t' )
   DUP t_uint = IF EXIT THEN  DUP t_ulong = IF EXIT THEN
   DUP t_long = IF EXIT THEN  DUP t_size = IF EXIT THEN  DROP t_int ;
: T-UNS? ( t -- f )   DUP t_uint = SWAP t_ulong = OR ;
: T-UAC ( a b -- t ) {: a b | pa pb -- t :}
   a T-PROMOTE TO pa   b T-PROMOTE TO pb
   pa t_ulong = pb t_ulong = OR IF t_ulong EXIT THEN
   1 CELLS 8 = IF pa t_size = pb t_size = OR IF
      \ a size: C's size_t against an unsigned int
      pa t_uint = pb t_uint = OR IF t_ulong ELSE t_size THEN EXIT THEN THEN
   pa t_long  = pb t_long  = OR IF t_long  EXIT THEN
   pa t_uint  = pb t_uint  = OR IF t_uint  EXIT THEN
   t_int ;
\ two operands that meet in a long, an unsigned int among them being the
\ long it already is, or in a size: the word's own arithmetic, the type
\ T-UAC's (c4lc's g:longbin?)
: T-LONGBIN? ( a b -- f ) {: a b -- f :}
   1 CELLS 8 <> IF 0 EXIT THEN
   a T-ARITH? b T-ARITH? AND 0= IF 0 EXIT THEN
   a b T-UAC DUP t_long = SWAP t_size = OR ;
\ two arithmetic operands, at least one of them unsigned: the only case
\ that generates anything other than what c4 always has
: T-UNSBIN? ( a b -- f ) {: a b -- f :}
   a T-ARITH? b T-ARITH? AND 0= IF 0 EXIT THEN
   a b T-LONGBIN? IF 0 EXIT THEN
   a T-PROMOTE T-UNS? b T-PROMOTE T-UNS? OR ;
\ ~x and -x: unsigned stays unsigned, long long; everything else is int
: T-UNRES ( t -- t' )  T-PROMOTE ;
\ c4 gives a + b and a - b the LEFT operand's type (char + 1 is a char);
\ a band type promotes instead, as c4lc's g:sumty
: T-SUMTY ( t -- t' )
   DUP t_long = OVER t_size = OR IF EXIT THEN
   DUP T-BAND0 >= OVER T-ARITH? AND IF DROP t_int THEN ;
\ the narrow integers and uint: what an inlined call has to cast to
: T-CONV? ( t -- f )
   DUP t_uchar = OVER t_schar = OR OVER t_short = OR
   OVER t_ushort = OR OVER t_long = OR SWAP t_uint = OR ;

: ST-FINDS ( a u -- k|-1 ) {: a u -- k :}
   #STRUCTS @ 0 ?DO
      I CELLS ST-NLEN + @ u = IF
         I CELLS ST-NAME + @ a u BYTES= IF I UNLOOP EXIT THEN
      THEN
   LOOP -1 ;
: ST-NEW ( a u -- k ) {: a u | k -- k :}
   #STRUCTS @ TO k
   k SMAX-STRUCT < 0= IF ." c4fc: too many structs" .AT CR ABORT THEN
   a k CELLS ST-NAME + !  u k CELLS ST-NLEN + !  0 k CELLS ST-SIZE + !
   0 k CELLS ST-ROWN + !  0 k CELLS ST-ROWE + !  1 k CELLS ST-ALIGN + !
   1 #STRUCTS +!
   k ;
: ST-TYPE ( k -- t )  T-STRIDE * T-STRUCT0 + ;
\ the alignment of a value of type t: c4lc-parse's p:talign
: T-ALIGN ( t -- a )
   BEGIN DUP T-ROW? WHILE ROW-ELEM REPEAT
   DUP T-STRUCT? IF T-INDEX CELLS ST-ALIGN + @ EXIT THEN
   T-SIZE 1 CELLS MIN ;
: ALIGN-UP ( n a -- n' )  DUP >R 1- + R@ / R> * ;
\ the row of N elements of ELEM: the one there is, or a new one
: ROW-TYPE ( elem n -- t ) {: e n | k -- t :}
   #STRUCTS @ 0 ?DO
      I CELLS ST-ROWN + @ n =  I CELLS ST-ROWE + @ e = AND IF I ST-TYPE UNLOOP EXIT THEN
   LOOP
   S" @row" ST-NEW TO k
   e k CELLS ST-ROWE + !   n k CELLS ST-ROWN + !
   e T-SIZE n * k CELLS ST-SIZE + !   e T-ALIGN k CELLS ST-ALIGN + !
   k ST-TYPE ;
\ the scalars one element of type t holds, for brace elision
: T-SCALARS ( t -- n )
   1 SWAP  BEGIN DUP T-ROW? WHILE  DUP ROW-COUNT ROT * SWAP ROW-ELEM  REPEAT  DROP ;

: MEM, ( struct a u type off agg -- ) {: k a u t o ag -- :}
   #MEMS @ MMAX-MEM < 0= IF ." c4fc: too many struct members" .AT CR ABORT THEN
   k #MEMS @ CELLS MB-OWNER + !
   a #MEMS @ CELLS MB-NAME  + !
   u #MEMS @ CELLS MB-NLEN  + !
   t #MEMS @ CELLS MB-TYPE  + !
   o #MEMS @ CELLS MB-OFF   + !
   ag #MEMS @ CELLS MB-AGG  + !
   0 #MEMS @ CELLS MB-QUAL  + !
   0 #MEMS @ CELLS MB-ASZ   + !
   0 #MEMS @ CELLS MB-BW    + !
   1 #MEMS +! ;
\ the qualifier mask of the member MEM, just recorded
: MEM-Q! ( q -- )  #MEMS @ 1- CELLS MB-QUAL + ! ;
\ ... and its storage in bytes, when it is an array
: MEM-ASZ! ( n -- )  #MEMS @ 1- CELLS MB-ASZ + ! ;
\ ... and its bits, when it is a bit-field
: MEM-BF! ( bo w usize signed -- ) {: o w z sg | i -- :}
   #MEMS @ 1- CELLS TO i
   o i MB-BO + !  w i MB-BW + !  z i MB-BZ + !  sg i MB-BS + ! ;
: MEM-FIND ( struct a u -- i|-1 ) {: k a u -- i :}
   #MEMS @ 0 ?DO
      I CELLS MB-OWNER + @ k = IF
         I CELLS MB-NLEN + @ u = IF
            I CELLS MB-NAME + @ a u BYTES= IF I UNLOOP EXIT THEN
         THEN
      THEN
   LOOP -1 ;
