\ c4fc.f -- the driver.

\ c4cc's library table plus c4's intrinsics, in c4lc's order. Every one
\ compiles to its opcode where the call would be, so `read(fd, b, n)` is
\ three pushes and one instruction.
: BUILTIN ( a u op -- )  c_builtin SWAP t_int 0 0 ST, ;
\ -fno-builtin: the library names are ordinary identifiers, so a C
\ library can define them (c4lc's gen:nobuiltin). The machine's own
\ primitives, from install_trap_handler on, stay builtins.
VARIABLE NOBUILTIN   0 NOBUILTIN !
: -fno-builtin ( -- )  1 NOBUILTIN ! ;
: LIBC-BUILTINS
   S" open"   oOPEN BUILTIN   S" read"    oREAD BUILTIN
   S" close"  oCLOS BUILTIN   S" printf"  oPRTF BUILTIN
   S" malloc" oMALC BUILTIN   S" free"    oFREE BUILTIN
   S" memset" oMSET BUILTIN   S" memcmp"  oMCMP BUILTIN
   S" exit"   oEXIT BUILTIN   S" putchar" oPUTC BUILTIN
   S" puts"   oPUTS BUILTIN   S" realloc" oRALC BUILTIN
   S" memcpy" oMCPY BUILTIN   S" stacktrace" oSTRC BUILTIN ;
: BUILTINS
   NOBUILTIN @ 0= IF LIBC-BUILTINS THEN
   S" install_trap_handler" oITH BUILTIN
   S" __opcode" o_OPC BUILTIN  S" __builtin" o_BLT BUILTIN
   S" __c4_trap" o_TRP BUILTIN S" __c4_opcode" oOPCD BUILTIN
   S" __c4_jmp" o_JMP BUILTIN  S" __c4_adjust" o_ADJ BUILTIN
   S" __c4_configure" oC4CF BUILTIN  S" __c4_cycles" oC4CY BUILTIN
   S" __time" oTIME BUILTIN    S" __c4_signal" oSIGH BUILTIN
   S" __c4_sigint" oSIGI BUILTIN     S" __c4_usleep" oUSLP BUILTIN
   S" __c4_info" oINFO BUILTIN S" __c4_ops_list" oOPSL BUILTIN
   S" __c4_invoke" oC4IV BUILTIN     S" __c4_float" oFLT BUILTIN
   S" __c4_fpu" oFPU BUILTIN
   S" __c4_cpu_id" oCPUI BUILTIN     S" __c4_cpu_count" oCPUN BUILTIN
   S" __c4_cpu_start" oCPUS BUILTIN  S" __c4_cpu_halt" oCPUH BUILTIN
   S" __c4_cas" oCAS BUILTIN   S" __c4_xchg" oXCHG BUILTIN
   S" __c4_fadd" oFADD BUILTIN S" __c4_wait" oCWAI BUILTIN
   S" __c4_wake" oCWAK BUILTIN S" __c4_ipi" oIPI BUILTIN
   S" __c4_termraw" oTRAW BUILTIN
   S" __builtin_alloca" oALCA BUILTIN ;  \ no opcode: gen.f's ALLOCA-SEQ

\ The arena has to exist before -I and -D can be recorded, so the setup
\ is its own word and C4FC falls back to it -- which keeps the bare
\ `S" f.c" C4FC` that every spike test uses working unchanged.
\ -P is c4lc's flag and c4lc's default: without it the LEXER skips '#'
\ lines, which is what a source that has already been through gcc -E
\ needs. With it c4fc does the job itself. Keeping the default the same
\ as the oracle's is what lets every F2-F8 differential stay a straight
\ byte comparison.
VARIABLE PREPROCESS   0 PREPROCESS !
: -P ( -- )  1 PREPROCESS ! ;
VARIABLE C4FC-READY   0 C4FC-READY !
: C4FC-INIT ( -- )  262144 ARENA-INIT  PP-RESET  1 C4FC-READY ! ;
: -I ( a u -- )  PP-PATH ;
: -D ( a u -- )  PP-DEFINE ;
\ -U NAME: not defined, though a builtin or a -D before it defined it
: -U ( a u -- )  MAC-UNDEF ;
\ -c: compile one unit to an OBJECT. What it cannot resolve it names,
\ and c4rlink resolves it later against the units that can.
: -c ( -- )  1 OBJECT ! ;
\ -o names the output file. Without it the image goes to stdout, which
\ is what a Makefile wants and what C4DOS cannot use -- there is no '>'
\ on that system by decision, so a tool writes its own file.
: -o ( a u -- )  OUT>FILE ;
\ -mcisc needs c4mp; -mfuse takes plain c4 away as well, and implies -O
\ because the pass it turns on lives in the optimizer.
: -mcisc ( -- )  1 CISC ! ;
: -mfuse ( -- )  1 FUSE !  1 OPTIMIZE ! ;
\ -minline: splice a small function's body into its call sites instead
\ of calling it (docs/inline-small-functions.md). Unlike -mfuse this
\ needs no opcode the target lacks, so a -minline image runs wherever
\ its -O build would. Implies -O.
: -minline ( -- )  1 INLINING !  1 OPTIMIZE ! ;
\ -mms-bitfields: bit-fields laid out as MSVC lays them out (c4lc's flag)
: -mms-bitfields ( -- )  1 MSBF ! ;
\ -funsigned-char and -fshort-enums: Watcom's char and enums, as gcc's
\ flags give them (c4lc's)
: -funsigned-char ( -- )  1 UCHAR ! ;
: -fshort-enums ( -- )  1 SHORTENUMS ! ;

\ Everything a compile of one unit starts from. -O runs it twice: the
\ first pass exists only to learn which functions are reachable, and
\ throws its buffers away.
: UNIT-RESET ( -- )
   EMIT-RESET
   NSYM SYMR * ALLOCATE STAB !  0 STN !  0 NGLO !
   0 #STRUCTS !  0 #MEMS !  0 VA-MAKE !  0 #ETAGS !
   0 TP !
   HELP-RESET
   BUILTINS ;

\ What c4 has no use for (M7b), as c4lc-parse's p:untag: `inline`,
\ `restrict`, `__extension__` and `register` in their spellings, and every
\ __attribute__((...)) that names neither constructor nor destructor.
\ TOKS is compacted in place before anything parses it.
: DROP-ID? ( t -- f ) {: t | a u -- f :}
   t t.kind @ Id <> IF 0 EXIT THEN
   t t.val @ TO a  t t.len @ TO u
   a u S" inline" NAME=?  a u S" __inline" NAME=? OR  a u S" __inline__" NAME=? OR
   a u S" restrict" NAME=? OR  a u S" __restrict" NAME=? OR
   a u S" __restrict__" NAME=? OR  a u S" __extension__" NAME=? OR
   a u S" register" NAME=? OR ;
\ `register NAME` and then = , ; [ or ): NAME's type is int, and the
\ token becomes `int` (c4lc-parse's p:implicitint?)
: IMPLICIT-INT? ( i -- f ) {: i | t k -- f :}
   i TOKS V@ TO t
   t t.val @ t t.len @ S" register" NAME=? 0= IF 0 EXIT THEN
   i 2 + TOKS V# < 0= IF 0 EXIT THEN
   i 1+ TOKS V@ t.kind @ Id <> IF 0 EXIT THEN
   i 2 + TOKS V@ t.kind @ TO k
   k Assign = k Comma = OR k Semi = OR k Brak = OR k Rparen = OR ;
: UNTAG ( -- ) {: | i j n t e d keep k -- :}
   0 TO i  0 TO j  TOKS V# TO n
   BEGIN i n < WHILE
      i TOKS V@ TO t
      t DROP-ID? IF
         i IMPLICIT-INT? IF Int t t.kind !  t j TOKS V!  j 1+ TO j THEN
         i 1+ TO i
      ELSE
      t t.kind @ Attribute = IF
         i 1+ TO e   0 TO d   0 TO keep
         BEGIN
            e n < IF
               e TOKS V@ t.kind @ TO k
               k Lparen = IF d 1+ TO d THEN
               k Rparen = IF d 1- TO d THEN
               k Constructor = k Destructor = OR IF -1 TO keep THEN
               e 1+ TO e
               d 0= k Rparen = AND
            ELSE -1 THEN
         UNTIL
         keep IF t j TOKS V!  j 1+ TO j  i 1+ TO i ELSE e TO i THEN
      ELSE t j TOKS V!  j 1+ TO j  i 1+ TO i THEN THEN
   REPEAT
   j TOKS v.len ! ;

: C4FC ( a u -- )                       \ compile that file, image to stdout
   C4FC-READY @ 0= IF C4FC-INIT THEN
   PREPROCESS @ IF PP-FILE ELSE LEX-FILE THEN
   0 WHERE-T !
   UNTAG
   \ The discovery pass, which runs whatever the flags say. -O wants the
   \ call graph and -c wants to know which names this unit defines, but
   \ the plain compile wants something from it too: a call to a function
   \ defined further down with no prototype anywhere resolves only if
   \ something has read ahead. Making that depend on -O would mean
   \ `c4fc f.c` rejecting a file `c4fc -O f.c` compiles.
   T2-RESET  DECL-RESET  INL-RESET  INLM-RESET  0 EXTN !  1 COLLECT !
   UNIT-RESET 1 PARSING ! PROGRAM 0 PARSING !
   T2-CLOSE  MAKE-EXTERNS  0 COLLECT !
   UNIT-RESET PREREGISTER 1 PARSING ! PROGRAM 0 PARSING !
   OBJECT @ 0= ENTRY @ 0< AND IF ." c4fc: no main" CR ABORT THEN
   OPTIMIZE @ IF OPT-RUN THEN
   OBJECT @ IF SN @ FIX-EXTERNS  EXT-SYMS THEN
   WRITE-IMAGE ;
