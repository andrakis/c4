\ c4fc gen.f -- code emission, one method per node kind.
\
\ Nothing here dispatches. A kind reaches a phase by having a method in
\ it, and a kind that cannot be assigned to simply has no GEN-ADDR --
\ which is the whole lvalue rule, enforced by the method table rather
\ than by a flag.

:M GEN n_num   >val @ oIMM OP2, ;M
:M GEN n_str   {: n -- :}  n >off @ n >slen @ D-STR, IMMD, ;M
\ L"...": its words, as c4lc-gen's g:dwstr (c4lc-design 14.28)
:M GEN n_wstr  {: n -- :}  n >off @ n >slen @ D-WSTR, IMMD, ;M

\ -- M4: the helpers -----------------------------------------------------
\ Two small routines called where the VM has no opcode: unsigned word
\ division and remainder. Each is laid down ONCE, after the last
\ function, and only if something called it; a call is a JSR to an
\ address in the same unit, so there is no symbol and nothing for c4rlink
\ to know. c4lc-gen.lisp's g:helpbody is the same code, instruction for
\ instruction. The 16-bit loads and store and the logical right shift by
\ a run-time count were helpers too; they are the VM's own now, LH LHU SH
\ and LSR (docs/c4-16bit.md).
0 CONSTANT h_udiv   1 CONSTANT h_umod
CREATE HM-ID VEC ALLOT   CREATE HM-MK VEC ALLOT
: HELP-RESET ( -- )  HM-ID 64 VEC-INIT  HM-MK 64 VEC-INIT ;
HELP-RESET
\ the argument(s) are on the stack but for the one in A
: HCALL ( h n -- ) {: h n -- :}
   oPSH OP,  oJSR BR, HM-MK V,  h HM-ID V,  n oADJ OP2, ;
: HUSED? ( h -- f ) {: h -- f :}
   HM-ID V# 0 ?DO I HM-ID V@ h = IF -1 UNLOOP EXIT THEN LOOP 0 ;
: HRES ( h -- ) {: h -- :}               \ every call to it lands here
   HM-ID V# 0 ?DO I HM-ID V@ h = IF I HM-MK V@ >RES THEN LOOP ;

: L2, ( n -- )  oLEA OP2, ;
: I2, ( n -- )  oIMM OP2, ;
: H-ULT, ( -- )                          \ A := stack (^MIN) vs b (^MIN), flag to come
   oPSH OP, WMIN I2, oXOR OP, oPSH OP, 2 L2, oLI OP, oPSH OP, WMIN I2, oXOR OP, ;
: H-UDIV ( -- ) {: | m1 m2 -- :}
   1 oENT OP2,
   2 L2, oLI OP, oPSH OP, 0 I2, oLT OP, oBZ BR, TO m1
   3 L2, oLI OP, H-ULT, oGE OP, oLEV OP,
   m1 >RES
   3 L2, oLI OP, oPSH OP, 0 I2, oGE OP, oBZ BR, TO m2
   3 L2, oLI OP, oPSH OP, 2 L2, oLI OP, oDIV OP, oLEV OP,
   m2 >RES
   -1 L2, oPSH OP, 3 L2, oLI OP, oPSH OP, 1 I2, oSHR OP,
   oPSH OP, WMIN INVERT I2, oAND OP, oPSH OP, 2 L2, oLI OP, oDIV OP,
   oPSH OP, 1 I2, oSHL OP, oSI OP,
   3 L2, oLI OP, oPSH OP, -1 L2, oLI OP, oPSH OP, 2 L2, oLI OP, oMUL OP, oSUB OP,
   H-ULT, oGE OP,
   oPSH OP, -1 L2, oLI OP, oADD OP, oLEV OP, ;
: H-UMOD ( -- ) {: | m1 m2 m3 m4 -- :}
   1 oENT OP2,
   2 L2, oLI OP, oPSH OP, 0 I2, oLT OP, oBZ BR, TO m1
   3 L2, oLI OP, H-ULT, oLT OP, oBZ BR, TO m2
   3 L2, oLI OP, oLEV OP,
   m2 >RES
   3 L2, oLI OP, oPSH OP, 2 L2, oLI OP, oSUB OP, oLEV OP,
   m1 >RES
   3 L2, oLI OP, oPSH OP, 0 I2, oGE OP, oBZ BR, TO m3
   3 L2, oLI OP, oPSH OP, 2 L2, oLI OP, oMOD OP, oLEV OP,
   m3 >RES
   -1 L2, oPSH OP, 3 L2, oLI OP, oPSH OP, 3 L2, oLI OP, oPSH OP, 1 I2, oSHR OP,
   oPSH OP, WMIN INVERT I2, oAND OP, oPSH OP, 2 L2, oLI OP, oDIV OP,
   oPSH OP, 1 I2, oSHL OP, oPSH OP, 2 L2, oLI OP, oMUL OP, oSUB OP, oSI OP,
   -1 L2, oLI OP, H-ULT, oLT OP, oBZ BR, TO m4
   -1 L2, oLI OP, oLEV OP,
   m4 >RES
   -1 L2, oLI OP, oPSH OP, 2 L2, oLI OP, oSUB OP, oLEV OP, ;
: EMIT-HELPERS ( -- )
   h_udiv  HUSED? IF h_udiv  HRES H-UDIV THEN
   h_umod  HUSED? IF h_umod  HRES H-UMOD THEN ;

\ -- M4: loads, stores and conversions by type ----------------------------
\ (MASK, and SEXT, are emit.f's, for inline.f too)
: XMIN, ( -- )    oPSH OP, WMIN oIMM OP2, oXOR OP, ;

\ A variable's symbol carries the LEA operand it was given: positive for
\ a parameter, negative for a local. c4 addresses both the same way, so
\ one method covers both and the symbol table is where the difference
\ lives.
: LOAD, ( ct -- ) {: t -- :}
   t t_char = t t_schar = OR IF oLC OP, EXIT THEN
   t t_uchar = IF oLCU OP, EXIT THEN
   t t_short = IF oLH OP, EXIT THEN
   t t_ushort = IF oLHU OP, EXIT THEN
   t t_uint = W64? AND IF oLI OP, M32 MASK, EXIT THEN
   oLI OP, ;
: STORE, ( ct -- ) {: t -- :}
   t T-BYTE? IF oSC OP, EXIT THEN
   t T-HALF? IF oSH OP, EXIT THEN
   oSI OP, ;
\ SC leaves in A the byte it stored as a signed char (c4's own rule, right for
\ char), so the value of an assignment to an unsigned char, or of its ++ or
\ --, has to be cut back to 0..255. n_expst says when nobody wants the value,
\ so that `p[i] = c;` costs what it always did. As c4lc's g:vunused.
VARIABLE VUNUSED   0 VUNUSED !

\ The conversion code for a value of type f in A, to type t: only to an
\ integer type, and nothing when it already fits (c4lc's g:convert!).
: CONVERT, ( f t -- ) {: f t -- :}
   t T-ARITH? 0= IF EXIT THEN
   t t_char = t t_schar = OR IF f t_char = f t_schar = OR 0= IF 8 SEXT, THEN EXIT THEN
   t t_uchar = IF f t_uchar <> IF 255 MASK, THEN EXIT THEN
   t t_short = IF f T-BYTE? f t_short = OR 0= IF 16 SEXT, THEN EXIT THEN
   t t_ushort = IF f t_uchar = f t_ushort = OR 0= IF 65535 MASK, THEN EXIT THEN
   t t_uint = W64? AND IF
      f t_uchar = f t_ushort = OR f t_uint = OR 0= IF M32 MASK, THEN EXIT THEN
   \ an unsigned int made an int at 64 bits: bit 31 is its sign, as C's
   \ 32-bit int reads it (c4lc's g:u2i?)
   t t_int = IF f U2I? IF 32 SEXT, THEN THEN ;
\ ... and the one an assignment, a ++ or a return makes. char keeps c4's
\ own rule (SC drops the rest, the value stays); the new types get C's.
: SCONV, ( f t -- ) {: f t -- :}
   t t_char = t t_ulong = OR IF EXIT THEN
   t t_int = IF f U2I? IF 32 SEXT, THEN EXIT THEN
   f t CONVERT, ;

\ -- M4: const --------------------------------------------------------------
\ Worded exactly as c4lc-gen.lisp words them, because the diagnostics
\ battery holds the two to the same output. A warning prints only when
\ the image goes to a file (-o): c4th has no stderr, and on stdout it
\ would be part of the image.
\ FNA/FNU and RETT/RETQ, the function being generated and its return
\ type and mask, are in emit.f: the inliner swaps the latter too.
: FN-NAME! ( a u -- )  FNU ! FNA ! ;
: FN-RET! ( t q -- )   RETQ ! RETT ! ;
357913940 CONSTANT CQ1                  \ the const bits of levels 1..14
: .INFN ( -- )  ."  (in function " FNA @ FNU @ TYPE ." )" CR ;
: WCHECK ( lvalue a u -- ) {: n a u -- :}
   n CQ 1 AND IF ." error: " a u TYPE ."  of read-only location" .INFN ABORT THEN ;
: DROPPED? ( lq rq -- f )  SWAP INVERT AND CQ1 AND 0<> ;
: WARN? ( -- f )  COLLECT @ 0= OUTNAME @ 0<> AND ;
: QWARN ( a u -- )
   WARN? 0= IF 2DROP EXIT THEN
   ." warning: " TYPE ."  discards const qualifier" .INFN ;
\ argument i of a call to f, after it is generated
: ARGCHECK ( arg i f -- ) {: a i f -- :}
   f y.pt @ 0= IF EXIT THEN
   i f y.nfix @ < 0= IF EXIT THEN
   f y.pt @ i CELLS + @ T-PTR? 0= IF EXIT THEN
   f y.pq @ i CELLS + @  a CQ  DROPPED? 0= IF EXIT THEN
   WARN? 0= IF EXIT THEN
   ." warning: passing argument " i 1+ .N ."  of " f y.name @ f y.nlen @ TYPE
   ."  discards const qualifier" .INFN ;

\ An AGGREGATE -- an array, or a struct variable -- is a name that
\ stands for its own address, so its value IS the LEA and there is no
\ load. That one flag is the whole of array decay.
:M GEN-ADDR n_var  >sym @ y.val @ oLEA OP2, ;M
:M GEN      n_var {: n | y -- :}
   n >sym @ TO y   y y.val @ oLEA OP2,
   y y.agg @ IF EXIT THEN   y y.ct @ LOAD, ;M
\ An initialised global's address is final the moment it is declared,
\ because region 1 begins at zero; every other global is a slot number
\ until the end of the program.
: GADDR, ( y -- ) {: y -- :}
   y y.class @ c_extg = IF oIMM y y.val @ EXTREF, EXIT THEN
   y y.ini @ IF y y.val @ IMMI, ELSE y y.val @ IMMG, THEN ;
\ Calling through a POINTER, which is what a threaded Forth spends its
\ life doing: JSRI through a global, JSRS through a frame slot. Only a
\ name whose class is fun or ext is a JSR to a known address.
: GJSRI, ( y -- ) {: y -- :}
   y y.ini @ IF oJSRI y y.val @ DOP, ELSE oJSRI y y.val @ GOP, THEN ;
:M GEN-ADDR n_gvar >sym @ GADDR, ;M
:M GEN      n_gvar {: n | y -- :}
   n >sym @ TO y   y GADDR,
   y y.agg @ IF EXIT THEN   y y.ct @ LOAD, ;M

: FNADDR, ( y -- ) {: y -- :}
   y y.class @ c_ext = IF oIMM y y.val @ EXTREF, EXIT THEN
   oIMM y FREF, ;
:M GEN      n_fnref  >sym @ FNADDR, ;M
:M GEN-ADDR n_fnref  >sym @ FNADDR, ;M
:M CT       n_fnref  >sym @ y.ct @ ;M

:M GEN      n_cast {: n -- :}  n >expr @ GEN  n >expr @ CT n >ctype @ CONVERT, ;M
:M GEN-ADDR n_cast >expr @ GEN-ADDR ;M
:M CT       n_cast >ctype @ ;M
:M CQ       n_cast >cq @ ;M
:M CQ       n_fnref DROP 0 ;M

:M CT n_num  >nty @ ;M
:M CT n_str  DROP UCHAR @ IF t_uchar 2 + ELSE 2 THEN ;M   \ char *, or unsigned char *
:M CT n_wstr DROP t_int 2 + ;M                               \ int *: wchar_t is int
:M CT n_var  >sym @ y.ct @ ;M
:M CT n_gvar >sym @ y.ct @ ;M
\ c4lc's g:typeof, rule for rule: c4 gives + and - the left operand's
\ type (a band type promotes), char * - char * stays a char *, and an
\ unsigned operand brings the usual arithmetic conversions.
\ Two locals, as before M4: this recurses down the left operand, and
\ c4th's locals stack is 512 cells with no check (see c4fc-design.md).
:M CT n_bin {: n | lt -- :}
   n >lhs @ CT TO lt
   n >op @ oADD = n >op @ oSUB = OR IF
      lt T-PTR? IF
         n >op @ oADD = IF lt EXIT THEN
         lt T-STEP 1 > n >rhs @ CT lt = AND IF t_wlong EXIT THEN  lt EXIT THEN
      lt n >rhs @ CT T-LONGBIN? IF lt n >rhs @ CT T-UAC EXIT THEN
      lt n >rhs @ CT T-UNSBIN? IF lt n >rhs @ CT T-UAC EXIT THEN
      lt T-SUMTY EXIT THEN
   n >op @ oSHL = n >op @ oSHR = OR IF lt T-ARITH? IF lt T-UNRES ELSE t_int THEN EXIT THEN
   n >op @ CMPOP? IF t_int EXIT THEN
   lt n >rhs @ CT T-LONGBIN? IF lt n >rhs @ CT T-UAC EXIT THEN
   lt n >rhs @ CT T-UNSBIN? IF lt n >rhs @ CT T-UAC ELSE t_int THEN ;M
\ by name: a function's type, or what a pointer's type says comes back
:M CT n_call >fn @ DUP y.class @ DUP c_fun = OVER c_ext = OR SWAP c_builtin = OR
   IF y.ct @ ELSE y.ct @ DUP T-FN? IF FN-RET THEN THEN ;M
\ ... through an expression, (k ? f : g)(x): c4lc-gen's g:tgtret
: TGT-RET ( n -- t )
   DUP >TAG n_fnref = IF >sym @ y.ct @ EXIT THEN
   DUP >TAG n_cond = IF
      DUP >else @ >TAG n_num = IF >body @ ELSE >else @ THEN RECURSE EXIT THEN
   DUP >TAG n_comma = IF DUP >argn @ 1- CELLS SWAP >args @ + @ RECURSE EXIT THEN
   CT FN-RET ;
:M CT n_icall >fn @ TGT-RET ;M
:M CT n_asgn >lhs @ CT ;M

\ The qualifier mask of an expression (c4lc's g:qualof): two bits a
\ pointer level, level 0 the object the expression designates.
:M CQ n_num  DROP 0 ;M
:M CQ n_str  DROP 0 ;M
:M CQ n_wstr DROP 0 ;M
:M CQ n_bin  DROP 0 ;M
:M CQ n_var  >sym @ y.q @ ;M
:M CQ n_gvar >sym @ y.q @ ;M
:M CQ n_call >fn @ y.rq @ ;M
:M CQ n_icall DROP 0 ;M
:M CQ n_asgn >lhs @ CQ ;M

\ -mcisc: LXI and SXI fold scale-add-load (or -store) into one opcode,
\ but only for `var[expr]` whose base is a PLAIN VARIABLE of statically
\ known 8-byte scalar element type. Anything more complex -- a member, a
\ dereference, a call -- falls back, because establishing its type here
\ would mean either evaluating it twice or duplicating the inference
\ that codegen already does as a side effect. Deliberately the same
\ conservatism as c4lc's, so the two agree.
: CISC-INDEX? ( n -- f ) {: n | b t -- f :}
   CISC @ 0= IF 0 EXIT THEN
   n >TAG n_index <> IF 0 EXIT THEN
   n >lhs @ TO b
   b >TAG n_var <> b >TAG n_gvar <> AND IF 0 EXIT THEN
   b CT TO t
   t T-PTR? 0= IF 0 EXIT THEN
   t T-DEREF TO t
   t T-STRUCT? IF 0 EXIT THEN
   t T-BAND0 < t T-FN? OR 0= IF 0 EXIT THEN   \ a band type needs a mask or a helper
   t t_char <> ;

\ struct = struct (M7b): the bytes, by the VM's own memcpy -- what a
\ builtin memcpy(&L, &R, sizeof L) compiles to, as c4lc-gen's
\ g:structassign. The right side must be an lvalue, so it has GEN-ADDR.
: STRUCT-ASGN ( n -- ) {: n -- :}
   n >lhs @ GEN-ADDR   oPSH OP,
   n >rhs @ GEN-ADDR   oPSH OP,
   n >lhs @ CT T-SIZE oIMM OP2,   oPSH OP,
   oMCPY OP,   3 oADJ OP2, ;
\ A word-sized local, under -mfuse: the value and then STL, with no address on the
\ stack while the value is worked out (c4lc's g:stl?).
: STL? ( lhs -- f ) {: l | y t -- f :}
   FUSE @ 0= IF 0 EXIT THEN
   l >TAG n_var <> IF 0 EXIT THEN
   l >sym @ TO y
   y y.agg @ IF 0 EXIT THEN
   y y.ct @ TO t
   t T-BYTE? t T-HALF? OR t T-STRUCT? OR 0= ;
: STL, ( lhs -- )  >sym @ y.val @ oSTL OP2, ;

\ -- bit-fields (c4lc-gen's, docs/c4cxx-plan.md 3.9) ---------------------
\ A bit-field's value is its unit, loaded unsigned (LCU, LHU, LI), shifted
\ up to the word's top and back down (SHR or LSR). A store loads the unit,
\ clears the field's bits, ORs in the new ones and stores the unit; its
\ value, when wanted, is the field read back from that unit. op=, ++ and
\ -- keep the unit's address in a temporary (n_bftemp) and are a store of
\ the value worked out. The instructions are c4lc's, one for one.
VARIABLE BFOK   0 BFOK !
\ the member number of a bit-field lvalue, or -1
: BFI ( n -- i ) {: n -- i :}
   n >TAG n_member = IF n >mbit @ 1- EXIT THEN
   n >TAG n_bftemp = IF n >bmix @ EXIT THEN
   -1 ;
: BF-W ( i -- w )  CELLS MB-BW + @ ;
: BF-O ( i -- o )  CELLS MB-BO + @ ;
: BF-Z ( i -- z )  CELLS MB-BZ + @ ;
: BF-S ( i -- f )  CELLS MB-BS + @ ;
\ the field's width as a mask of low bits
: BF-LOW ( i -- m )  BF-W DUP WBITS = IF DROP -1 ELSE 1 SWAP LSHIFT 1- THEN ;
: BF-LOAD, ( i -- )  BF-Z DUP 1 = IF DROP oLCU OP, EXIT THEN  2 = IF oLHU OP, ELSE oLI OP, THEN ;
: BF-STORE, ( i -- ) BF-Z DUP 1 = IF DROP oSC OP, EXIT THEN  2 = IF oSH OP, ELSE oSI OP, THEN ;
: SHIFT, ( n op -- ) {: n op -- :}  n 0> IF oPSH OP,  n oIMM OP2,  op OP, THEN ;
\ the field, from its unit in A
: BF-EXT, ( i -- ) {: i -- :}
   WBITS i BF-O i BF-W + - oSHL SHIFT,
   WBITS i BF-W - i BF-S IF oSHR ELSE oLSR THEN SHIFT, ;
\ the unit's address in A
: BF-ADDR ( n -- ) {: n -- :}
   n >TAG n_bftemp = IF n >off @ oLEA OP2,  oLI OP, EXIT THEN
   1 BFOK !  n GEN-ADDR ;
: BF-GET ( n -- ) {: n | i -- :}
   n BFI TO i   n BF-ADDR  i BF-LOAD,  i BF-EXT, ;
\ the new bits, from the value in A of type f: converted, cut, moved up
: BF-BITS, ( i f vt -- ) {: i f vt -- :}
   f vt SCONV,
   i BF-W WBITS < IF i BF-LOW MASK, THEN
   i BF-O oSHL SHIFT, ;
\ the unit, its field's bits cleared
: BF-CLEAR, ( i -- ) {: i -- :}
   i BF-LOAD,  oPSH OP,  i BF-LOW i BF-O LSHIFT INVERT oIMM OP2,  oAND OP, ;
DEFER BF-ASGN ( lhs rhs -- )

\ -O: a value nobody wants that costs nothing to leave out, as c4lc-gen's
\ g:drop?: a literal, a string, a variable whose qualifiers say nothing
\ volatile at any level, a function's name, and casts, + - * << >> & | ^,
\ comparisons, ! ~ unary -, && || ?: and commas over those. Never a call, a
\ store, ++ or --, a load through a pointer or an index, or a division,
\ which can trap. So `(void) x;` is no code at all.
715827882 CONSTANT DROP-VBITS          \ the volatile bit of levels 0..14
: DROP-OP? ( op -- f ) {: o -- f :}
   o oADD = o oSUB = OR o oMUL = OR o oSHL = OR o oSHR = OR
   o oAND = OR o oOR = OR o oXOR = OR o CMPOP? OR ;
: DROP? ( x -- f ) {: x | k v -- f :}
   x >TAG TO k
   k n_num = k n_str = OR k n_wstr = OR k n_fnref = OR IF -1 EXIT THEN
   k n_var = k n_gvar = OR IF x >sym @ y.q @ DROP-VBITS AND 0= EXIT THEN
   k n_cast = IF x >expr @ RECURSE EXIT THEN
   k n_not = k n_bnot = OR k n_neg = OR IF x >opnd @ RECURSE EXIT THEN
   k n_bin = IF x >op @ DROP-OP? 0= IF 0 EXIT THEN THEN
   k n_bin = k n_land = OR k n_lor = OR IF
      x >lhs @ RECURSE 0= IF 0 EXIT THEN  x >rhs @ RECURSE EXIT THEN
   k n_cond = IF
      x >cond @ RECURSE 0= IF 0 EXIT THEN  x >body @ RECURSE 0= IF 0 EXIT THEN
      x >else @ RECURSE EXIT THEN
   k n_comma = IF
      x >args @ TO v
      x >argn @ 0 ?DO I CELLS v + @ RECURSE 0= IF 0 UNLOOP EXIT THEN LOOP
      -1 EXIT THEN
   0 ;

\ -O: is y a local whose stores are left out (c4lc-gen's g:ds-sym?)? A
\ non-volatile local, a scalar but not a long long, whose name tree.f's count
\ says nothing reads. Never a parameter (a slot above bp, the caller's: C4KE's
\ trap handlers return a value by storing to theirs).
: DS-TY? ( t -- f )
   DUP 960 < IF DROP -1 EXIT THEN  DUP 1024 < IF DROP 0 EXIT THEN  1024 - 63 AND 0<> ;
: DS-SYM? ( y -- f ) {: y -- f :}
   DS-ON @ 0= IF 0 EXIT THEN
   y y.class @ c_loc <> IF 0 EXIT THEN
   y y.val @ 0< 0= IF 0 EXIT THEN
   y y.q @ DROP-VBITS AND IF 0 EXIT THEN
   y y.ct @ DS-TY? 0= IF 0 EXIT THEN
   y y.name @ y y.nlen @ DS-DEAD? ;

\ x, whose value nobody wants (c4lc's g:effect). A store to a bit-field,
\ then, costs no reading back. Under -O, what is left once DROP? is taken
\ out: a cast's operand, each of a comma's operands, or nothing; and of a
\ store to a local nothing reads (DS-SYM?), its value.
\ a test's expression, whose value is wanted only as zero or not (14.42:
\ an && or an || there keeps c4's code)
VARIABLE TRUTHOF   0 TRUTHOF !
: TGEN ( n -- )  DUP TRUTHOF !  GEN  0 TRUTHOF ! ;
: EFFECT ( x -- ) {: x | v -- :}
   OPTIMIZE @ IF
      x DROP? IF EXIT THEN
      x >TAG n_cast = IF x >expr @ RECURSE EXIT THEN
      x >TAG n_comma = IF
         x >args @ TO v
         x >argn @ 0 ?DO I CELLS v + @ RECURSE LOOP EXIT THEN
      x >TAG n_asgn = IF x >lhs @ >TAG n_var = IF x >lhs @ >sym @ DS-SYM? IF
         x >rhs @ RECURSE EXIT THEN THEN THEN
   THEN
   x >TAG n_preinc =  x >TAG n_predec = OR  x >TAG n_postinc = OR  x >TAG n_postdec = OR
   IF 1 VUNUSED ! THEN
   x >TAG n_asgn = x >TAG n_opasgn = OR IF
      x >lhs @ BFI 0< 0= IF 1 VUNUSED !  x GEN EXIT THEN THEN
   x >TAG n_asgn = IF x CT t_uchar = VUNUSED ! THEN
   x >TAG n_land = x >TAG n_lor = OR IF x TGEN EXIT THEN
   x GEN ;

:M GEN n_asgn {: n | u -- :}
   n >lhs @ CT T-STRUCT? IF n STRUCT-ASGN EXIT THEN
   n >lhs @ BFI 0< 0= IF n >lhs @ n >rhs @ BF-ASGN EXIT THEN
   VUNUSED @ TO u  0 VUNUSED !
   \ base and index both stay on the stack, unscaled, until the value is
   \ evaluated -- SXI wants all three, and computing the address first
   \ would need a slot to hold it across the right-hand side.
   n >lhs @ CISC-INDEX? IF
      n >lhs @ >lhs @ GEN  oPSH OP,
      n >lhs @ >rhs @ GEN  oPSH OP,
      n >rhs @ GEN  oSXI OP,
      u 0= n >lhs @ CT t_uchar = AND IF 255 MASK, THEN EXIT THEN
   n >lhs @ STL? IF
      n >lhs @ S" assignment" WCHECK
      n >rhs @ GEN
      n >rhs @ CT  n >lhs @ CT  SCONV,
      n >lhs @ CT T-PTR? IF
         n >lhs @ CQ  n >rhs @ CQ  DROPPED? IF S" assignment" QWARN THEN THEN
      n >lhs @ STL,
      EXIT THEN
   n >lhs @ GEN-ADDR
   n >lhs @ S" assignment" WCHECK
   oPSH OP,
   n >rhs @ GEN
   n >rhs @ CT  n >lhs @ CT  SCONV,
   n >lhs @ CT T-PTR? IF
      n >lhs @ CQ  n >rhs @ CQ  DROPPED? IF S" assignment" QWARN THEN THEN
   n >lhs @ CT STORE,
   u 0= n >lhs @ CT t_uchar = AND IF 255 MASK, THEN ;M

\ Pointer arithmetic scales by what the pointer points AT, and a step of
\ one emits no multiply at all -- which is not an optimisation but what
\ c4lc does: char * walks byte by byte with no MUL in sight.
: SCALE, ( t -- )   T-STEP DUP 1 = IF DROP EXIT THEN oPSH OP, oIMM OP2, oMUL OP, ;
: STEP-OF ( t -- n ) DUP T-PTR? IF T-STEP ELSE DROP 1 THEN ;

\ M4: an unsigned operand. uint on a 64-bit host ("narrow") is kept in
\ [0, 2^32), so the signed opcodes are right once the other side of a
\ compare or a division is cut into range, and a result that can leave
\ the range is cut back. A whole unsigned word flips the sign bit for an
\ ordering, calls a helper to divide, and masks a right shift.
: NARROW? ( n -- f )                     \ the result is a 64-bit host's uint
   W64? 0= IF DROP 0 EXIT THEN
   DUP >op @ DUP oSHL = SWAP oSHR = OR IF >lhs @ CT T-PROMOTE ELSE
   DUP >lhs @ CT SWAP >rhs @ CT T-UAC THEN  t_uint = ;
: ORD? ( op -- f )  DUP CMPOP? OVER oEQ <> AND SWAP oNE <> AND ;
: CUT? ( op t -- f )                     \ narrow: must this operand be masked?
   T-PROMOTE t_uint <> SWAP DUP CMPOP? SWAP DUP oDIV = SWAP oMOD = OR OR AND ;
\ does this operator have an unsigned operand (after promotion)?
: UNSBIN? ( n -- f )
   DUP >op @ DUP oSHL = SWAP oSHR = OR IF
      >lhs @ CT DUP T-ARITH? IF T-PROMOTE T-UNS? ELSE DROP 0 THEN EXIT THEN
   DUP >lhs @ CT SWAP >rhs @ CT T-UNSBIN? ;

\ a size known here and not negative -- sizeof x, sizeof a / sizeof a[0],
\ sizeof x - 1 -- against an unsigned int: both are in [0, 2^63), where the
\ signed order and division are the unsigned ones (c4lc-gen's g:sizeuns?)
: SIZEVAL ( n -- v ok )
   DUP >TAG n_num = IF DUP >val @ SWAP >nty @ t_uint <> EXIT THEN
   DUP >TAG n_bin <> IF DROP 0 0 EXIT THEN
   DUP >op @ DUP oADD = OVER oSUB = OR OVER oMUL = OR SWAP oDIV = OR 0= IF DROP 0 0 EXIT THEN
   DUP >lhs @ RECURSE 0= IF 2DROP 0 0 EXIT THEN
   OVER >rhs @ RECURSE 0= IF 2DROP DROP 0 0 EXIT THEN
   DUP 0= IF  2 PICK >op @ oDIV = IF 2DROP DROP 0 0 EXIT THEN  THEN
   ROT >op @ FOLD1 ;
: SIZELIT? ( n -- f )
   W64? 0= IF DROP 0 EXIT THEN
   DUP CT t_size <> IF DROP 0 EXIT THEN
   SIZEVAL IF 0< 0= ELSE DROP 0 THEN ;
: SIZEUNS? ( n -- f )
   DUP >lhs @ CT T-PROMOTE t_uint = IF >rhs @ SIZELIT? EXIT THEN
   DUP >rhs @ CT T-PROMOTE t_uint = IF >lhs @ SIZELIT? ELSE DROP 0 THEN ;
: FLIP? ( n -- f )  DUP >op @ ORD? IF SIZEUNS? 0= ELSE DROP 0 THEN ;

\ ONE word, no locals, and the node kept on the DATA stack. Code
\ generation recurses with the expression, through this word and GEN
\ alone, so this is two return-stack cells a level -- what it was before
\ M4 -- and no locals frame at all. c4th's return stack is 256 cells
\ and checked; its locals stack is 512 and not (c4fc-design.md), and a
\ frame per level is what a 60-term unsigned expression overflowed.
:M GEN n_bin
   DUP UNSBIN? IF
      \ an unsigned operand: the usual arithmetic conversions
      DUP >lhs @ GEN
      DUP NARROW? IF DUP >op @ OVER >lhs @ CT CUT? IF M32 MASK, THEN
      ELSE DUP FLIP? IF XMIN, THEN THEN
      oPSH OP,
      DUP >rhs @ GEN
      DUP NARROW? IF
         DUP >op @ OVER >rhs @ CT CUT? IF M32 MASK, THEN
         >op @ DUP OP,
         DUP oADD = OVER oSUB = OR OVER oMUL = OR OVER oSHL = OR OVER oOR = OR
         SWAP oXOR = OR IF M32 MASK, THEN
         EXIT THEN
      DUP FLIP? IF XMIN, THEN
      DUP >op @ oDIV = OVER >op @ oMOD = OR IF
         DUP SIZEUNS? IF >op @ OP, EXIT THEN
         >op @ oDIV = IF h_udiv ELSE h_umod THEN 2 HCALL EXIT THEN
      DUP >op @ oSHR = IF
         >rhs @ DUP NUM? IF
            >val @ oSHR OP,
            DUP 0> OVER WBITS < AND IF -1 WBITS ROT - LSHIFT INVERT MASK, ELSE DROP THEN
         ELSE DROP oLSR OP, THEN
         EXIT THEN
      >op @ OP, EXIT
   THEN
   \ c4's own operators, as they always were
   DUP >lhs @ CT T-PTR? IF
      DUP >op @ oADD = IF
         DUP >lhs @ GEN oPSH OP,  DUP >rhs @ GEN  >lhs @ CT SCALE,  oADD OP, EXIT THEN
      DUP >op @ oSUB = IF
         DUP >rhs @ CT OVER >lhs @ CT = IF   \ pointer minus pointer is a count
            DUP >lhs @ GEN oPSH OP,  DUP >rhs @ GEN  oSUB OP,
            >lhs @ CT T-STEP DUP 1 = IF DROP EXIT THEN
            oPSH OP, oIMM OP2, oDIV OP, EXIT THEN
         DUP >lhs @ GEN oPSH OP,  DUP >rhs @ GEN  >lhs @ CT SCALE,  oSUB OP, EXIT THEN
   THEN
   DUP >lhs @ GEN  oPSH OP,  DUP >rhs @ GEN  >op @ OP, ;M

:M GEN-ADDR n_index {: n -- :}
   n >lhs @ GEN  oPSH OP,
   n >rhs @ GEN  n >lhs @ CT SCALE,
   oADD OP, ;M
:M GEN n_index {: n -- :}
   n CISC-INDEX? IF
      n >lhs @ GEN  oPSH OP,  n >rhs @ GEN  oLXI OP, EXIT THEN
   n GEN-ADDR  n >lhs @ CT T-DEREF  DUP T-ROW? IF DROP ELSE LOAD, THEN ;M
\ a row's value is its first element's address (M9)
:M CT  n_index  >lhs @ CT T-DEREF DECAY ;M
:M CQ  n_index  >lhs @ CQ 2 RSHIFT ;M

\ a bit-field's unit only for the bit-field code (BF-ADDR)
:M GEN-ADDR n_member {: n | ok -- :}
   BFOK @ TO ok  0 BFOK !
   n >lhs @ GEN
   n >mbit @ ok 0= AND IF ." c4fc: the address of a bit-field" .AT CR ABORT THEN
   n >moff @ ?DUP IF oPSH OP, oIMM OP2, oADD OP, THEN ;M
:M GEN n_member {: n -- :}
   n >mbit @ IF n BF-GET EXIT THEN
   n GEN-ADDR
   n >magg @ IF EXIT THEN               \ an array member is its address
   n >mtype @ LOAD, ;M
:M CT  n_member  >mtype @ ;M
\ a member inherits the qualifiers of the struct it is read out of; an
\ ARRAY member hands them on to its elements. >lhs is the struct's
\ ADDRESS (x.m is (&x)->m), so the struct's own level is level 1 there.
:M CQ  n_member {: n | sq -- q :}
   n >lhs @ CQ 2 RSHIFT 3 AND TO sq
   n >mq @  n >magg @ IF sq 2 LSHIFT ELSE sq THEN OR ;M

\ Arguments push left to right, then the call, then the drop. A builtin
\ is the same shape with an opcode where the JSR goes -- which is why
\ printf needs no special case anywhere else.
\ Calling a variadic function: push everything, push how many of them
\ were EXTRA, call __c4cc_make_va, drop the count and the extras, and
\ push what it returned. The callee sees its fixed parameters plus one
\ more -- which is why `int vsum(int n, ...)` finds n at bp+3 and not
\ bp+2, and why the ... needs no prologue of its own.
\ Every operand is evaluated, in order, and the value is the last one's
\ -- so the type is the last one's too.
:M CT n_comma {: n -- t :}  n >args @ n >argn @ 1- CELLS + @ CT ;M
:M CQ n_comma {: n -- q :}  n >args @ n >argn @ 1- CELLS + @ CQ ;M
:M GEN n_comma {: n | v -- :}
   n >args @ TO v
   n >argn @ 0 ?DO
      I CELLS v + @  I 1+ n >argn @ = IF GEN ELSE EFFECT THEN
   LOOP ;M

\ What a call compiles to is decided entirely by the CLASS of the name
\ being called: an opcode for a builtin, JSR to a known address, JSRI
\ through a global, JSRS through a frame slot, and an unresolved
\ reference for anything this unit only declares.
: CALL, ( y -- ) {: f -- :}
   f y.class @ c_builtin = IF f y.val @ OP, EXIT THEN
   f y.class @ c_glo     = IF f GJSRI, EXIT THEN
   f y.class @ c_loc     = IF f y.val @ oJSRS OP2, EXIT THEN
   f y.class @ c_ext     = IF oJSR  f y.val @ EXTREF, EXIT THEN
   f y.class @ c_extg    = IF oJSRI f y.val @ EXTREF, EXIT THEN
   f JSRF, ;

\ A struct passed by value (M9), as c4lc-gen's g:structpush: its words,
\ the last pushed first, so the first lands at the parameter's address.
\ Its address waits in a two-word temporary just past the locals, free
\ again once the words are pushed; the function's ENT grows by the most
\ any push needed (TMAX). Returns the words pushed.
VARIABLE TCUR   0 TCUR !
VARIABLE TMAX   0 TMAX !
: STRUCT-PUSH ( node t -- w ) {: a t | d w j -- w :}
   TCUR @   2 TCUR +!   TCUR @ TMAX @ MAX TMAX !
   NLOC @ TCUR @ + NEGATE TO d
   d oLEA OP2,  oPSH OP,  a GEN-ADDR  oSI OP,
   t T-SIZE 1 CELLS 1- + 1 CELLS / TO w
   w 1- TO j
   BEGIN j 0< 0= WHILE
      d oLEA OP2,  oLI OP,
      j IF  oPSH OP,  j CELLS oIMM OP2,  oADD OP,  THEN
      oLI OP,  oPSH OP,
      j 1- TO j
   REPEAT
   TCUR !
   w ;

\ can n store anything (an assignment, ++ or --, a call)? Then a store to
\ a bit-field reads its unit after n, which may write that unit too
\ (f.a = f.b = 7). Anything not known here counts as storing: c4lc-gen's
\ g:bfstores?.
: BF-STORES? ( n -- f ) {: n | k -- f :}
   n >TAG TO k
   k n_num = k n_str = OR k n_wstr = OR k n_var = OR k n_gvar = OR k n_fnref = OR k n_bftemp = OR
   IF 0 EXIT THEN
   k n_member = IF n >lhs @ RECURSE EXIT THEN
   k n_deref = k n_addr = OR k n_neg = OR k n_bnot = OR k n_not = OR
   IF n >opnd @ RECURSE EXIT THEN
   k n_cast = IF n >expr @ RECURSE EXIT THEN
   k n_index = k n_land = OR k n_lor = OR k n_bin = OR IF
      n >lhs @ RECURSE IF -1 EXIT THEN  n >rhs @ RECURSE EXIT THEN
   k n_cond = IF
      n >cond @ RECURSE IF -1 EXIT THEN  n >body @ RECURSE IF -1 EXIT THEN
      n >else @ RECURSE EXIT THEN
   -1 ;
\ a two-word temporary, freed when the statement ends (as n_opasgn's)
: BF-TEMPW ( -- off )
   2 TCUR +!   TCUR @ TMAX @ MAX TMAX !
   NLOC @ TCUR @ + NEGATE ;
: (BF-ASGN) ( lhs rhs -- ) {: l r | u i vt t -- :}
   VUNUSED @ TO u  0 VUNUSED !
   l BFI TO i   l CT TO vt
   l S" assignment" WCHECK
   r BF-STORES? IF
      \ the unit's address, then the new bits, in the temporary's two
      \ words; then the unit, read last
      BF-TEMPW TO t
      t oLEA OP2,  oPSH OP,  l BF-ADDR  oSI OP,
      t 1+ oLEA OP2,  oPSH OP,  r GEN  i r CT vt BF-BITS,  oSI OP,
      t oLEA OP2,  oLI OP,  oPSH OP,  i BF-CLEAR,
      oPSH OP,  t 1+ oLEA OP2,  oLI OP,
   ELSE
      l BF-ADDR  oPSH OP,  i BF-CLEAR,  oPSH OP,
      r GEN  i r CT vt BF-BITS,
   THEN
   oOR OP,  i BF-STORE,
   u 0= IF i BF-EXT, THEN ;
' (BF-ASGN) IS BF-ASGN
\ the unit's address in a temporary: the field as an n_bftemp
: BF-TEMP ( lhs -- node ) {: l | off t -- t :}
   BF-TEMPW TO off
   off oLEA OP2,  oPSH OP,  l BF-ADDR  oSI OP,
   n_bftemp 4 CELLS NEW TO t
   off t >off !  l CT t >nty !  l BFI t >bmix !
   t ;
:M GEN n_bftemp  BF-GET ;M
:M CT  n_bftemp  >nty @ ;M
:M CQ  n_bftemp  DROP 0 ;M
\ ++ and -- of a bit-field: a store of the value stepped; x++'s value is
\ the new one stepped back and cut to the field again
: BF-INCDEC, ( node op post -- ) {: n op post | l i u t b -- :}
   n >opnd @ TO l   l BFI TO i
   VUNUSED @ TO u  0 VUNUSED !
   l op oADD = IF S" increment" ELSE S" decrement" THEN WCHECK
   l BF-TEMP TO t
   u VUNUSED !
   n_bin 4 CELLS NEW TO b
   t b >lhs !   1 t_int NUM-OF b >rhs !   op b >op !
   t b BF-ASGN
   post u 0= AND IF
      oPSH OP,  1 oIMM OP2,  op oADD = IF oSUB ELSE oADD THEN OP,
      WBITS i BF-W - oSHL SHIFT,
      WBITS i BF-W - i BF-S IF oSHR ELSE oLSR THEN SHIFT,
   THEN ;

\ L op= R whose L does something (n_opasgn), as c4lc-gen's g:oplower: L's
\ address goes in a two-word temporary, once, and the rest is the plain
\ assignment over *temporary, which already knows every type's load,
\ conversion and store. Unlike STRUCT-PUSH's, this temporary is free
\ again only when the STATEMENT ends -- each statement method puts TCUR
\ back as it found it, which is c4lc's g:stmt -- so two in one statement
\ take two, at the offsets c4lc gives them.
:M GEN n_ltempv {: n -- :}  n >off @ oLEA OP2,  oLI OP, ;M
:M CT  n_ltempv >nty @ ;M
:M CQ  n_ltempv DROP 0 ;M
:M CT  n_opasgn >lhs @ CT ;M
\ c4lc's g:qualof knows neither, so neither does this: a const L is not
\ refused here, as it is not there
:M CQ  n_opasgn DROP 0 ;M
:M GEN n_opasgn {: n | off t d b u -- :}
   n >lhs @ BFI 0< 0= IF
      \ a bit-field: its unit's address in a temporary, and a store
      n >lhs @ S" assignment" WCHECK
      VUNUSED @ TO u  0 VUNUSED !
      n >lhs @ BF-TEMP TO t
      u VUNUSED !
      n_bin 4 CELLS NEW TO b
      t b >lhs !   n >rhs @ >rhs @ b >rhs !   n >rhs @ >op @ b >op !
      t b BF-ASGN EXIT THEN
   2 TCUR +!   TCUR @ TMAX @ MAX TMAX !
   NLOC @ TCUR @ + NEGATE TO off
   off oLEA OP2,  oPSH OP,
   n >lhs @ GEN-ADDR
   oSI OP,
   n_ltempv 3 CELLS NEW TO t   off t >off !   n >lhs @ CT 2 + t >nty !
   t n_deref N1 TO d
   n_bin 4 CELLS NEW TO b
   d b >lhs !   n >rhs @ >rhs @ b >rhs !   n >rhs @ >op @ b >op !
   d b n_asgn N2 GEN ;M
\ the type argument i is passed as: its parameter's, when f says, or its own
: ARG-TYPE ( arg i f -- t ) {: a i f -- t :}
   f IF f y.pt @ IF i f y.nfix @ < IF f y.pt @ i CELLS + @ EXIT THEN THEN THEN
   a CT ;
\ argument i of a call to f (0: through a pointer): pushed, and the words it took
: PUSH-ARG ( arg i f -- w ) {: a i f | t -- w :}
   a i f ARG-TYPE TO t
   t T-STRUCT? IF
      a CT t <> IF ." c4fc: passing the wrong struct in a call" .AT CR ABORT THEN
      a t STRUCT-PUSH EXIT
   THEN
   a GEN  f IF a i f ARGCHECK THEN
   \ an unsigned int for an int parameter: converted as an assignment would
   f IF t t_int = a CT U2I? AND IF 32 SEXT, THEN THEN
   oPSH OP,  1 ;

\ __builtin_alloca (busybox-port.md section 9, O4), as c4lc-gen's
\ g:alloca: n bytes in the frame, rounded up to words, freed by the
\ return. A function that calls it has two more frame words after its
\ locals (parse.f's FUNCTION): S, the frame's bottom so far, which the
\ prologue sets, and T, the words being added. No opcode reads sp, so
\ sp is moved by how much: _ADJ adds the word on top of the stack to
\ sp, in words. The stack must then hold nothing of the expression
\ around the call, so the allocation is code of its own ahead of the
\ statement -- an expression statement, a for's first or third clause,
\ a local's initializer -- and the call itself is just S. One a
\ statement, found through plain expression nodes only (ALLOCA-WALK);
\ not under ?: && || or a comma, where it might not be evaluated, or not
\ first. One there, or a second, is an error where it is compiled.
999 CONSTANT oALCA                      \ its BUILTIN op: never emitted
VARIABLE ALLOCA-S   0 ALLOCA-S !        \ S's LEA offset (0: none); T is S - 1
VARIABLE ALLOCA-READY   0 ALLOCA-READY !
VARIABLE ALLOCA-P                       \ the prologue's LEA of the bottom
VARIABLE FN-ALLOCA   0 FN-ALLOCA !      \ the parser saw a call to it
: ALLOCA-CALL? ( n -- f ) {: n -- f :}
   n >TAG n_call = IF
      n >fn @ y.class @ c_builtin =  n >fn @ y.val @ oALCA =  AND
   ELSE 0 THEN ;
\ the calls to it in n that may go ahead of n, counted in ALLOCA-N, the
\ last in ALLOCA-C: c4lc-gen's g:allocafind
VARIABLE ALLOCA-N   VARIABLE ALLOCA-C
: ALLOCA-WALK ( n -- ) {: n | k -- :}
   n 0= IF EXIT THEN
   n >TAG TO k
   k n_call = IF
      n ALLOCA-CALL? IF 1 ALLOCA-N +!  n ALLOCA-C ! THEN
      n >argn @ 0 ?DO  n >args @ I CELLS + @ RECURSE  LOOP  EXIT THEN
   k n_icall = IF
      n >fn @ RECURSE
      n >argn @ 0 ?DO  n >args @ I CELLS + @ RECURSE  LOOP  EXIT THEN
   k n_asgn = k n_opasgn = OR  k n_bin = OR  k n_index = OR IF
      n >lhs @ RECURSE  n >rhs @ RECURSE  EXIT THEN
   k n_member = IF n >lhs @ RECURSE EXIT THEN
   k n_not = k n_bnot = OR  k n_neg = OR  k n_deref = OR  k n_addr = OR
   k n_preinc = OR  k n_predec = OR  k n_postinc = OR  k n_postdec = OR
   IF n >opnd @ RECURSE EXIT THEN
   k n_cast = IF n >expr @ RECURSE EXIT THEN ;
\ T = (n + W - 1) / W; S = S - T * W; sp down T words (1 - T, less the
\ word _ADJ is given)
: ALLOCA-SEQ ( c -- ) {: c | s t w -- :}
   ALLOCA-S @ 0= IF ." c4fc: __builtin_alloca: no frame words for it" .AT CR ABORT THEN
   c >argn @ 1 <> IF ." c4fc: __builtin_alloca takes one argument" .AT CR ABORT THEN
   ALLOCA-S @ TO s   s 1- TO t   1 CELLS TO w
   t oLEA OP2,  oPSH OP,
   c >args @ @ GEN
   oPSH OP,  w 1- oIMM OP2,  oADD OP,
   oPSH OP,  w oIMM OP2,  oDIV OP,
   oSI OP,
   s oLEA OP2,  oPSH OP,
   s oLEA OP2,  oLI OP,  oPSH OP,
   t oLEA OP2,  oLI OP,  oPSH OP,
   w oIMM OP2,  oMUL OP,  oSUB OP,
   oSI OP,
   1 oIMM OP2,  oPSH OP,
   t oLEA OP2,  oLI OP,  oSUB OP,
   oPSH OP,  o_ADJ OP,
   1 ALLOCA-READY ! ;
\ ahead of statement x, an expression, or a local's initializer: its one
\ allocation
: ALLOCA-PRE ( x -- )
   0 ALLOCA-N !  ALLOCA-WALK  ALLOCA-N @ 1 = IF ALLOCA-C @ ALLOCA-SEQ THEN ;
: ALLOCA-PRE/E ( x -- )  ALLOCA-PRE ;
: ALLOCA-USE ( n -- )
   DROP
   ALLOCA-READY @ 0= IF
      ." c4fc: __builtin_alloca: one a statement, not under ?: && || , or sizeof"
      .AT CR ABORT THEN
   0 ALLOCA-READY !
   ALLOCA-S @ oLEA OP2,  oLI OP, ;

:M GEN n_call {: n | f k i w -- :}
   n ALLOCA-CALL? IF n ALLOCA-USE EXIT THEN
   \ The splice replaces the call entirely -- arguments into the
   \ callee's parameter slots, then its body generated in place. The
   \ value arrives the same way it would have: in A.
   n INL-TRY TO i
   i 0< 0= IF  n i INL-SPLICE  EXIT THEN
   n >fn @ TO f
   n >argn @ TO k   0 TO w
   k 0 ?DO
      n >args @ I CELLS + @  I f PUSH-ARG  w + TO w
   LOOP
   w TO k                                \ words, from here on
   f y.va @ IF
      k f y.nfixw @ - TO k               \ how many were extra
      k oIMM OP2,  oPSH OP,
      VA-MAKE @ 0= IF
         ." c4fc: a variadic call needs __c4cc_make_va -- include stdarg.h"
         .AT CR ABORT THEN
      VA-MAKE @ CALL,
      k 1+ oADJ OP2,
      oPSH OP,
      f CALL,
      f y.nfixw @ 1+ oADJ OP2,
      EXIT
   THEN
   f CALL,
   k ?DUP IF oADJ OP2, THEN ;M

\ A call through an expression (M7b), as c4lc-gen's g:callexpr: the
\ arguments, then what JSR would have pushed -- the return address, an
\ IMM of the code just past the jump -- then the target in A and JMPA.
\ The callee finds the frame a JSR builds.
:M GEN n_icall {: n | k m w -- :}
   n >argn @ TO k   0 TO w
   k 0 ?DO  n >args @ I CELLS + @  I 0 PUSH-ARG  w + TO w  LOOP
   w TO k
   oIMM BR, TO m   oPSH OP,
   n >fn @ GEN   oJMPA OP,
   m >RES
   k ?DUP IF oADJ OP2, THEN ;M

\ goto and labels (M7b), by name and per function, as c4lc-gen's g:ulab.
\ A label's address is -1 until it is placed; a goto that gets there
\ first leaves a branch mark, resolved when the label is placed. Placing
\ a label tells LABEL@ about it, so a function ending on one gets the
\ LEV that c4lc gives it.
32 CONSTANT ULAB-MAX
CREATE ULA ULAB-MAX CELLS ALLOT   CREATE ULU ULAB-MAX CELLS ALLOT
CREATE ULADDR ULAB-MAX CELLS ALLOT
VARIABLE ULN   0 ULN !
256 CONSTANT UFWD-MAX
CREATE UFL UFWD-MAX CELLS ALLOT   CREATE UFM UFWD-MAX CELLS ALLOT
VARIABLE UFN   0 UFN !
: ULAB-RESET ( -- )  0 ULN !  0 UFN ! ;
: ULAB ( a u -- i ) {: a u -- i :}
   ULN @ 0 ?DO
      I CELLS ULU + @ u = IF
         I CELLS ULA + @ a u BYTES= IF I UNLOOP EXIT THEN
      THEN
   LOOP
   ULN @ ULAB-MAX < 0= IF ." c4fc: too many labels in one function" .AT CR ABORT THEN
   a ULN @ CELLS ULA + !  u ULN @ CELLS ULU + !  -1 ULN @ CELLS ULADDR + !
   1 ULN +!  ULN @ 1- ;
: ULAB-CHECK ( -- )
   UFN @ 0 ?DO
      I CELLS UFL + @ CELLS ULADDR + @ 0< IF
         ." c4fc: goto to a label the function does not have: "
         I CELLS UFL + @ DUP CELLS ULA + @ SWAP CELLS ULU + @ TYPE .AT CR ABORT
      THEN
   LOOP ;
:M STMT n_goto {: n | i t -- :}
   n >lname @ n >llen @ ULAB TO i
   i CELLS ULADDR + @ TO t
   t 0< IF
      UFN @ UFWD-MAX < 0= IF ." c4fc: too many gotos in one function" .AT CR ABORT THEN
      oJMP BR,  UFN @ CELLS UFM + !  i UFN @ CELLS UFL + !  1 UFN +!
   ELSE oJMP t BACK, THEN ;M
:M STMT n_labeled {: n | i -- :}
   n >lname @ n >llen @ ULAB TO i
   i CELLS ULADDR + @ 0< 0= IF
      ." c4fc: duplicate label: " n >lname @ n >llen @ TYPE .AT CR ABORT THEN
   CHERE i CELLS ULADDR + !   CHERE LABEL@
   UFN @ 0 ?DO  I CELLS UFL + @ i = IF I CELLS UFM + @ >RES THEN  LOOP
   n >body @ STMT ;M

\ c4lc-gen's g:laddr: a local's address plus OFF -- LEA's own when it is
\ word-aligned, else added to the base
: LADDR, ( base off -- ) {: b o -- :}
   o 1 CELLS 1- AND 0= IF b o 1 CELLS / + oLEA OP2, EXIT THEN
   b oLEA OP2,  oPSH OP,  o oIMM OP2,  oADD OP, ;
\ N bytes from OFF zeroed (c4lc-gen's g:lmset)
: LMSET, ( base off n -- ) {: b o n -- :}
   b o LADDR,  oPSH OP,  0 oIMM OP2,  oPSH OP,  n oIMM OP2,  oPSH OP,
   oMSET OP,  3 oADJ OP2, ;

\ A local's constants as a template (c4lc-array-init), c4lc-gen's
\ g:ltemplate word for word. A record is parse.f's LREC, (offset type
\ node value). With LTMPL stores or more, the constants -- a number, or a
\ string's address for a pointer -- are written into the data, up to
\ the last nonzero one (or the end, when no more than LTAIL words are
\ left), and copied into the local with MCPY; the rest is zeroed with
\ MSET, and only what is no constant is stored after. Records that go
\ back, or a template over four words a constant, keep the stores.
8 CONSTANT LTMPL   8 CONSTANT LTAIL
: LR-CONST? ( r -- f ) {: r | e -- f :}
   r 2 CELLS + @ TO e
   e 0= IF -1 EXIT THEN
   e @ n_str = IF r CELL+ @ T-PTR? EXIT THEN
   0 ;
: LR-W ( r -- n )  CELL+ @ T-SIZE ;
\ a store's weight (c4lc-gen's g:lweight): a word 1, a byte 2, 16 bits 4
: LWEIGHT ( w -- n )  DUP 1 = IF DROP 2 EXIT THEN  2 = IF 4 ELSE 1 THEN ;
\ what the constants weigh, or -1 when the records do not ascend
: LR-SCAN ( v -- n ) {: v | at n r -- n :}
   0 TO at  0 TO n
   v V# 0 ?DO
      I v V@ TO r
      n 0< 0= IF
         r @ at < IF -1 TO n ELSE
            r @ r LR-W + TO at
            r LR-CONST? IF n r LR-W LWEIGHT + TO n THEN
         THEN
      THEN
   LOOP n ;
: LR-NZ? ( r -- f ) {: r -- f :}
   r LR-CONST? 0= IF 0 EXIT THEN
   r 2 CELLS + @ IF -1 EXIT THEN
   r 3 CELLS + @ 0<> ;
: LR-STR? ( r -- f )  DUP LR-NZ? SWAP 2 CELLS + @ 0<> AND ;
\ c4lc-gen's g:iput, into region 2
: D-PUT ( v ty off -- ) {: v t o -- :}
   t T-BYTE? IF v 255 AND DATA @ o + C! EXIT THEN
   t T-HALF? IF v 255 AND DATA @ o + C!  v 8 RSHIFT 255 AND DATA @ o + 1+ C! EXIT THEN
   v DATA @ o + ! ;
\ where the template ends: past the last nonzero constant
: LR-END ( v -- l ) {: v | l r -- l :}
   0 TO l
   v V# 0 ?DO  I v V@ TO r  r LR-NZ? IF r @ r LR-W + TO l THEN  LOOP  l ;
\ N constants make a template, unless it would be sparse
: LTMPL? ( n v -- f )  OVER LTMPL < IF 2DROP 0 EXIT THEN  LR-END SWAP 4 * CELLS > 0= ;
: LTEMPLATE ( base nbytes v -- ) {: b nb v | l at r ss j -- :}
   v LR-END TO l
   l IF  nb l - LTAIL CELLS > 0= IF nb TO l THEN  THEN   \ a short zero tail is copied too
   l IF
      16 NEW-VEC TO ss                  \ the strings first, in order
      v V# 0 ?DO
         I v V@ TO r
         r LR-STR? IF  r 2 CELLS + @ DUP >off @ SWAP >slen @ D-STR, ss V, THEN
      LOOP
      D-ALIGN  l D-ALLOT TO at
      0 TO j
      v V# 0 ?DO
         I v V@ TO r
         r LR-STR? IF
            at r @ +  j ss V@  3 -4 (TABPAT)  j 1+ TO j
         ELSE r LR-NZ? IF  r 3 CELLS + @  r CELL+ @  at r @ +  D-PUT  THEN THEN
      LOOP
      b oLEA OP2,  oPSH OP,  at IMMD,  oPSH OP,  l oIMM OP2,  oPSH OP,
      oMCPY OP,  3 oADJ OP2,
   THEN
   l nb < IF b l nb l - LMSET, THEN ;

\ A scalar takes SI even when it is a char, which is what c4cc did and
\ what c4lc kept; an array is stored element by element, the elements
\ past the initialiser list zeroed -- or, with LTMPL stores or more,
\ from a template (c4lc-gen's g:linitarr).
: LIBYTE, ( off idx v -- ) {: off i v -- :}
   off oLEA OP2,  oPSH OP,  i oIMM OP2,  oADD OP,  oPSH OP,
   v oIMM OP2,  oSC OP, ;
: LINIT-TMPL ( n -- ) {: n | et st v r -- :}
   n >isym @ y.ct @ T-DEREF TO et
   n >ibyte @ 1 = IF 1 ELSE n >ibyte @ 2 = IF 2 ELSE 1 CELLS THEN THEN TO st
   16 NEW-VEC TO v
   n >ivn @ 0 ?DO
      4 CELLS ALLOT: TO r
      I st * r !  et r CELL+ !  0 r 2 CELLS + !  I CELLS n >ivals @ + @ r 3 CELLS + !
      r v V,
   LOOP
   n >isym @ y.val @  n >icount @ st *  v LTEMPLATE ;
:M STMT n_linit {: n | y off v c s val -- :}
   n >isym @ TO y   y y.val @ TO off
   n >icount @ TO s
   s 0< IF
      y DS-SYM? IF                         \ -O: nothing reads it (tree.f's DS-NOTE)
         TCUR @  n >expr @ ALLOCA-PRE/E  n >expr @ EFFECT  TCUR !  EXIT THEN
      TCUR @                               \ (n_opasgn's temporaries: see there)
      n >expr @ ALLOCA-PRE/E
      off oLEA OP2,  oPSH OP,  n >expr @ GEN
      \ an int from an unsigned int, as an assignment has it (U2I?)
      y y.ct @ t_int = n >expr @ CT U2I? AND IF 32 SEXT, THEN
      y y.ct @ T-PTR? IF
         y y.q @  n >expr @ CQ  DROPPED? IF S" initialization" QWARN THEN THEN
      oSI OP,  TCUR !  EXIT THEN
   n >ivals @ TO v   n >ivn @ TO c
   s  n >ibyte @ 2 = IF 4 * ELSE n >ibyte @ 1 = IF 2* THEN THEN  LTMPL < 0=
   y y.ct @ T-DEREF T-STRUCT? 0= AND IF  n LINIT-TMPL EXIT THEN
   s 0 ?DO
      I c < IF I CELLS v + @ ELSE 0 THEN TO val
      n >ibyte @ 1 = IF
         off I val LIBYTE,
      ELSE n >ibyte @ 2 = IF               \ a 16-bit element: two bytes, low first
         off I 2* val 255 AND LIBYTE,
         off I 2* 1+ val 8 RSHIFT 255 AND LIBYTE,
      ELSE
         off I + oLEA OP2,  oPSH OP,  val oIMM OP2,  oSI OP,
      THEN THEN
   LOOP ;M

\ c4lc-gen's g:localaggr: MSET zeroes the object, then each value goes to
\ its offset (LADDR,) -- or, with LTMPL constants or more, they come from
\ a template and only the rest are stored
\ does a local's list hold a bit-field (a record of type -(m+1))?
: LR-BF? ( v -- f ) {: v -- f :}
   v V# 0 ?DO  I v V@ CELL+ @ 0< IF -1 UNLOOP EXIT THEN  LOOP 0 ;
:M STMT n_lagg {: n | b v r e t i -- :}
   TCUR @
   n >lsym @ y.val @ TO b
   n >lrecs @ TO v
   \ bit-fields share their units' offsets: no template for them
   v LR-BF? IF 0 ELSE v LR-SCAN v LTMPL? THEN TO t
   t IF b n >lbytes @ v LTEMPLATE ELSE b 0 n >lbytes @ LMSET, THEN
   v V# 0 ?DO
      I v V@ TO r
      r CELL+ @ 0< IF
         \ a bit-field: its store, as c4lc-gen's g:lbits/e
         r CELL+ @ NEGATE 1- TO i
         b r @ LADDR,  oPSH OP,  i BF-CLEAR,  oPSH OP,
         r 2 CELLS + @ TO e
         e IF e GEN  i e CT ELSE r 3 CELLS + @ oIMM OP2,  i t_int THEN
         i CELLS MB-TYPE + @ BF-BITS,
         oOR OP,  i BF-STORE,
      ELSE
      t r LR-CONST? AND 0= IF
      b r @ LADDR,  oPSH OP,
      r 2 CELLS + @ TO e
      e IF
         e GEN
         e CT T-STRUCT? IF ." c4fc: a struct value in an initializer is not supported" .AT CR ABORT THEN
      ELSE r 3 CELLS + @ oIMM OP2, THEN
      r CELL+ @ STORE,
      THEN
      THEN
   LOOP
   TCUR ! ;M

\ Every statement that evaluates an expression puts TCUR back as it found
\ it, after the statements inside it have: an n_opasgn's temporary lives
\ to the end of its statement (c4lc-gen's g:stmt).
:M STMT n_expst  TCUR @ SWAP  >expr @ DUP ALLOCA-PRE EFFECT  TCUR ! ;M
\ Inside a spliced body there is no frame to leave, so a return is a
\ jump to the end of the splice rather than a LEV. The value is already
\ in A either way, which is the whole reason this needs no rewriting of
\ the tree -- see inline.f.
:M STMT n_ret {: n | e -- :}
   TCUR @
   n >expr @ TO e
   e IF
      e GEN
      e CT RETT @ SCONV,
      RETT @ T-PTR? IF RETQ @ e CQ DROPPED? IF S" return" QWARN THEN THEN
   THEN
   INLRET @ IF oJMP BR, INLM, ELSE oLEV OP, THEN
   TCUR ! ;M
:M STMT n_blk {: n -- :}
   n >len @ 0 ?DO n >list @ I CELLS + @ STMT LOOP ;M

\ -- unary --------------------------------------------------------------
\ Each is what c4 emits, and each is worth reading once: ! is a compare
\ against zero, ~ is an XOR with -1, and unary minus is a multiply by -1
\ with the -1 pushed FIRST, because C4's MUL takes its left operand off
\ the stack.

:M GEN n_not   >opnd @ TGEN  oPSH OP,  0 oIMM OP2,  oEQ  OP, ;M
\ an unsigned operand stays unsigned, and a 64-bit host's uint is cut
\ back into its 32 bits
: UNCUT, ( n -- )  >opnd @ CT T-UNRES t_uint = W64? AND IF M32 MASK, THEN ;
:M GEN n_bnot {: n -- :}  n >opnd @ GEN  oPSH OP, -1 oIMM OP2,  oXOR OP,  n UNCUT, ;M
:M GEN n_neg  {: n -- :}  -1 oIMM OP2, oPSH OP,  n >opnd @ GEN  oMUL OP,  n UNCUT, ;M

\ A pointer's VALUE is the address it points at, so dereferencing for an
\ address is the operand's value and nothing else.
:M GEN-ADDR n_deref  >opnd @ GEN ;M
:M GEN      n_deref {: n -- :}
   n >opnd @ GEN  n >opnd @ CT 2 -  DUP T-ROW? IF DROP ELSE LOAD, THEN ;M
:M GEN      n_addr   >opnd @ GEN-ADDR ;M

:M CT n_not   DROP t_int ;M
:M CT n_bnot  >opnd @ CT T-UNRES ;M
:M CT n_neg   >opnd @ CT T-UNRES ;M
:M CT n_addr  >opnd @ CT 2 + ;M
:M CT n_deref >opnd @ CT 2 - DECAY ;M
:M CQ n_not   DROP 0 ;M
:M CQ n_bnot  DROP 0 ;M
:M CQ n_neg   DROP 0 ;M
:M CQ n_addr  >opnd @ CQ 2 LSHIFT ;M
:M CQ n_deref >opnd @ CQ 2 RSHIFT ;M

\ ++ and -- reuse one address for both the load and the store, which is
\ why the sequence is LEA, PSH, LI rather than LEA, LI, PSH. The postfix
\ forms undo the change on the RESULT afterwards, which is exactly how
\ c4 gets the old value without a temporary.
\ The post forms store the new value unconverted and take the step back
\ off it: converting first would lose the carry the undo needs, and the
\ loads convert anyway. A 64-bit host's uint converts to itself, so its
\ pre form's value, when wanted, is cut to 32 bits after the store, as
\ an unsigned char's is cut to 8: ++x of 0xFFFFFFFF is 0, not 2^32.
: INCDEC, ( node op post -- ) {: n op post | t u -- :}
   VUNUSED @ TO u  0 VUNUSED !
   n >opnd @ CT TO t
   n >opnd @ GEN-ADDR
   n >opnd @ op oADD = IF S" increment" ELSE S" decrement" THEN WCHECK
   n >opnd @ STL? 0= IF oPSH OP, THEN
   t LOAD,
   oPSH OP,  t STEP-OF oIMM OP2,  op OP,
   post 0= IF t T-PROMOTE t SCONV, THEN
   n >opnd @ STL? IF n >opnd @ STL, ELSE t STORE, THEN
   post 0=  u 0= AND  t t_uchar = AND IF 255 MASK, THEN
   post 0=  u 0= AND  t t_uint = AND  W64? AND IF M32 MASK, THEN ;
\ a local, wanted: the value is on the stack through the store, and POPA has it back
: POST-LOCAL, ( node op -- ) {: n op | t -- :}
   n >opnd @ CT TO t
   n >opnd @ GEN-ADDR
   n >opnd @ op oADD = IF S" increment" ELSE S" decrement" THEN WCHECK
   t LOAD,
   oPSH OP,  oPSH OP,  t STEP-OF oIMM OP2,  op OP,
   n >opnd @ STL,
   oPOPA OP, ;
:M GEN n_preinc {: n -- :}
   n >opnd @ BFI 0< 0= IF n oADD 0 BF-INCDEC, EXIT THEN  n oADD 0 INCDEC, ;M
:M GEN n_predec {: n -- :}
   n >opnd @ BFI 0< 0= IF n oSUB 0 BF-INCDEC, EXIT THEN  n oSUB 0 INCDEC, ;M
:M GEN n_postinc {: n | u -- :}
   n >opnd @ BFI 0< 0= IF n oADD 1 BF-INCDEC, EXIT THEN
   VUNUSED @ TO u  0 VUNUSED !
   u 0= IF n >opnd @ STL? IF n oADD POST-LOCAL, EXIT THEN THEN
   n oADD 1 INCDEC,
   u IF EXIT THEN
   oPSH OP, n >opnd @ CT STEP-OF oIMM OP2, oSUB OP,
   n >opnd @ CT t_uchar = IF 255 MASK, THEN ;M
:M GEN n_postdec {: n | u -- :}
   n >opnd @ BFI 0< 0= IF n oSUB 1 BF-INCDEC, EXIT THEN
   VUNUSED @ TO u  0 VUNUSED !
   u 0= IF n >opnd @ STL? IF n oSUB POST-LOCAL, EXIT THEN THEN
   n oSUB 1 INCDEC,
   u IF EXIT THEN
   oPSH OP, n >opnd @ CT STEP-OF oIMM OP2, oADD OP,
   n >opnd @ CT t_uchar = IF 255 MASK, THEN ;M
:M CT n_preinc   >opnd @ CT ;M
:M CT n_predec   >opnd @ CT ;M
:M CT n_postinc  >opnd @ CT ;M
:M CT n_postdec  >opnd @ CT ;M
:M CQ n_preinc   >opnd @ CQ ;M
:M CQ n_predec   >opnd @ CQ ;M
:M CQ n_postinc  >opnd @ CQ ;M
:M CQ n_postdec  >opnd @ CQ ;M

\ -- a tested value still in A (c4lc-gen's g:reuse, c4lc-design 14.33) --
\ BZ leaves A as it was, so where the code after a test that falls
\ through reads the tested lvalue again before anything is emitted --
\ `p ? p->x : 0`, `p && p->x`, `if (p) return *p;` -- the value is
\ already there. The test marks it (RU-MARK), the branch arms it
\ (RU-ARM) and GEN takes it (RU-HOOK) for a node equal to the tested
\ one while neither CN nor NLAB has moved: no code, no place to arrive
\ from elsewhere. Only a read of a non-volatile object: a variable, *,
\ a member and [] of such, subscripts a number or such a variable, never
\ a struct or a row. A volatile is read again, as C asks.
VARIABLE RU-X   0 RU-X !                  \ the armed node, or 0
VARIABLE RU-CN   VARIABLE RU-LB
VARIABLE RU-TAKEN   0 RU-TAKEN !
: RU-NV? ( n -- f )  CQ DROP-VBITS AND 0= ;
: RU-VAR? ( n -- f )  >TAG DUP n_var = SWAP n_gvar = OR ;
: RU-PURE? ( n -- f ) {: n | k c -- f :}
   n >TAG TO k
   n RU-VAR? IF
      n >sym @ y.class @ TO c
      c c_loc = c c_glo = OR c c_extg = OR 0= IF 0 EXIT THEN
      n RU-NV? EXIT THEN
   k n_deref = IF n >opnd @ RECURSE 0= IF 0 EXIT THEN  n RU-NV? EXIT THEN
   k n_member = IF
      n >lhs @ DUP >TAG n_addr = IF >opnd @ THEN
      RECURSE 0= IF 0 EXIT THEN  n RU-NV? EXIT THEN
   k n_index = IF
      n >lhs @ RECURSE 0= IF 0 EXIT THEN
      n >rhs @ NUM? 0= IF
         n >rhs @ RU-VAR? 0= IF 0 EXIT THEN
         n >rhs @ RECURSE 0= IF 0 EXIT THEN THEN
      n RU-NV? EXIT THEN
   0 ;
\ ... whose value is an address, not a load: a struct or a row
: RU-AGG? ( n -- f ) {: n | k -- f :}
   n >TAG TO k
   n RU-VAR? IF n >sym @ y.ct @ T-AGG? EXIT THEN
   k n_deref = IF n >opnd @ CT 2 - T-AGG? EXIT THEN
   k n_member = IF n >magg @ IF -1 EXIT THEN  n >mtype @ T-AGG? EXIT THEN
   k n_index = IF n >lhs @ CT T-DEREF T-AGG? EXIT THEN
   -1 ;
: NODE= ( a b -- f ) {: a b | k -- f :}
   a >TAG b >TAG <> IF 0 EXIT THEN
   a >TAG TO k
   a RU-VAR? IF a >sym @ b >sym @ = EXIT THEN
   k n_num = IF a >val @ b >val @ =  a >nty @ b >nty @ = AND EXIT THEN
   k n_deref = k n_addr = OR IF a >opnd @ b >opnd @ RECURSE EXIT THEN
   k n_member = IF
      a >moff @ b >moff @ <> IF 0 EXIT THEN   a >mtype @ b >mtype @ <> IF 0 EXIT THEN
      a >magg @ b >magg @ <> IF 0 EXIT THEN   a >mq @ b >mq @ <> IF 0 EXIT THEN
      a >masz @ b >masz @ <> IF 0 EXIT THEN   a >mbit @ b >mbit @ <> IF 0 EXIT THEN
      a >lhs @ b >lhs @ RECURSE EXIT THEN
   k n_index = IF
      a >lhs @ b >lhs @ RECURSE 0= IF 0 EXIT THEN
      a >rhs @ b >rhs @ RECURSE EXIT THEN
   0 ;
: RU-OFF ( -- )  0 RU-X !  0 'GEN-HOOK ! ;
: RU-HOOK ( n -- f ) {: n -- f :}
   CN @ RU-CN @ <>  NLAB @ RU-LB @ <> OR IF RU-OFF 0 EXIT THEN
   n RU-X @ NODE= IF RU-OFF  1 RU-TAKEN +!  -1 EXIT THEN
   0 ;
\ just after the test is generated: the node, or 0 when it is no such read
: RU-MARK ( x -- x|0 ) {: x -- x|0 :}
   x RU-PURE? 0= IF 0 EXIT THEN
   x RU-AGG? IF 0 EXIT THEN
   x ;
\ just after the branch
: RU-ARM ( x|0 -- ) {: x -- :}
   x 0= IF RU-OFF EXIT THEN
   x RU-X !  CN @ RU-CN !  NLAB @ RU-LB !  ['] RU-HOOK 'GEN-HOOK ! ;

\ -- short-circuit and the conditional ---------------------------------

\ && and || (c4lc-design 14.42): C's are 1 or 0. c4's, BZ or BNZ over
\ the right operand, leave the deciding operand's value, which a test
\ needs and no more. Where the value is used, an operand that may be
\ neither is made 1 or 0 (NORMB,: PSH, IMM 0, NE); where it is only
\ tested -- TGEN's node (an if's, a loop's, ?:'s, !'s) or a statement's
\ or a comma's that goes nowhere (EFFECT) -- the code is c4's still.
\ 1 && b and 0 || b, kept by tree.f, are b's truth (KNUM?).
: NORMB, ( n -- )  BOOLV? 0= IF oPSH OP,  0 oIMM OP2,  oNE OP,  RU-OFF THEN ;
: KNUM? ( n nz -- f ) {: n nz -- f :}
   n NUM? 0= IF 0 EXIT THEN  n >val @ 0<> nz = ;
\ 1 && x or 0 || x as a test is x, and leaves x's value in A (RU-MARK)
: KNUMCORE ( n -- n' ) {: n -- n' :}
   n >TAG n_land = IF n >lhs @ -1 KNUM? IF n >rhs @ RECURSE EXIT THEN THEN
   n >TAG n_lor = IF n >lhs @ 0 KNUM? IF n >rhs @ RECURSE EXIT THEN THEN
   n ;
:M GEN n_lor {: n | m t -- :}
   n TRUTHOF @ = TO t   0 TRUTHOF !
   n >lhs @ 0 KNUM? IF
      n >rhs @ TGEN   t 0= IF n >rhs @ NORMB, RU-OFF THEN  EXIT THEN
   n >lhs @ TGEN   t 0= IF n >lhs @ NORMB, THEN
   oBNZ BR, TO m   n >rhs @ TGEN   t 0= IF n >rhs @ NORMB, THEN   m >RES ;M
:M GEN n_land {: n | m x t -- :}
   n TRUTHOF @ = TO t   0 TRUTHOF !
   n >lhs @ -1 KNUM? IF
      n >rhs @ TGEN   t 0= IF n >rhs @ NORMB, RU-OFF THEN  EXIT THEN
   n >lhs @ TGEN   n >lhs @ KNUMCORE RU-MARK TO x   oBZ  BR, TO m   x RU-ARM
   n >rhs @ TGEN   t 0= IF n >rhs @ NORMB, THEN   RU-OFF   m >RES ;M
\ c4's ?: has its else-arm's type; with an unsigned arm in it both arms
\ convert to the usual arithmetic type instead, as C says.
: CONDU? ( n -- f )  DUP >body @ CT SWAP >else @ CT T-UNSBIN? ;
: CONDT ( n -- t )   DUP >body @ CT SWAP >else @ CT T-UAC ;
:M GEN n_cond {: n | m1 m2 x -- :}
   n >cond @ TGEN   n >cond @ RU-MARK TO x   oBZ BR, TO m1   x RU-ARM
   n >body @ GEN   RU-OFF
   n CONDU? IF n >body @ CT n CONDT CONVERT, THEN
   oJMP BR, TO m2
   m1 >RES
   n >else @ GEN
   n CONDU? IF n >else @ CT n CONDT CONVERT, THEN
   m2 >RES ;M
:M CT n_lor  DROP t_int ;M
:M CT n_land DROP t_int ;M
:M CT n_cond {: n -- t :}
   n >body @ CT n >else @ CT T-LONGBIN? IF n CONDT EXIT THEN
   n CONDU? IF n CONDT ELSE n >else @ CT THEN ;M
:M CQ n_lor  DROP 0 ;M
:M CQ n_land DROP 0 ;M
:M CQ n_cond {: n -- q :}  n >body @ CQ  n >else @ CQ  OR ;M

\ -- statements ---------------------------------------------------------
\ break and continue are forward branches recorded on two stacks and
\ resolved when the loop that owns them closes. continue is forward even
\ in a while loop, where its target is behind it -- a mark is a hole to
\ fill, and filling it with an address already known is the same work.

1024 CONSTANT MMAX
CREATE BRKM MMAX CELLS ALLOT   VARIABLE BRKN   0 BRKN !
CREATE CNTM MMAX CELLS ALLOT   VARIABLE CNTN   0 CNTN !
: BRK, ( -- )  oJMP BR, BRKM BRKN @ CELLS + !  1 BRKN +! ;
: CNT, ( -- )  oJMP BR, CNTM CNTN @ CELLS + !  1 CNTN +! ;
: RESOLVE-LOOP ( brkbase cntbase brktarget cnttarget -- ) {: bb cb bt ct -- :}
   BRKN @ bb ?DO BRKM I CELLS + @ bt RESTO LOOP   bb BRKN !
   CNTN @ cb ?DO CNTM I CELLS + @ ct RESTO LOOP   cb CNTN ! ;

:M STMT n_break  DROP BRK, ;M
:M STMT n_cont   DROP CNT, ;M
:M STMT n_empty  DROP ;M

:M STMT n_if {: n | m1 m2 x -- :}
   TCUR @
   n >cond @ TGEN   n >cond @ RU-MARK TO x   oBZ BR, TO m1   x RU-ARM
   n >body @ STMT   RU-OFF
   n >else @ IF
      oJMP BR, TO m2   m1 >RES   n >else @ STMT   m2 >RES
   ELSE
      m1 >RES
   THEN
   TCUR ! ;M

\ -O: a loop's condition that is a plain int constant is not tested, as
\ c4lc's gen does (g:kint?): do ... while (K) runs its body whatever K
\ is, and while (K) or for (;K;) with K not 0 test nothing.
: KINT? ( n -- f )
   OPTIMIZE @ IF DUP NUM? IF >nty @ t_int = EXIT THEN THEN DROP 0 ;
: KTRUE? ( n -- f )  DUP KINT? IF >val @ 0<> ELSE DROP 0 THEN ;

:M STMT n_while {: n | top m bb cb -- :}
   TCUR @
   BRKN @ TO bb   CNTN @ TO cb
   CHERE TO top   LABEL-MARK
   -1 TO m
   n >cond @ DUP KTRUE? IF DROP ELSE
      DUP TGEN  RU-MARK  oBZ BR, TO m  RU-ARM THEN
   n >body @ STMT   RU-OFF
   oJMP top BACK,
   m 0< 0= IF m >RES THEN
   bb cb CHERE top RESOLVE-LOOP
   TCUR ! ;M

:M STMT n_do {: n | top m bb cb cont -- :}
   TCUR @
   BRKN @ TO bb   CNTN @ TO cb
   CHERE TO top   LABEL-MARK
   n >body @ STMT
   CHERE TO cont   LABEL-MARK
   n >cond @ DUP KINT? IF
      >val @ IF oJMP top BACK, THEN
   ELSE TGEN  oBNZ top BACK, THEN
   bb cb CHERE cont RESOLVE-LOOP
   TCUR ! ;M

\ continue in a for loop goes to the STEP, not to the condition, and the
\ step is emitted after the body -- so it is a genuine forward branch.
:M STMT n_for {: n | top m bb cb cont -- :}
   TCUR @
   BRKN @ TO bb   CNTN @ TO cb
   n >init @ ?DUP IF DUP ALLOCA-PRE EFFECT THEN
   CHERE TO top   LABEL-MARK
   -1 TO m                              \ patch 0 is a real patch index
   n >cond @ ?DUP IF DUP KTRUE? IF DROP ELSE
      DUP TGEN  RU-MARK  oBZ BR, TO m  RU-ARM THEN THEN
   n >body @ STMT   RU-OFF
   CHERE TO cont   LABEL-MARK
   n >step @ ?DUP IF DUP ALLOCA-PRE EFFECT THEN
   oJMP top BACK,
   m 0< 0= IF m >RES THEN
   bb cb CHERE cont RESOLVE-LOOP
   TCUR ! ;M

\ -- switch -------------------------------------------------------------
\ A jump table, not a chain of compares, because that is what c4lc emits:
\
\    <expr>                     JMP dispatch
\    <case bodies, each labelled where it starts>
\    JMP end                    -- the fall-out of the last case
\  dispatch:
\    PSH IMM lo SUB             -- index = value - lowest case
\    PSH PSH PSH                -- three copies: two compares and the index
\    IMM hi-lo GT  BNZ oob1
\    IMM 0     LT  BNZ oob2
\    IMM 8 MUL PSH IMM table ADD LI JMPA
\  oob1: ADJ 2 JMP default      -- each path drops what its compare left
\  oob2: ADJ 1 JMP default
\  end:
\
\ Entries with no case of their own hold the default target, which is the
\ end when there is no default at all.

BEGIN-STRUCTURE SWC
   FIELD: w.tab  FIELD: w.lo  FIELD: w.hi  FIELD: w.def  FIELD: w.ent
   FIELD: w.cv   FIELD: w.ca
END-STRUCTURE
VARIABLE CURSW   0 CURSW !

\ A switch whose cases are 4096 or more apart -- or so far apart that the
\ difference wraps -- is a chain of compares instead (docs/ports-
\ feasibility.md §8, step 2), c4lc-gen's g:swchain. a holds the value
\ XORed with the case at hand, zero when it matches, so nothing is pushed
\ that a branch would have to drop:
\
\    PSH IMM c1      XOR BZ case1
\    PSH IMM c1^c2   XOR BZ case2
\    ...
\    JMP default     -- or the end
\
\ w.cv and w.ca hold its cases' values and addresses, in the order written.
4096 CONSTANT SWRANGE

:M STMT n_case {: n | w i -- :}
   CURSW @ TO w   LABEL-MARK
   w 0= IF ." c4fc: case outside a switch" .AT CR ABORT THEN
   w w.cv @ IF
      n >val @ w w.cv @ V,   CHERE w w.ca @ V,
   ELSE
      n >val @ w w.lo @ - TO i
      i 0< i w w.hi @ w w.lo @ - > OR IF
         ." c4fc: case " n >val @ .N ." is outside its switch's range " .AT CR ABORT THEN
      CHERE  w w.ent @  i CELLS +  !
   THEN ;M
:M STMT n_default {: n | w -- :}
   CURSW @ TO w   LABEL-MARK
   w 0= IF ." c4fc: default outside a switch" .AT CR ABORT THEN
   CHERE w w.def ! ;M

:M STMT n_switch {: n | w save m e bb m1 m2 m3 m4 end def k sp prev -- :}
   TCUR @
   CURSW @ TO save
   SWC ALLOT: TO w
   n >lo @ w w.lo !  n >hi @ w w.hi !  -1 w w.def !  0 w w.cv !
   n >hi @ n >lo @ - TO k
   k 0<  k SWRANGE >= OR TO sp
   sp IF
      VEC ALLOT: w w.cv !   w w.cv @ 16 VEC-INIT
      VEC ALLOT: w w.ca !   w w.ca @ 16 VEC-INIT
   ELSE
      k 1+ TO k
      k CELLS ALLOT: w w.ent !
      k 0 ?DO -1 w w.ent @ I CELLS + ! LOOP
   THEN
   w CURSW !
   BRKN @ TO bb
   n >cond @ GEN
   oJMP BR, TO m
   n >body @ STMT
   oJMP BR, TO e                        \ the last case falls out here
   m >RES
   sp IF
      0 TO prev
      w w.cv @ V# 0 ?DO
         oPSH OP,   I w w.cv @ V@ prev XOR oIMM OP2,   oXOR OP,
         oBZ  I w w.ca @ V@  BACK,
         I w w.cv @ V@ TO prev
      LOOP
      w w.def @ 0< IF oJMP BR, TO m3 ELSE oJMP w w.def @ BACK, THEN
      CHERE TO end
      e >RES
      w w.def @ 0< IF m3 end RESTO THEN
   ELSE
   \ The table is allocated HERE, after the body and before the dispatch
   \ code, which is where c4lc puts it: a string literal inside the
   \ switch gets the lower address.
   D-ALIGN  k CELLS D-ALLOT w w.tab !
   \ Subtracting the lowest case is skipped when it is zero -- four
   \ words c4lc does not spend, and a difference invisible until a
   \ switch happens to start at case 0.
   n >lo @ ?DUP IF oPSH OP, oIMM OP2, oSUB OP, THEN
   oPSH OP,  oPSH OP,  oPSH OP,
   k 1- oIMM OP2,  oGT OP,   oBNZ BR, TO m1
   0 oIMM OP2,     oLT OP,   oBNZ BR, TO m2
   1 CELLS oIMM OP2,  oMUL OP,
   oPSH OP,  w w.tab @ IMMD,  oADD OP,
   oLI OP,   oJMPA OP,
   m1 >RES  2 oADJ OP2,  oJMP BR, TO m3
   m2 >RES  1 oADJ OP2,  oJMP BR, TO m4
   CHERE TO end
   e >RES
   w w.def @ 0< IF end ELSE w w.def @ THEN TO def
   m3 def RESTO   m4 def RESTO
   k 0 ?DO
      w w.tab @ I CELLS +
      w w.ent @ I CELLS + @ DUP 0< IF DROP def THEN
      TABPAT,
   LOOP
   THEN
   BRKN @ bb ?DO BRKM I CELLS + @ end RESTO LOOP   bb BRKN !
   save CURSW !
   TCUR ! ;M
